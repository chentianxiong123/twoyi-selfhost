#define _GNU_SOURCE
#include "../../../p0/guest_root.h"

#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/openat2.h>
#include <linux/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif

/* Loader shim (companion translation unit). */
int shim_run_root(const char *root, const char *exe_rel_in,
                  int nargs, char **nargv, char **envp);
static int guest_root_fd = -1;
static int guest_proc_fd = -1;
static int guest_dev_fd = -1;
static int guest_sys_fd = -1;
static char *guest_root_path;
static char probe_result[512];
static volatile sig_atomic_t trapped_calls;
static volatile sig_atomic_t probe_stage;
static volatile sig_atomic_t last_outer_syscall;

struct notif_worker_msg { int listener_fd; int error; };

struct notif_case {
    const char *name;
    const char *path;
    int flags;
    const char *rel;   /* optional second request, opened relative to the injected dir fd */
    int rel_flags;
};

static const struct notif_case *notif_active_case;
static int notif_pipe[2] = {-1, -1};
static char notif_debug[192];

static void notif_signal_handler(int signo) { (void)signo; }

static void *notif_guest_child_main(void *unused) {
    (void)unused;
    struct notif_worker_msg msg = {.listener_fd = -1, .error = 0};
    int fd = (int)syscall(SYS_openat, AT_FDCWD, notif_active_case->path, notif_active_case->flags, 0);
    if (fd < 0) { msg.error = errno; (void)write(notif_pipe[1], &msg, sizeof(msg)); return NULL; }
    if (notif_active_case->rel) {
        int sub = (int)syscall(SYS_openat, fd, notif_active_case->rel, notif_active_case->rel_flags, 0);
        if (sub < 0) msg.error = errno;
        else {
            char content[16] = {0};
            ssize_t got = read(sub, content, sizeof(content));
            if (got != 11 || memcmp(content, "guest-root\n", 11) != 0) msg.error = got < 0 ? errno : EIO;
            close(sub);
        }
    }
    close(fd);
    (void)write(notif_pipe[1], &msg, sizeof(msg));
    return NULL;
}

static void *notif_worker_main(void *unused) {
    (void)unused;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = notif_signal_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, NULL);

    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_openat, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = {
        .len = (unsigned short)(sizeof(code) / sizeof(code[0])),
        .filter = code,
    };
    struct notif_worker_msg msg = {.listener_fd = -1, .error = 0};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) msg.error = errno;
    if (!msg.error) {
        int fd = (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER,
                             SECCOMP_FILTER_FLAG_NEW_LISTENER, &program);
        if (fd < 0) msg.error = errno;
        else msg.listener_fd = fd;
    }
    (void)write(notif_pipe[1], &msg, sizeof(msg));
    if (!msg.error) {
        pthread_t guest_thread;
        int create_error = pthread_create(&guest_thread, NULL, notif_guest_child_main, NULL);
        if (create_error) {
            struct notif_worker_msg failed = {.listener_fd = -1, .error = create_error};
            (void)write(notif_pipe[1], &failed, sizeof(failed));
        } else {
            (void)pthread_join(guest_thread, NULL);
        }
        close(msg.listener_fd);
    }
    return NULL;
}

#ifndef REPORT_CAP
#define REPORT_CAP 8192
#endif

static void rappend(char *buf, size_t cap, size_t *off, const char *fmt, ...) {
    if (*off >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    size_t add = (size_t)n;
    if (add >= cap - *off) add = cap - *off - 1;
    *off += add;
}

static int notif_read_guest_path(pid_t pid, uint64_t address, char *dst, size_t cap) {
    size_t length = 0;
    while (length < cap) {
        struct iovec local = {.iov_base = dst + length, .iov_len = 1};
        struct iovec remote = {.iov_base = (void *)(uintptr_t)(address + length), .iov_len = 1};
        ssize_t copied = process_vm_readv(pid, &local, 1, &remote, 1, 0);
        if (copied != 1) return copied < 0 ? errno : EFAULT;
        if (dst[length++] == '\0') return 0;
    }
    return ENAMETOOLONG;
}

struct guest_fd_path { int fd; char path[PATH_MAX + 1]; };

static int notif_run_case(const struct notif_case *test_case, char *report, size_t cap, size_t *off) {
    int error = 0;
    rappend(report, cap, off, "[%s] trapped openat(AT_FDCWD, \"%s\", 0x%x)%s\n",
            test_case->name, test_case->path, test_case->flags,
            test_case->rel ? " then openat(dirfd, rel)" : "");
    if (pipe(notif_pipe) < 0) return errno;
    notif_active_case = test_case;
    pthread_t worker;
    int create_error = pthread_create(&worker, NULL, notif_worker_main, NULL);
    if (create_error) { close(notif_pipe[0]); close(notif_pipe[1]); return create_error; }
    struct notif_worker_msg msg = {.listener_fd = -1, .error = 0};
    ssize_t n = read(notif_pipe[0], &msg, sizeof(msg));
    if (n != (ssize_t)sizeof(msg)) error = EIO;
    if (!error && msg.error) error = msg.error;
    rappend(report, cap, off, "  listener_fd=%d setup_errno=%d\n", msg.listener_fd, msg.error);
    struct guest_fd_path dirs[4];
    size_t dir_count = 0;
    unsigned handled = 0, want = test_case->rel ? 2 : 1;
    while (!error && handled < want) {
        struct pollfd pfd = {.fd = msg.listener_fd, .events = POLLIN};
        int ready = poll(&pfd, 1, 3000);
        if (ready <= 0) { error = ready == 0 ? ETIMEDOUT : errno; break; }
        struct seccomp_notif request;
        memset(&request, 0, sizeof(request));
        if (ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_RECV, &request) < 0) { error = errno; break; }
        if (request.data.nr != SYS_openat) { error = EPROTO; break; }
        struct seccomp_notif_resp response;
        memset(&response, 0, sizeof(response));
        response.id = request.id;
        char guest_path[PATH_MAX + 1] = {0};
        int copy_error = notif_read_guest_path(getpid(), request.data.args[1], guest_path, sizeof(guest_path));
        int dirfd_arg = (int)(uint32_t)request.data.args[0];
        int guest_flags = (int)request.data.args[2];
        uint64_t id = request.id;
        errno = 0;
        int id_valid = ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_ID_VALID, &id);
        int id_valid_errno = errno;
        rappend(report, cap, off,
                "  req%u: id=%llu id_valid=%d(errno=%d) dirfd=%d(%s) path=\"%s\" flags=0x%x copy_err=%d\n",
                handled + 1, (unsigned long long)request.id, id_valid, id_valid_errno,
                dirfd_arg, dirfd_arg == AT_FDCWD ? "AT_FDCWD" : "fd", guest_path, guest_flags, copy_error);
        if (copy_error) response.error = -copy_error;
        char resolved_path[PATH_MAX + 1] = {0};
        if (!response.error) {
            if (guest_path[0] == '/') {
                snprintf(resolved_path, sizeof(resolved_path), "%s", guest_path);
            } else {
                const char *base = NULL;
                for (size_t i = 0; i < dir_count; ++i)
                    if (dirs[i].fd == dirfd_arg) { base = dirs[i].path; break; }
                if (!base) { response.error = -EBADF; rappend(report, cap, off, "    fd-map miss dirfd=%d\n", dirfd_arg); }
                else snprintf(resolved_path, sizeof(resolved_path), "%s%s%s", base,
                              base[strlen(base) - 1] == '/' ? "" : "/", guest_path);
            }
        }
        int inject_flags = guest_flags;
        const char *normalized = "no";
#ifndef PROBE_NO_OPATH_FIX
        if (inject_flags & O_PATH) {
            /* Linux seccomp_notify_addfd() resolves srcfd with fget(), which masks
             * FMODE_PATH and therefore rejects O_PATH descriptors with EBADF on all
             * upstream kernels (5.10..6.12). Inject an equivalent readable fd. */
            inject_flags &= ~O_PATH;
            normalized = "O_PATH->O_RDONLY";
        }
#endif
        rappend(report, cap, off, "    resolved=\"%s\" inject_flags=0x%x o_path_norm=%s\n",
                resolved_path, inject_flags, normalized);
        int source_fd = -1;
        if (!response.error) {
            source_fd = guest_root_open(guest_root_fd, resolved_path, inject_flags, (mode_t)request.data.args[3]);
            if (source_fd < 0) {
                response.error = -errno;
                rappend(report, cap, off, "    source: open failed errno=%d\n", errno);
            }
        }
        if (source_fd >= 0) {
            errno = 0;
            int fd_flags = fcntl(source_fd, F_GETFD);
            int fd_flags_errno = errno;
            struct stat source_stat;
            memset(&source_stat, 0, sizeof(source_stat));
            errno = 0;
            int stat_rc = fstat(source_fd, &source_stat);
            int stat_errno = errno;
            rappend(report, cap, off,
                    "    source: fd=%d F_GETFD=0x%x(errno=%d) fstat=%d(errno=%d) mode=0%o isdir=%d size=%lld\n",
                    source_fd, fd_flags, fd_flags_errno, stat_rc, stat_errno,
                    source_stat.st_mode, S_ISDIR(source_stat.st_mode), (long long)source_stat.st_size);
            struct seccomp_notif_addfd addfd;
            memset(&addfd, 0, sizeof(addfd));
            addfd.id = request.id;
            addfd.srcfd = (uint32_t)source_fd;
            addfd.newfd_flags = O_CLOEXEC;
            errno = 0;
            int target_fd = ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_ADDFD, &addfd);
            int addfd_errno = errno;
            rappend(report, cap, off, "    addfd: rc=%d errno=%d\n", target_fd, addfd_errno);
            if (target_fd < 0) {
                response.error = -addfd_errno;
                snprintf(notif_debug, sizeof(notif_debug), "%s addfd src=%d req=%u errno=%d",
                         test_case->name, source_fd, handled + 1, addfd_errno);
            } else {
                response.val = target_fd;
                if (stat_rc == 0 && S_ISDIR(source_stat.st_mode) && dir_count < 4) {
                    dirs[dir_count].fd = target_fd;
                    snprintf(dirs[dir_count].path, sizeof(dirs[dir_count].path), "%s", resolved_path);
                    ++dir_count;
                }
            }
            close(source_fd);
        }
        if (ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_SEND, &response) < 0) { error = errno; break; }
        rappend(report, cap, off, "    reply: val=%lld error=%d\n",
                (long long)response.val, response.error);
        if (response.error) { error = -response.error; break; }
        ++handled;
    }
    if (error) pthread_kill(worker, SIGUSR1);
    if (!error) {
        struct notif_worker_msg completed = {.listener_fd = -1, .error = 0};
        n = read(notif_pipe[0], &completed, sizeof(completed));
        if (n != (ssize_t)sizeof(completed)) error = EIO;
        else if (completed.error) { error = completed.error; rappend(report, cap, off, "    guest errno=%d\n", completed.error); }
    }
    pthread_join(worker, NULL);
    close(notif_pipe[0]);
    close(notif_pipe[1]);
    notif_pipe[0] = notif_pipe[1] = -1;
    if (error) rappend(report, cap, off, "  RESULT FAIL errno=%d %s\n", error, notif_debug);
    else rappend(report, cap, off, "  RESULT PASS\n");
    return error;
}

static const struct notif_case notif_cases[] = {
    {"file-abs-O_RDONLY", "/system/etc/marker", O_RDONLY | O_CLOEXEC, NULL, 0},
    {"dir-abs-O_RDONLY|O_DIRECTORY", "/system", O_RDONLY | O_DIRECTORY | O_CLOEXEC,
     "etc/marker", O_RDONLY | O_CLOEXEC},
    {"dir-abs-O_PATH|O_DIRECTORY", "/system", O_PATH | O_DIRECTORY | O_CLOEXEC,
     "etc/marker", O_RDONLY | O_CLOEXEC},
};

static jstring run_user_notification_probe(JNIEnv *env, const char *report_path) {
    static char report[REPORT_CAP];
    size_t off = 0;
    report[0] = '\0';
    if (guest_root_fd < 0) {
        snprintf(report, sizeof(report), "USER_NOTIF SKIP guest root fd invalid; run path probe first\n");
    } else {
        int passed = 0, failed = 0;
        for (size_t i = 0; i < sizeof(notif_cases) / sizeof(notif_cases[0]); ++i) {
            if (notif_run_case(&notif_cases[i], report, sizeof(report), &off)) ++failed;
            else ++passed;
        }
        rappend(report, sizeof(report), &off,
                "SUMMARY cases=%zu pass=%d fail=%d uid=%d min_api=%d kernel=%s seccomp=%s\n",
                sizeof(notif_cases) / sizeof(notif_cases[0]), passed, failed, (int)getuid(),
                __ANDROID_API__, "5.10.149-android12-9",
#ifdef PROBE_NO_OPATH_FIX
                "no-o_path-fix"
#else
                "o_path-normalized"
#endif
        );
    }
    if (report_path && report_path[0]) {
        int fd = open(report_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd >= 0) { (void)write(fd, report, strlen(report)); close(fd); }
    }
    return (*env)->NewStringUTF(env, report);
}

static unsigned long arg_word(const ucontext_t *uc, unsigned index) {
    return (unsigned long)uc->uc_mcontext.regs[index];
}

static void set_result(ucontext_t *uc, long value) {
    uc->uc_mcontext.regs[0] = (unsigned long)value;
}

struct mount_route {
    int dirfd;
    const char *rel;
    int passthrough;
};

static int has_dotdot(const char *rel) {
    const char *p = rel;
    while (*p) {
        while (*p == '/') ++p;
        if (p[0] == '.' && p[1] == '.' && (p[2] == '\0' || p[2] == '/')) return 1;
        while (*p && *p != '/') ++p;
    }
    return 0;
}

/* Path policy: /proc, /dev, /sys pass through to the host; everything else is
 * rooted at guest_root_fd. Paths that already carry the host rootfs prefix
 * (e.g. what /proc/self/fd/N readlink returns) are stripped back to guest
 * paths. All resolved operations use a real dirfd, never AT_FDCWD, so the
 * handler cannot re-enter its own filter. */
static int resolve_mount(const char *path, struct mount_route *route) {
    if (!path) return EFAULT;
    route->passthrough = 0;
    if (path[0] != '/') {
        route->dirfd = guest_root_fd;
        route->rel = path;
    } else if (!strncmp(path, "/proc", 5) && (path[5] == '\0' || path[5] == '/')) {
        route->dirfd = guest_proc_fd;
        route->rel = path[5] ? path + 6 : ".";
        route->passthrough = 1;
    } else if (!strncmp(path, "/dev", 4) && (path[4] == '\0' || path[4] == '/')) {
        route->dirfd = guest_dev_fd;
        route->rel = path[4] ? path + 5 : ".";
        route->passthrough = 1;
    } else if (!strncmp(path, "/sys", 4) && (path[4] == '\0' || path[4] == '/')) {
        route->dirfd = guest_sys_fd;
        route->rel = path[4] ? path + 5 : ".";
        route->passthrough = 1;
    } else {
        size_t root_len = guest_root_path ? strlen(guest_root_path) : 0;
        if (root_len && !strncmp(path, guest_root_path, root_len) &&
            (path[root_len] == '\0' || path[root_len] == '/')) {
            route->rel = path + root_len;
            if (*route->rel == '/') ++route->rel;
            if (!*route->rel) route->rel = ".";
        } else {
            route->rel = path + 1;
            if (!*route->rel) route->rel = ".";
        }
        route->dirfd = guest_root_fd;
    }
    if (route->dirfd < 0) return ENOENT;
    if (has_dotdot(route->rel)) return EACCES;
    return 0;
}

static const char *guest_path_of(const struct mount_route *route, char storage[PATH_MAX + 1]) {
    if (!strcmp(route->rel, ".")) return "/";
    if (snprintf(storage, PATH_MAX + 1, "/%s", route->rel) >= PATH_MAX + 1) return NULL;
    return storage;
}

static void sigsys_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    ucontext_t *uc = opaque;
    if (info) last_outer_syscall = info->si_syscall;
    if (!info || info->si_code != SYS_SECCOMP) { set_result(uc, -ENOSYS); return; }
    if (info->si_syscall == SYS_execve) {
        const char *epath = (const char *)arg_word(uc, 0);
        char *const *argv = (char *const *)arg_word(uc, 1);
        char *const *envp = (char *const *)arg_word(uc, 2);
        struct mount_route eroute;
        int eroute_error = resolve_mount(epath, &eroute);
        if (eroute_error) { set_result(uc, -(long)eroute_error); return; }
        int efd = eroute.passthrough
                ? openat(eroute.dirfd, eroute.rel, O_RDONLY | O_CLOEXEC)
                : openat(guest_root_fd, eroute.rel, O_RDONLY | O_CLOEXEC);
        if (efd < 0) { set_result(uc, -(long)errno); return; }
        syscall(SYS_execveat, efd, "", argv, envp, AT_EMPTY_PATH);
        int saved_errno = errno;
        close(efd);
        set_result(uc, -(long)saved_errno);
        return;
    }
    if ((int)arg_word(uc, 0) != AT_FDCWD) { set_result(uc, -ENOSYS); return; }
    const char *path = (const char *)arg_word(uc, 1);
    struct mount_route route;
    int route_error = resolve_mount(path, &route);
    if (route_error) { set_result(uc, -(long)route_error); return; }

    char guest_path[PATH_MAX + 1];
    const char *gp = route.passthrough ? NULL : guest_path_of(&route, guest_path);
    if (!route.passthrough && !gp) { set_result(uc, -ENAMETOOLONG); return; }

    int fd;
    if (info->si_syscall == SYS_openat) {
        int flags = (int)arg_word(uc, 2);
        mode_t mode = (mode_t)arg_word(uc, 3);
        if (route.passthrough) fd = openat(route.dirfd, route.rel, flags, mode);
        else fd = guest_root_open(guest_root_fd, gp, flags, mode);
        ++trapped_calls;
        set_result(uc, fd < 0 ? -(long)errno : (long)fd);
        return;
    }
    if (info->si_syscall == SYS_newfstatat) {
        struct stat *out = (struct stat *)arg_word(uc, 2);
        int flags = (int)arg_word(uc, 3);
        if (!out) { set_result(uc, -EFAULT); return; }
        if (route.passthrough) {
            int rc = fstatat(route.dirfd, route.rel, out, flags);
            ++trapped_calls;
            set_result(uc, rc < 0 ? -(long)errno : 0);
            return;
        }
        if (flags != 0) { set_result(uc, -ENOTSUP); return; }
        fd = guest_root_open(guest_root_fd, gp, O_PATH | O_CLOEXEC, 0);
        if (fd < 0) { set_result(uc, -(long)errno); return; }
        int rc = fstat(fd, out);
        int saved_errno = errno;
        close(fd);
        ++trapped_calls;
        set_result(uc, rc < 0 ? -(long)saved_errno : 0);
        return;
    }
    if (info->si_syscall == SYS_faccessat) {
        int mode = (int)arg_word(uc, 2);
        if (route.passthrough) {
            int rc = (int)syscall(SYS_faccessat, route.dirfd, route.rel, mode);
            ++trapped_calls;
            set_result(uc, rc < 0 ? -(long)errno : 0);
            return;
        }
        int open_flags;
        if (mode == F_OK) open_flags = O_PATH | O_CLOEXEC;
        else if (mode == R_OK) open_flags = O_RDONLY | O_CLOEXEC;
        else { set_result(uc, -ENOTSUP); return; }
        fd = guest_root_open(guest_root_fd, gp, open_flags, 0);
        if (fd < 0) {
            int saved_errno = errno;
            ++trapped_calls;
            set_result(uc, -(long)saved_errno);
            return;
        }
        close(fd);
        ++trapped_calls;
        set_result(uc, 0);
        return;
    }
    if (info->si_syscall == SYS_readlinkat) {
        char *buffer = (char *)arg_word(uc, 2);
        size_t capacity = (size_t)arg_word(uc, 3);
        if (!buffer) { set_result(uc, -EFAULT); return; }
        if (!route.passthrough) {
            /* Root-level guest symlink only; deeper resolution is handled by
             * dirfd-relative calls, which the filter does not trap. */
            if (!*route.rel || strchr(route.rel, '/')) { set_result(uc, -ENOTSUP); return; }
            fd = openat(guest_root_fd, route.rel, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        } else {
            fd = openat(route.dirfd, route.rel, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        }
        if (fd < 0) {
            int saved_errno = errno;
            ++trapped_calls;
            set_result(uc, -(long)saved_errno);
            return;
        }
        ssize_t rc = readlinkat(fd, "", buffer, capacity);
        int saved_errno = errno;
        close(fd);
        if (rc < 0) { set_result(uc, -(long)saved_errno); return; }
        ++trapped_calls;
        set_result(uc, (long)rc);
        return;
    }
    set_result(uc, -ENOSYS);
}

static int install_filter(void) {
#define TRAP_AT_FDCWD(syscall_number) \
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)), \
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, syscall_number, 0, 3), \
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])), \
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1), \
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP)
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        TRAP_AT_FDCWD(SYS_openat),
        TRAP_AT_FDCWD(SYS_newfstatat),
        TRAP_AT_FDCWD(SYS_faccessat),
        TRAP_AT_FDCWD(SYS_readlinkat),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
#undef TRAP_AT_FDCWD
    struct sock_fprog program = {
        .len = (unsigned short)(sizeof(code) / sizeof(code[0])),
        .filter = code,
    };
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsys_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSYS, &sa, NULL) < 0) return errno;
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) return errno;
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) < 0) return errno;
    return 0;
}

static int install_exec_filter(void) {
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_execve, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = {
        .len = (unsigned short)(sizeof(code) / sizeof(code[0])),
        .filter = code,
    };
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsys_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSYS, &sa, NULL) < 0) return errno;
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) return errno;
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) < 0) return errno;
    return 0;
}

static int make_fixture(void) {
    char path[PATH_MAX + 1];
    if (snprintf(path, sizeof(path), "%s/system", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    if (mkdir(path, 0700) < 0 && errno != EEXIST) return errno;
    if (snprintf(path, sizeof(path), "%s/system/etc", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    if (mkdir(path, 0700) < 0 && errno != EEXIST) return errno;
    if (snprintf(path, sizeof(path), "%s/system/etc/marker", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return errno;
    static const char payload[] = "guest-root\n";
    ssize_t written = write(fd, payload, sizeof(payload) - 1);
    int saved_errno = errno;
    close(fd);
    if (written != (ssize_t)(sizeof(payload) - 1)) return written < 0 ? saved_errno : EIO;
    if (snprintf(path, sizeof(path), "%s/absolute-link", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    unlink(path);
    if (symlink("/system/etc/marker", path) < 0) return errno;
    if (snprintf(path, sizeof(path), "%s/system/bin", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    if (mkdir(path, 0700) < 0 && errno != EEXIST) return errno;
    if (snprintf(path, sizeof(path), "%s/system/bin/toybox", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (fd < 0) return errno;
    if (write(fd, "toybox\n", 7) != 7) return EIO;
    close(fd);
    if (snprintf(path, sizeof(path), "%s/system/bin/true", guest_root_path) >= (int)sizeof(path)) return ENAMETOOLONG;
    unlink(path);
    if (symlink("toybox", path) < 0) return errno;
    guest_proc_fd = open("/proc", O_PATH | O_DIRECTORY | O_CLOEXEC);
    guest_dev_fd = open("/dev", O_PATH | O_DIRECTORY | O_CLOEXEC);
    guest_sys_fd = open("/sys", O_PATH | O_DIRECTORY | O_CLOEXEC);
    guest_root_fd = open(guest_root_path, O_PATH | O_DIRECTORY | O_CLOEXEC);
    return guest_root_fd < 0 ? errno : 0;
}

static int expect_file(const char *path) {
    int fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0);
    if (fd < 0) return errno;
    char buf[32] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return n == 11 && memcmp(buf, "guest-root\n", 11) == 0 ? 0 : EIO;
}

static int run_worker(void) {
    probe_stage = 0;
    last_outer_syscall = 0;
    int error = make_fixture();
    if (error) { snprintf(probe_result, sizeof(probe_result), "fixture setup failed: errno=%d", error); return 0; }
    error = install_filter();
    if (error) { snprintf(probe_result, sizeof(probe_result), "seccomp filter install failed: errno=%d", error); return 0; }
    probe_stage = 1;
    error = expect_file("/system/etc/marker");
    if (error) goto failed;
    probe_stage = 2;
    error = expect_file("system/etc/marker");
    if (error) goto failed;
    probe_stage = 3;
    error = expect_file("/absolute-link");
    if (error) goto failed;
    struct stat st;
    probe_stage = 4;
    if (syscall(SYS_newfstatat, AT_FDCWD, "/system/etc/marker", &st, 0) < 0) { error = errno; goto failed; }
    if (st.st_size != 11) { error = EIO; goto failed; }
    probe_stage = 5;
    if (syscall(SYS_faccessat, AT_FDCWD, "/system/etc/marker", R_OK, 0) < 0) { error = errno; goto failed; }
    probe_stage = 6;
    errno = 0;
    if (syscall(SYS_faccessat, AT_FDCWD, "/system/etc/missing", F_OK, 0) >= 0 || errno != ENOENT) { error = errno ? errno : EIO; goto failed; }
    char link_target[PATH_MAX + 1] = {0};
    const char expected_target[] = "/system/etc/marker";
    probe_stage = 7;
    ssize_t n = syscall(SYS_readlinkat, AT_FDCWD, "/absolute-link", link_target, sizeof(link_target));
    if (n != (ssize_t)(sizeof(expected_target) - 1) || memcmp(link_target, expected_target, sizeof(expected_target) - 1) != 0) { error = n < 0 ? errno : EIO; goto failed; }
    probe_stage = 8;
    int escaped = (int)syscall(SYS_openat, AT_FDCWD, "/../../etc/passwd", O_RDONLY | O_CLOEXEC, 0);
    if (escaped >= 0 || errno != EACCES) { error = errno ? errno : EACCES; goto failed; }
    probe_stage = 9;
    {
        char exe[PATH_MAX + 1] = {0};
        ssize_t exe_len = syscall(SYS_readlinkat, AT_FDCWD, "/proc/self/exe", exe, sizeof(exe) - 1);
        if (exe_len <= 0) { error = exe_len < 0 ? errno : EIO; goto failed; }
    }
    probe_stage = 10;
    {
        int d1 = openat(guest_root_fd, "system", O_PATH | O_NOFOLLOW | O_CLOEXEC);
        int d2 = d1 >= 0 ? openat(d1, "bin", O_PATH | O_NOFOLLOW | O_CLOEXEC) : -1;
        int lf = d2 >= 0 ? openat(d2, "true", O_PATH | O_NOFOLLOW | O_CLOEXEC) : -1;
        if (lf < 0) { error = errno ? errno : EIO; goto failed; }
        struct stat lst;
        if (fstat(lf, &lst) < 0) { error = errno; close(lf); goto failed; }
        if (!S_ISLNK(lst.st_mode)) { error = EIO; close(lf); goto failed; }
        char target[64] = {0};
        ssize_t tn = readlinkat(lf, "", target, sizeof(target) - 1);
        if (tn != 6 || memcmp(target, "toybox", 6) != 0) { error = tn < 0 ? errno : EIO; close(lf); goto failed; }
        close(lf);
        if (d2 >= 0) close(d2);
        if (d1 >= 0) close(d1);
    }
    probe_stage = 11;
    if (trapped_calls < 8) { error = EPROTO; goto failed; }
    else
        snprintf(probe_result, sizeof(probe_result),
                 "PASS openat/newfstatat/faccessat/readlinkat + proc + dirfd; trapped=%d",
                 (int)trapped_calls);
    return 0;
failed:
    {
        static const char *const stages[] = {
            "fixture", "openat-absolute", "openat-relative", "openat-symlink",
            "newfstatat", "faccessat-existing", "faccessat-missing",
            "readlinkat", "openat-escape", "proc-self-exe", "dirfd-symlink",
            "trap-count"
        };
        const char *stage = probe_stage >= 0 && probe_stage <= 12 ? stages[probe_stage] : "unknown";
        snprintf(probe_result, sizeof(probe_result),
                 "FAIL stage=%s errno=%d trapped=%d outer_nr=%d",
                 stage, error, (int)trapped_calls, (int)last_outer_syscall);
    }
    return 0;
}

static void *worker(void *unused) { (void)unused; run_worker(); return NULL; }

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runProbe(
        JNIEnv *env, jclass clazz, jstring root_path) {
    (void)clazz;
    const char *chars = (*env)->GetStringUTFChars(env, root_path, NULL);
    if (!chars) return NULL;
    guest_root_path = strdup(chars);
    (*env)->ReleaseStringUTFChars(env, root_path, chars);
    if (!guest_root_path) return (*env)->NewStringUTF(env, "FAIL allocate root path");
    pthread_t thread;
    trapped_calls = 0;
    int error = pthread_create(&thread, NULL, worker, NULL);
    if (!error) error = pthread_join(thread, NULL);
    if (error) snprintf(probe_result, sizeof(probe_result), "FAIL pthread error=%d", error);
    jstring result = (*env)->NewStringUTF(env, probe_result);
    free(guest_root_path);
    guest_root_path = NULL;
    return result;
}

static void write_text_file(const char *path, const char *text) {
    if (!path || !path[0]) return;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    (void)write(fd, text, strlen(text));
    close(fd);
}

static jstring run_syscall_probe(JNIEnv *env, const char *root, const char *report_path) {
    char report[1024];
    size_t off = 0;
    report[0] = '\0';
    if (!root || !root[0]) return (*env)->NewStringUTF(env, "SYSCALL_PROBE invalid root");

    struct open_how how;
    memset(&how, 0, sizeof(how));
    how.flags = O_PATH | O_DIRECTORY | O_CLOEXEC;
    errno = 0;
    long fd = syscall(SYS_openat2, AT_FDCWD, root, &how, sizeof(how));
    int openat2_errno = errno;
    rappend(report, sizeof(report), &off, "openat2: rc=%ld errno=%d\n", fd, openat2_errno);
    if (fd >= 0) close((int)fd);

    struct statx stx;
    memset(&stx, 0, sizeof(stx));
    errno = 0;
    long statx_rc = syscall(SYS_statx, AT_FDCWD, root, AT_SYMLINK_NOFOLLOW,
                            STATX_BASIC_STATS, &stx);
    int statx_errno = errno;
    rappend(report, sizeof(report), &off, "statx: rc=%ld errno=%d mode=0%o\n",
            statx_rc, statx_errno, statx_rc == 0 ? stx.stx_mode : 0);

    errno = 0;
    long faccessat2_rc = syscall(SYS_faccessat2, AT_FDCWD, root, R_OK, 0);
    int faccessat2_errno = errno;
    rappend(report, sizeof(report), &off, "faccessat2: rc=%ld errno=%d\n",
            faccessat2_rc, faccessat2_errno);

    write_text_file(report_path, report);

    errno = 0;
    long execveat_rc = syscall(SYS_execveat, -1, "", NULL, NULL, AT_EMPTY_PATH);
    int execveat_errno = errno;
    rappend(report, sizeof(report), &off, "execveat(-1,pidfd): rc=%ld errno=%d\n",
            execveat_rc, execveat_errno);
    rappend(report, sizeof(report), &off, "SUMMARY uid=%d app_context=1\n", (int)getuid());
    write_text_file(report_path, report);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runSyscallProbe(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_syscall_probe(env, root, path);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

static int copy_file(const char *src, const char *dst) {
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (out < 0) { int saved = errno; close(in); errno = saved; return -1; }
    char buf[65536];
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) { int saved = errno; close(in); close(out); errno = saved; return -1; }
        if (n == 0) break;
        ssize_t done = 0;
        while (done < n) {
            ssize_t w = write(out, buf + done, (size_t)(n - done));
            if (w < 0) { int saved = errno; close(in); close(out); errno = saved; return -1; }
            done += w;
        }
    }
    close(in);
    close(out);
    return 0;
}

static jstring run_exec_probe(JNIEnv *env, const char *root, const char *report_path) {
    char report[1024];
    size_t off = 0;
    report[0] = '\0';
    if (!root || !root[0]) return (*env)->NewStringUTF(env, "EXEC invalid root");
    if (guest_root_fd < 0) guest_root_fd = open(root, O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (guest_root_fd < 0) {
        rappend(report, sizeof(report), &off, "EXEC root open errno=%d\n", errno);
        write_text_file(report_path, report);
        return (*env)->NewStringUTF(env, report);
    }
    free(guest_root_path);
    guest_root_path = strdup(root);
    if (!guest_root_path) return (*env)->NewStringUTF(env, "EXEC strdup failed");

    char target[PATH_MAX + 1];
    char marker[PATH_MAX + 1];
    if (snprintf(target, sizeof(target), "%s/system/bin/exec_target", root) >= (int)sizeof(target) ||
        snprintf(marker, sizeof(marker), "%s/exec_marker", root) >= (int)sizeof(marker)) {
        rappend(report, sizeof(report), &off, "EXEC path too long\n");
        write_text_file(report_path, report);
        return (*env)->NewStringUTF(env, report);
    }
    unlink(marker);
    if (copy_file("/system/bin/toybox", target) < 0) {
        rappend(report, sizeof(report), &off, "EXEC copy toybox errno=%d\n", errno);
        write_text_file(report_path, report);
        return (*env)->NewStringUTF(env, report);
    }
    (void)chmod(target, 0700);

    pid_t pid = fork();
    if (pid < 0) {
        rappend(report, sizeof(report), &off, "EXEC fork errno=%d\n", errno);
        write_text_file(report_path, report);
        return (*env)->NewStringUTF(env, report);
    }
    if (pid == 0) {
        if (install_exec_filter() < 0) _exit(110);
        char *const argv[] = {(char *)"toybox", (char *)"touch", marker, NULL};
        char *const envp[] = {(char *)"PATH=/system/bin", NULL};
        syscall(SYS_execve, "/system/bin/exec_target", argv, envp);
        _exit(120 + (errno & 0x3f));
    }

    int status = 0;
    (void)waitpid(pid, &status, 0);
    int marker_ok = access(marker, F_OK) == 0;
    int exited = WIFEXITED(status);
    int exit_code = exited ? WEXITSTATUS(status) : -1;
    rappend(report, sizeof(report), &off,
            "EXEC pid=%d status=0x%x exited=%d exit=%d marker=%d\n",
            (int)pid, status, exited, exit_code, marker_ok);
    rappend(report, sizeof(report), &off, "SUMMARY %s\n",
            (exited && exit_code == 0 && marker_ok) ? "PASS" : "FAIL");
    write_text_file(report_path, report);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runExecProbe(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_exec_probe(env, root, path);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runUserNotifProbe(
        JNIEnv *env, jclass clazz, jstring report_path) {
    (void)clazz;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_user_notification_probe(env, path);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

enum shim_case { BASELINE, STATIC_EXIT, STATIC_TRAP, DYNAMIC_FORK };

static int shim_evidence(const char *log, enum shim_case test, pid_t pid) {
    const char *start = strstr(log, "TRAP_INSTALLED\n");
    if (!start) return 0;
    if (test == BASELINE) return strstr(start, "JUMP pc=0x") != NULL;
    if (test == STATIC_EXIT || test == STATIC_TRAP) {
        const char *target = test == STATIC_EXIT ? "/system/bin/exec-exit" : "/system/bin/exec-path-trap";
        const char *trap = strstr(start, "TRAP nr=0xdd path=");
        if (!trap || !strstr(trap, target)) return 0;
        const char *control = strstr(trap, "EXEC_KERNEL_CONTROL\n");
        return control && (test == STATIC_EXIT || strstr(control, "STATIC_BEFORE_OPENAT\n"));
    }
    const char *markers[] = {
        "TRAP nr=0xdd path=/system/bin/exec-dynamic-return\n",
        "EXEC_GUEST_BEGIN\n", "EXEC_GUEST_ENTER\n", "EXEC_PID=0x",
        "EXEC_LOAD_MAIN\n", "EXEC_LOAD_LINKER\n", "EXEC_LOAD_DONE\n", "EXEC_STACK_DONE\n",
        "EXEC_HANDOFF exe=/system/bin/exec-dynamic-return linker=/system/bin/linker64 entry=0x",
        "TRAP nr=0x38 path=/system/bin/exec-dynamic-launcher -> "
    };
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); ++i) {
        start = strstr(start, markers[i]);
        if (!start) return 0;
        start += strlen(markers[i]);
        if (!strcmp(markers[i], "EXEC_PID=0x")) {
            long child = strtol(start, NULL, 16);
            if (child <= 0 || child == pid) return 0;
        }
    }
    return *start != '-';
}

static jstring run_shim_target(JNIEnv *env, const char *root, const char *path,
                               enum shim_case test) {
    char report[512];
    if (!root || !path) return (*env)->NewStringUTF(env, "SHIM FAIL null-arg");
    const int control = test == STATIC_EXIT || test == STATIC_TRAP;
    const int expected_exit = test == STATIC_EXIT ? 42 : test == DYNAMIC_FORK ? 7 : 0;
    const int expected_signal = test == STATIC_TRAP ? SIGSYS : 0;
    const char *exe_rel = control ? "system/bin/exec-launcher" :
            test == DYNAMIC_FORK ? "system/bin/exec-dynamic-launcher" : "system/bin/true";
    if (unlink(path) < 0 && errno != ENOENT)
        return (*env)->NewStringUTF(env, "SHIM FAIL stale report");
    pid_t pid = fork();
    if (pid == 0) {
        setenv("SHIM_REPORT", path, 1);
        if (control) setenv("SHIM_KERNEL_EXEC_CONTROL", "1", 1);
        char *args[] = {"posttrap", NULL};
        shim_run_root(root, exe_rel, test == STATIC_TRAP, args, NULL);
        _exit(2);
    }
    if (pid < 0) {
        snprintf(report, sizeof(report), "SHIM_E fork errno=%d\n", errno);
        return (*env)->NewStringUTF(env, report);
    }
    int status = 0;
    pid_t w;
    do { w = waitpid(pid, &status, 0); } while (w < 0 && errno == EINTR);
    int exited = (w > 0 && WIFEXITED(status));
    int code = exited ? WEXITSTATUS(status) : -1;
    int signaled = (w > 0 && WIFSIGNALED(status));
    int signal = signaled ? WTERMSIG(status) : 0;
    int pass = expected_signal
            ? (signaled && signal == expected_signal)
            : (exited && code == expected_exit);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0 || st.st_size <= 0 || st.st_size > 1024 * 1024) {
        if (fd >= 0) close(fd);
        return (*env)->NewStringUTF(env, "SHIM invalid report size or open error\nSUMMARY FAIL");
    }
    size_t size = (size_t)st.st_size;
    char *out = malloc(size + 512);
    if (!out) {
        close(fd);
        return (*env)->NewStringUTF(env, "SHIM allocation failed\nSUMMARY FAIL");
    }
    int header = snprintf(out, 400,
             "SHIM pid=%d status=0x%x exited=%d exit=%d signaled=%d signal=%d expected_exit=%d expected_signal=%d uid=%d bytes=%zu\n",
             (int)pid, (unsigned)status, exited, code, signaled, signal,
             expected_exit, expected_signal, (int)getuid(), size);
    char *buf = out + header;
    size_t used = 0;
    while (used < size) {
        ssize_t n = read(fd, buf + used, size - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd);
    buf[used] = 0;
    if (used != size || memchr(buf, 0, used)) {
        strcpy(buf, "SHIM short read or embedded NUL\nSUMMARY FAIL");
    } else {
        pass = pass && shim_evidence(buf, test, pid);
        strcpy(buf + used, pass ? "\nSUMMARY PASS" : "\nSUMMARY FAIL");
    }
    jstring result = (*env)->NewStringUTF(env, out);
    free(out);
    return result;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runShim(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_shim_target(env, root, path, BASELINE);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runShimExec(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_shim_target(env, root, path, STATIC_EXIT);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runShimExecTrap(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_shim_target(env, root, path, STATIC_TRAP);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runShimExecDynamic(
        JNIEnv *env, jclass clazz, jstring root_path, jstring report_path) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *path = report_path ? (*env)->GetStringUTFChars(env, report_path, NULL) : NULL;
    jstring result = run_shim_target(env, root, path, DYNAMIC_FORK);
    if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
    if (path) (*env)->ReleaseStringUTFChars(env, report_path, path);
    return result;
}


/* ---- generic shim selftest driver (2026-12-24) ----
 * Script file format:
 *   @@ <case-name> <exe-rel-under-root>
 *   <arg line>            (each following line is one guest argv entry)
 *   ...
 * The driver forks per case, redirects stdout/stderr and SHIM_REPORT to files
 * under out_dir, enforces a timeout and returns a combined report string. */
static int read_small_file(const char *path, char *buf, size_t cap, size_t *lenp) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t used = 0;
    while (used < cap) {
        ssize_t n = read(fd, buf + used, cap - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd);
    buf[used < cap ? used : cap - 1] = 0;
    if (lenp) *lenp = used;
    return 0;
}

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runShimScript(
        JNIEnv *env, jclass clazz, jstring root_path, jstring script_path, jstring out_dir) {
    (void)clazz;
    const char *root = root_path ? (*env)->GetStringUTFChars(env, root_path, NULL) : NULL;
    const char *script = script_path ? (*env)->GetStringUTFChars(env, script_path, NULL) : NULL;
    const char *outdir = out_dir ? (*env)->GetStringUTFChars(env, out_dir, NULL) : NULL;
    if (!root || !script || !outdir) {
        if (root) (*env)->ReleaseStringUTFChars(env, root_path, root);
        if (script) (*env)->ReleaseStringUTFChars(env, script_path, script);
        if (outdir) (*env)->ReleaseStringUTFChars(env, out_dir, outdir);
        return (*env)->NewStringUTF(env, "SHIM_SCRIPT bad args\n");
    }
    FILE *sf = fopen(script, "r");
    if (!sf) {
        char msg[256];
        snprintf(msg, sizeof(msg), "SHIM_SCRIPT cannot open %s: %s\n", script, strerror(errno));
        (*env)->ReleaseStringUTFChars(env, root_path, root);
        (*env)->ReleaseStringUTFChars(env, script_path, script);
        (*env)->ReleaseStringUTFChars(env, out_dir, outdir);
        return (*env)->NewStringUTF(env, msg);
    }
    size_t cap = 1 << 20, used = 0;
    char *result = malloc(cap);
    if (!result) { fclose(sf); return (*env)->NewStringUTF(env, "SHIM_SCRIPT oom\n"); }
    result[0] = 0;
#define RAPP(...) do { if (used < cap - 1) { int _n = snprintf(result + used, cap - used, __VA_ARGS__); if (_n > 0) used += (size_t)_n < cap - used ? (size_t)_n : cap - used - 1; } } while (0)

    char line[8192];
    char case_name[128] = "";
    char case_exe[PATH_MAX] = "";
    char *args[128];
    int nargs = 0;
    int in_case = 0, case_idx = 0, pass_cnt = 0, fail_cnt = 0;

    for (;;) {
        char *got = fgets(line, sizeof(line), sf);
        if (got) {
            size_t ll = strlen(line);
            while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = 0;
        } else {
            line[0] = 0;
        }
        if (!got || strncmp(line, "@@", 2) == 0) {
            /* finalize previous case */
            if (in_case) {
                char outp[PATH_MAX], repp[PATH_MAX];
                snprintf(outp, sizeof(outp), "%s/case_%d.out", outdir, case_idx);
                snprintf(repp, sizeof(repp), "%s/case_%d.report", outdir, case_idx);
                args[nargs] = NULL;
                unlink(outp); unlink(repp);
                pid_t pid = fork();
                if (pid == 0) {
                    int ofd = open(outp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
                    if (ofd >= 0) { dup2(ofd, STDOUT_FILENO); dup2(ofd, STDERR_FILENO); if (ofd > 2) close(ofd); }
                    setenv("SHIM_REPORT", repp, 1);
                    char *genv[] = { "HOME=/root", "TERM=dumb", "LANG=C", NULL };
                    shim_run_root(root, case_exe, nargs, nargs ? args : NULL, genv);
                    _exit(127);
                }
                int status = 0, timedout = 0;
                if (pid > 0) {
                    for (int ms = 0; ms < 25000; ms += 20) {
                        pid_t w = waitpid(pid, &status, WNOHANG);
                        if (w == pid) break;
                        if (w < 0) break;
                        usleep(20000);
                        if (ms == 24800) {
                            timedout = 1;
                            kill(pid, SIGKILL);
                            waitpid(pid, &status, 0);
                        }
                    }
                }
                int exited = WIFEXITED(status), code = exited ? WEXITSTATUS(status) : -1;
                int signaled = WIFSIGNALED(status), sig = signaled ? WTERMSIG(status) : 0;
                RAPP("\n===== CASE %d name=%s exe=%s argv=%d pid=%d exit=%d signaled=%d sig=%d timeout=%d md5=n/a =====\n",
                     case_idx, case_name, case_exe, nargs, (int)pid, code, signaled, sig, timedout);
                char rbuf[4096]; size_t rl = 0;
                if (read_small_file(repp, rbuf, sizeof(rbuf), &rl) == 0) {
                    RAPP("--- shim report (%zu bytes) ---\n%s\n", rl, rbuf);
                } else RAPP("--- shim report missing ---\n");
                if (read_small_file(outp, rbuf, sizeof(rbuf), &rl) == 0) {
                    RAPP("--- stdout/stderr (%zu bytes) ---\n%s\n", rl, rbuf);
                } else RAPP("--- stdout/stderr missing ---\n");
                if (!timedout && ((signaled && sig == 0) || (exited && code == 0))) pass_cnt++; else fail_cnt++;
                for (int a = 0; a < nargs; a++) free(args[a]);
                nargs = 0; in_case = 0; case_idx++;
            }
            if (!got) break;
            char *p = line + 2; while (*p == ' ' || *p == '\t') p++;
            char *sp = strchr(p, ' '); if (sp) *sp++ = 0; else sp = "";
            while (*sp == ' ' || *sp == '\t') sp++;
            snprintf(case_name, sizeof(case_name), "%s", p);
            snprintf(case_exe, sizeof(case_exe), "%s", sp);
            in_case = 1; nargs = 0;
            continue;
        }
        if (in_case && nargs < 127) args[nargs++] = strdup(line);
    }
    RAPP("\nSUMMARY total=%d pass=%d fail=%d\n", case_idx, pass_cnt, fail_cnt);
    fclose(sf);
    jstring out = (*env)->NewStringUTF(env, result);
    free(result);
    (*env)->ReleaseStringUTFChars(env, root_path, root);
    (*env)->ReleaseStringUTFChars(env, script_path, script);
    (*env)->ReleaseStringUTFChars(env, out_dir, outdir);
    return out;
}

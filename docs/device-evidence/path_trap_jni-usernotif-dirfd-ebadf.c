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
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif
static int guest_root_fd = -1;
static char *guest_root_path;
static char probe_result[512];
static volatile sig_atomic_t trapped_calls;
static volatile sig_atomic_t probe_stage;
static volatile sig_atomic_t last_outer_syscall;

struct notif_worker_msg { int listener_fd; int error; long syscall_result; int syscall_errno; };
static int notif_pipe[2] = {-1, -1};
static volatile sig_atomic_t notif_signal_seen;
static char notif_debug[128];
static volatile sig_atomic_t notif_stage;

static void notif_signal_handler(int signo) { (void)signo; notif_signal_seen = 1; }

static void *notif_guest_child_main(void *unused) {
    (void)unused;
    struct notif_worker_msg msg = {.listener_fd = -1, .error = 0, .syscall_result = -1, .syscall_errno = 0};
    errno = 0;
    int dirfd = (int)syscall(SYS_openat, AT_FDCWD, "/system/etc", O_PATH | O_DIRECTORY | O_CLOEXEC, 0);
    if (dirfd < 0) { msg.syscall_errno = errno; (void)write(notif_pipe[1], &msg, sizeof(msg)); return NULL; }
    int fd = (int)syscall(SYS_openat, dirfd, "marker", O_RDONLY | O_CLOEXEC, 0);
    msg.syscall_errno = errno;
    if (fd >= 0) {
        char content[16] = {0};
        ssize_t got = read(fd, content, sizeof(content));
        msg.syscall_errno = errno;
        if (got == 11 && memcmp(content, "guest-root\n", 11) == 0) msg.syscall_result = 0;
        else if (got >= 0) msg.syscall_errno = EIO;
        close(fd);
    }
    close(dirfd);
    (void)write(notif_pipe[1], &msg, sizeof(msg));
    return NULL;
}

struct guest_fd_path { int fd; char path[PATH_MAX + 1]; };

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
            struct notif_worker_msg failed = {.listener_fd = -1, .error = create_error, .syscall_result = -1, .syscall_errno = create_error};
            (void)write(notif_pipe[1], &failed, sizeof(failed));
        } else {
            (void)pthread_join(guest_thread, NULL);
        }
        close(msg.listener_fd);
    }
    return NULL;
}

static jstring run_user_notification_probe(JNIEnv *env) {
    notif_stage = 0;
    if (pipe(notif_pipe) < 0) {
        char result[96];
        snprintf(result, sizeof(result), "USER_NOTIF setup pipe errno=%d", errno);
        return (*env)->NewStringUTF(env, result);
    }
    pthread_t worker;
    int error = pthread_create(&worker, NULL, notif_worker_main, NULL);
    if (error) { close(notif_pipe[0]); close(notif_pipe[1]); return (*env)->NewStringUTF(env, "USER_NOTIF pthread_create failed"); }
    struct notif_worker_msg msg = {.listener_fd = -1, .error = 0};
    ssize_t n = read(notif_pipe[0], &msg, sizeof(msg));
    if (n != (ssize_t)sizeof(msg)) error = EIO;
    if (!error && msg.error) error = msg.error;
    if (!error) {
        notif_stage = 1;
        struct guest_fd_path guest_dirs[32];
        size_t guest_dir_count = 0;
        unsigned handled = 0;
        notif_debug[0] = '\0';
        while (!error && handled < 2) {
            struct pollfd pfd = {.fd = msg.listener_fd, .events = POLLIN};
            int ready = poll(&pfd, 1, 3000);
            if (ready <= 0) { error = ready == 0 ? ETIMEDOUT : errno; break; }
            notif_stage = 2;
            struct seccomp_notif request;
            memset(&request, 0, sizeof(request));
            if (ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_RECV, &request) < 0) { error = errno; break; }
            notif_stage = 3;
            if (request.data.nr != SYS_openat) { error = EPROTO; break; }
            {
                struct seccomp_notif_resp response;
                memset(&response, 0, sizeof(response));
                response.id = request.id;
                char guest_path[PATH_MAX + 1] = {0};
                struct iovec local = {.iov_base = guest_path, .iov_len = 1};
                struct iovec remote = {.iov_base = (void *)(uintptr_t)request.data.args[1], .iov_len = 1};
                size_t path_len = 0;
                while (path_len < PATH_MAX) {
                    local.iov_base = guest_path + path_len;
                    remote.iov_base = (void *)(uintptr_t)(request.data.args[1] + path_len);
                    ssize_t copied = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
                    if (copied != 1) { response.error = -(copied < 0 ? errno : EFAULT); break; }
                    if (!guest_path[path_len++]) break;
                }
                if (!response.error && (path_len == 0 || path_len > PATH_MAX || guest_path[path_len - 1] != '\0')) response.error = -ENAMETOOLONG;
                int source_fd = -1;
                int dirfd = (int)(uint32_t)request.data.args[0];
                char resolved_path[PATH_MAX + 1] = {0};
                if (!response.error) {
                    if (guest_path[0] == '/') {
                        memcpy(resolved_path, guest_path, path_len);
                    } else if (dirfd == AT_FDCWD) {
                        response.error = -ENOTSUP;
                    } else {
                        const char *base = NULL;
                        for (size_t i = 0; i < guest_dir_count; ++i)
                            if (guest_dirs[i].fd == dirfd) { base = guest_dirs[i].path; break; }
                        if (!base) { response.error = -EBADF; snprintf(notif_debug, sizeof(notif_debug), "fd-map miss req=%u fd=%d path=%s", handled + 1, dirfd, guest_path); }
                        else {
                            int written = snprintf(resolved_path, sizeof(resolved_path), "%s%s%s", base,
                                                  base[strlen(base) - 1] == '/' ? "" : "/", guest_path);
                            if (written < 0 || written >= (int)sizeof(resolved_path)) response.error = -ENAMETOOLONG;
                        }
                    }
                }
                if (!response.error) {
                    source_fd = guest_root_open(guest_root_fd, resolved_path, (int)request.data.args[2], (mode_t)request.data.args[3]);
                    if (source_fd < 0) { response.error = -errno; snprintf(notif_debug, sizeof(notif_debug), "resolve %s errno=%d", resolved_path, errno); }
                }
                if (source_fd >= 0) {
                    struct stat source_stat;
                    int is_dir = fstat(source_fd, &source_stat) == 0 && S_ISDIR(source_stat.st_mode);
                    struct seccomp_notif_addfd addfd;
                    memset(&addfd, 0, sizeof(addfd));
                    addfd.id = request.id;
                    addfd.srcfd = (uint32_t)source_fd;
                    addfd.newfd_flags = O_CLOEXEC;
                    int target_fd = ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_ADDFD, &addfd);
                    int addfd_errno = errno;
                    close(source_fd);
                    if (target_fd < 0) { response.error = -addfd_errno; snprintf(notif_debug, sizeof(notif_debug), "addfd src=%d req=%u errno=%d", source_fd, handled + 1, addfd_errno); }
                    else {
                        notif_stage = 4;
                        response.val = target_fd;
                        snprintf(notif_debug, sizeof(notif_debug), "req=%u path=%s => fd=%d dir=%d", handled + 1, resolved_path, target_fd, is_dir);
                        if (is_dir && guest_dir_count < sizeof(guest_dirs) / sizeof(guest_dirs[0])) {
                            guest_dirs[guest_dir_count].fd = target_fd;
                            snprintf(guest_dirs[guest_dir_count].path, sizeof(guest_dirs[guest_dir_count].path), "%s", resolved_path);
                            ++guest_dir_count;
                        } else if (is_dir) {
                            response.error = -EMFILE;
                        }
                    }
                }
                if (ioctl(msg.listener_fd, SECCOMP_IOCTL_NOTIF_SEND, &response) < 0) { error = errno; break; }
                notif_stage = 5;
                if (response.error) { notif_stage = 50 + (int)handled; error = -response.error; break; }
                ++handled;
            }
        }
    }
    if (error) pthread_kill(worker, SIGUSR1);
    struct notif_worker_msg completed = {.listener_fd = -1, .error = 0};
    if (!error) {
        notif_stage = 6;
        n = read(notif_pipe[0], &completed, sizeof(completed));
        if (n != (ssize_t)sizeof(completed)) error = EIO;
        else if (completed.syscall_result != 0) { error = completed.syscall_errno ? completed.syscall_errno : EPROTO; notif_stage = 7; }
    }
    pthread_join(worker, NULL);
    close(notif_pipe[0]); close(notif_pipe[1]);
    notif_pipe[0] = notif_pipe[1] = -1;
    char result[256];
    if (error) snprintf(result, sizeof(result), "USER_NOTIF FAIL e=%d s=%d %s", error, (int)notif_stage, notif_debug);
    else snprintf(result, sizeof(result), "USER_NOTIF PASS dirfd-relative open; broker mapped guest path and injected FDs");
    return (*env)->NewStringUTF(env, result);
}

static unsigned long arg_word(const ucontext_t *uc, unsigned index) {
    return (unsigned long)uc->uc_mcontext.regs[index];
}

static void set_result(ucontext_t *uc, long value) {
    uc->uc_mcontext.regs[0] = (unsigned long)value;
}

static const char *rooted_path(const char *path, char storage[PATH_MAX + 1], int *error) {
    if (!path) { *error = EFAULT; return NULL; }
    if (path[0] == '/') return path;
    size_t length = strnlen(path, PATH_MAX);
    if (length == 0) { *error = ENOENT; return NULL; }
    if (length >= PATH_MAX) { *error = ENAMETOOLONG; return NULL; }
    storage[0] = '/';
    memcpy(storage + 1, path, length + 1);
    return storage;
}

static void sigsys_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    ucontext_t *uc = opaque;
    if (info) last_outer_syscall = info->si_syscall;
    if (!info || info->si_code != SYS_SECCOMP || (int)arg_word(uc, 0) != AT_FDCWD) {
        set_result(uc, -ENOSYS);
        return;
    }
    char rooted_storage[PATH_MAX + 1];
    int path_error = 0;
    const char *path;
    int fd;
    if (info->si_syscall == SYS_openat) {
        path = rooted_path((const char *)arg_word(uc, 1), rooted_storage, &path_error);
        if (!path) { set_result(uc, -(long)path_error); return; }
        fd = guest_root_open(guest_root_fd, path, (int)arg_word(uc, 2), (mode_t)arg_word(uc, 3));
        ++trapped_calls;
        set_result(uc, fd < 0 ? -(long)errno : (long)fd);
        return;
    }
    if (info->si_syscall == SYS_newfstatat) {
        path = rooted_path((const char *)arg_word(uc, 1), rooted_storage, &path_error);
        struct stat *out = (struct stat *)arg_word(uc, 2);
        int flags = (int)arg_word(uc, 3);
        if (!path) { set_result(uc, -(long)path_error); return; }
        if (!out) { set_result(uc, -EFAULT); return; }
        if (flags != 0) { set_result(uc, -ENOTSUP); return; }
        fd = guest_root_open(guest_root_fd, path, O_PATH | O_CLOEXEC, 0);
        if (fd < 0) { set_result(uc, -(long)errno); return; }
        int rc = fstat(fd, out);
        int saved_errno = errno;
        close(fd);
        ++trapped_calls;
        set_result(uc, rc < 0 ? -(long)saved_errno : 0);
        return;
    }
    if (info->si_syscall == SYS_faccessat) {
        path = rooted_path((const char *)arg_word(uc, 1), rooted_storage, &path_error);
        if (!path) { set_result(uc, -(long)path_error); return; }
        int mode = (int)arg_word(uc, 2);
        int open_flags;
        if (mode == F_OK) open_flags = O_PATH | O_CLOEXEC;
        else if (mode == R_OK) open_flags = O_RDONLY | O_CLOEXEC;
        else { set_result(uc, -ENOTSUP); return; }
        fd = guest_root_open(guest_root_fd, path, open_flags, 0);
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
        path = rooted_path((const char *)arg_word(uc, 1), rooted_storage, &path_error);
        if (!path) { set_result(uc, -(long)path_error); return; }
        const char *name = path + 1;
        char *buffer = (char *)arg_word(uc, 2);
        size_t capacity = (size_t)arg_word(uc, 3);
        if (!buffer) { set_result(uc, -EFAULT); return; }
        /* This probe intentionally covers only a root-level guest symlink. */
        if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
            set_result(uc, -ENOTSUP);
            return;
        }
        fd = openat(guest_root_fd, name, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            int saved_errno = errno;
            ++trapped_calls;
            set_result(uc, -(long)saved_errno);
            return;
        }
        ssize_t rc = readlinkat(fd, "", buffer, capacity);
        int saved_errno = errno;
        close(fd);
        ++trapped_calls;
        set_result(uc, rc < 0 ? -(long)saved_errno : (long)rc);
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
    if (trapped_calls != 8) { error = EPROTO; goto failed; }
    else
        snprintf(probe_result, sizeof(probe_result), "PASS openat/newfstatat/faccessat/readlinkat; trapped=%d", (int)trapped_calls);
    return 0;
failed:
    {
        static const char *const stages[] = {
            "fixture", "openat-absolute", "openat-relative", "openat-symlink",
            "newfstatat", "faccessat-existing", "faccessat-missing",
            "readlinkat", "openat-escape", "trap-count"
        };
        const char *stage = probe_stage >= 0 && probe_stage <= 10 ? stages[probe_stage] : "unknown";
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

JNIEXPORT jstring JNICALL Java_com_twoyi_sandboxprobe_MainActivity_runUserNotifProbe(
        JNIEnv *env, jclass clazz) {
    (void)clazz;
    return run_user_notification_probe(env);
}

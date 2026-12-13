// TRAP path test: prove that an in-process SIGSYS handler can preserve the
// linker's O_PATH|O_NOFOLLOW symlink semantics, which ADDFD cannot.
//
// The handler translates paths with openat2(2), deliberately a different
// syscall from the trapped openat(2), so the handler cannot recurse into the
// filter. fstat/readlinkat are not trapped: they operate on the real fd.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/openat2.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

static int root_fd = -1;
static volatile unsigned long trapped;

static void putf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) (void)write(1, buf, (size_t)(n < (int)sizeof(buf) ? n : (int)sizeof(buf) - 1));
}

static void set_result(ucontext_t *uc, long value) {
    uc->uc_mcontext.regs[0] = (unsigned long)value;
}

static void sigsys_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    ucontext_t *uc = opaque;
    if (!info || info->si_code != SYS_SECCOMP || info->si_syscall != SYS_openat) {
        set_result(uc, -ENOSYS);
        return;
    }
    int dirfd = (int)uc->uc_mcontext.regs[0];
    const char *path = (const char *)(uintptr_t)uc->uc_mcontext.regs[1];
    int flags = (int)uc->uc_mcontext.regs[2];
    mode_t mode = (mode_t)uc->uc_mcontext.regs[3];
    if (!path) { set_result(uc, -EFAULT); return; }

    struct open_how how;
    memset(&how, 0, sizeof(how));
    how.flags = (uint64_t)flags;
    how.mode = (uint64_t)mode;

    long fd;
    if (path[0] == '/') {
        if (dirfd != AT_FDCWD) { set_result(uc, -EINVAL); return; }
        const char *rel = path + 1;
        if (*rel == '\0') rel = ".";
        fd = syscall(SYS_openat2, root_fd, rel, &how, sizeof(how));
    } else {
        fd = syscall(SYS_openat2, dirfd, path, &how, sizeof(how));
    }
    ++trapped;
    set_result(uc, fd < 0 ? -(long)errno : fd);
}

static int install_filter(void) {
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_openat, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = {.len = (unsigned short)(sizeof(code) / sizeof(code[0])), .filter = code};
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsys_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSYS, &sa, NULL) < 0) return -1;
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) return -1;
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) < 0) return -1;
    return 0;
}

static int make_fixture(const char *root) {
    char p[512];
    if (mkdir(root, 0700) < 0 && errno != EEXIST) return -1;
    snprintf(p, sizeof(p), "%s/system", root);
    if (mkdir(p, 0700) < 0 && errno != EEXIST) return -1;
    snprintf(p, sizeof(p), "%s/system/bin", root);
    if (mkdir(p, 0700) < 0 && errno != EEXIST) return -1;
    snprintf(p, sizeof(p), "%s/system/bin/toybox", root);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (fd < 0) return -1;
    if (write(fd, "toybox\n", 7) != 7) return -1;
    close(fd);
    snprintf(p, sizeof(p), "%s/system/bin/true", root);
    unlink(p);
    return symlink("toybox", p);
}

static void report_fd(const char *tag, long fd) {
    if (fd < 0) { putf("%s: fd=%ld errno=%d\n", tag, fd, errno); return; }
    struct stat st;
    memset(&st, 0, sizeof(st));
    int frc = fstat((int)fd, &st);
    char target[128];
    memset(target, 0, sizeof(target));
    errno = 0;
    ssize_t n = readlinkat((int)fd, "", target, sizeof(target) - 1);
    int rerr = errno;
    putf("%s: fd=%ld fstat=%d mode=%06o islnk=%d isdir=%d readlink=%zd errno=%d target=%s\n",
         tag, fd, frc, frc == 0 ? (unsigned)st.st_mode : 0,
         frc == 0 ? S_ISLNK(st.st_mode) : -1, frc == 0 ? S_ISDIR(st.st_mode) : -1,
         n, rerr, n > 0 ? target : "-");
    if (fd >= 0) close((int)fd);
}

int main(int argc, char **argv) {
    const char *root = argc > 1 ? argv[1] : "/data/local/tmp/trap-opath-root";
    if (make_fixture(root) < 0) { perror("fixture"); return 2; }

    root_fd = (int)syscall(SYS_openat, AT_FDCWD, root, O_PATH | O_DIRECTORY | O_CLOEXEC, 0);
    if (root_fd < 0) { perror("root"); return 2; }

    if (install_filter() < 0) { perror("filter"); return 2; }

    long d1 = syscall(SYS_openat, root_fd, "system", O_PATH | O_NOFOLLOW | O_CLOEXEC, 0);
    long d2 = d1 >= 0 ? syscall(SYS_openat, (int)d1, "bin", O_PATH | O_NOFOLLOW | O_CLOEXEC, 0) : -1;
    long f = d2 >= 0 ? syscall(SYS_openat, (int)d2, "true", O_PATH | O_NOFOLLOW | O_CLOEXEC, 0) : -1;
    report_fd("dirfd true(O_PATH)", f);

    long t = d2 >= 0 ? syscall(SYS_openat, (int)d2, "toybox", O_RDONLY | O_CLOEXEC, 0) : -1;
    if (t >= 0) {
        char buf[32] = {0};
        ssize_t n = read((int)t, buf, sizeof(buf) - 1);
        putf("toybox read: n=%zd data=%s", n, n > 0 ? buf : "-");
        close((int)t);
    } else {
        putf("toybox: fd=%ld errno=%d\n", t, errno);
    }

    long a = syscall(SYS_openat, AT_FDCWD, "/system/bin/true", O_PATH | O_NOFOLLOW | O_CLOEXEC, 0);
    report_fd("absolute true(O_PATH)", a);

    long d = syscall(SYS_openat, AT_FDCWD, "/system/bin", O_PATH | O_DIRECTORY | O_CLOEXEC, 0);
    report_fd("absolute dir(O_PATH)", d);

    close((int)d1);
    close((int)d2);
    putf("SUMMARY trapped=%lu\n", trapped);
    return 0;
}

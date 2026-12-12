#define _GNU_SOURCE
#include "../p0/guest_root.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif

static int guest_root_fd = -1;
static volatile sig_atomic_t trap_count;

static long arg_dirfd(const ucontext_t *uc) {
#if defined(__x86_64__)
    return (long)uc->uc_mcontext.gregs[REG_RDI];
#elif defined(__aarch64__)
    return (long)uc->uc_mcontext.regs[0];
#else
#error "path trap supports only x86_64 and AArch64"
#endif
}

static unsigned long arg_word_at(const ucontext_t *uc, unsigned index) {
#if defined(__x86_64__)
    static const int regs[] = { REG_RDI, REG_RSI, REG_RDX, REG_R10, REG_R8, REG_R9 };
    return (unsigned long)uc->uc_mcontext.gregs[regs[index]];
#elif defined(__aarch64__)
    return (unsigned long)uc->uc_mcontext.regs[index];
#endif
}

static void set_result(ucontext_t *uc, long value) {
#if defined(__x86_64__)
    uc->uc_mcontext.gregs[REG_RAX] = value;
#elif defined(__aarch64__)
    uc->uc_mcontext.regs[0] = (unsigned long)value;
#endif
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
    if (!info || info->si_code != SYS_SECCOMP || (int)arg_dirfd(uc) != AT_FDCWD) {
        set_result(uc, -ENOSYS);
        return;
    }

    /* This first slice intentionally models guest cwd as the guest root. */
    const char *path;
    char rooted_storage[PATH_MAX + 1];
    int path_error = 0;
    int fd;
    if (info->si_syscall == SYS_openat) {
        path = rooted_path((const char *)arg_word_at(uc, 1), rooted_storage, &path_error);
        int flags = (int)arg_word_at(uc, 2);
        mode_t mode = (mode_t)arg_word_at(uc, 3);
        if (!path) { set_result(uc, -(long)path_error); return; }
        fd = guest_root_open(guest_root_fd, path, flags, mode);
        ++trap_count;
        set_result(uc, fd < 0 ? -(long)errno : (long)fd);
        return;
    }
    if (info->si_syscall == SYS_newfstatat) {
        path = rooted_path((const char *)arg_word_at(uc, 1), rooted_storage, &path_error);
        struct stat *out = (struct stat *)arg_word_at(uc, 2);
        int flags = (int)arg_word_at(uc, 3);
        if (!path) { set_result(uc, -(long)path_error); return; }
        if (!out) { set_result(uc, -EFAULT); return; }
        if (flags != 0) { set_result(uc, -ENOTSUP); return; }
        fd = guest_root_open(guest_root_fd, path, O_PATH | O_CLOEXEC, 0);
        if (fd < 0) { set_result(uc, -(long)errno); return; }
        int rc = fstat(fd, out);
        int saved_errno = errno;
        close(fd);
        ++trap_count;
        set_result(uc, rc < 0 ? -(long)saved_errno : 0);
        return;
    }
    set_result(uc, -ENOSYS);
}

static void install_openat_trap(void) {
#if defined(__x86_64__)
    const uint32_t expected_arch = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
    const uint32_t expected_arch = AUDIT_ARCH_AARCH64;
#endif
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, expected_arch, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_openat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_newfstatat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = { .len = (unsigned short)(sizeof(code) / sizeof(code[0])), .filter = code };
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsys_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSYS, &sa, NULL) < 0) { perror("sigaction"); exit(2); }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) { perror("PR_SET_NO_NEW_PRIVS"); exit(2); }
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) < 0) { perror("PR_SET_SECCOMP"); exit(2); }
}

static int expect_file(const char *path, const char *expected) {
    int fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0);
    if (fd < 0) { perror(path); return 1; }
    char buf[128] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 0 || strcmp(buf, expected) != 0) {
        fprintf(stderr, "content mismatch for %s: got '%s'\n", path, buf);
        return 1;
    }
    return 0;
}

static int expect_stat(const char *path, off_t expected_size) {
    struct stat st;
    int rc = (int)syscall(SYS_newfstatat, AT_FDCWD, path, &st, 0);
    if (rc < 0) { perror("newfstatat"); return 1; }
    if (st.st_size != expected_size) {
        fprintf(stderr, "stat size mismatch: got %lld expected %lld\n",
                (long long)st.st_size, (long long)expected_size);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s GUEST_ROOT\n", argv[0]); return 2; }
    guest_root_fd = open(argv[1], O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (guest_root_fd < 0) { perror("open guest root"); return 2; }
    install_openat_trap();
    if (expect_file("/system/etc/marker", "guest-root\n") ||
        expect_file("system/etc/marker", "guest-root\n") ||
        expect_file("/absolute-link", "guest-root\n") ||
        expect_stat("/system/etc/marker", 11)) return 1;
    int escaped = (int)syscall(SYS_openat, AT_FDCWD, "/../../etc/passwd", O_RDONLY | O_CLOEXEC, 0);
    if (escaped >= 0 || errno != EACCES) {
        fprintf(stderr, "root escape check failed: fd=%d errno=%d\n", escaped, errno);
        return 1;
    }
    if (trap_count != 5) {
        fprintf(stderr, "expected 5 trapped calls, saw %d\n", (int)trap_count);
        return 1;
    }
    puts("PASS: SIGSYS openat/newfstatat traps, guest-root paths, and traversal clamp");
    return 0;
}

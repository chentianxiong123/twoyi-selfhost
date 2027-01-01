// Hosted adapter for the pinned MIT tawcroot Binder client. No seccomp/loader hooks.
#pragma once
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "errno_neg.h"

#define TAWCROOT_RESERVED_FD_BASE 256
#define TAWC_SYS_mmap SYS_mmap
#define TAWC_SYS_madvise SYS_madvise
#define TAWC_SYS_fcntl SYS_fcntl
#define TAWC_SYS_memfd_create SYS_memfd_create
#define TAWC_SYS_ftruncate SYS_ftruncate
#define TAWC_SYS_sendmsg SYS_sendmsg
#define TAWC_SYS_recvmsg SYS_recvmsg
#define TAWC_SYS_socket SYS_socket
#define TAWC_SYS_connect SYS_connect
#define TAWC_SYS_setsockopt SYS_setsockopt
#define TAWC_SYS_gettid SYS_gettid
#define TAWC_SYS_tgkill SYS_tgkill
static inline long ac_raw(long nr, long a, long b, long c, long d, long e, long f) {
    long value = syscall(nr, a, b, c, d, e, f);
    return value == -1 ? -errno : value;
}
#define TAWC_RAW ac_raw
static inline long tawc_getpid(void) { return getpid(); }
static inline long tawc_close(int fd) { return ac_raw(SYS_close, fd, 0, 0, 0, 0, 0); }
static inline long tawc_munmap(void *p, size_t n) { return ac_raw(SYS_munmap, (long)p, n, 0, 0, 0, 0); }
static inline long tawc_mmap(long p, size_t n, int prot, int flags, int fd, long off) {
    return ac_raw(SYS_mmap, p, n, prot, flags, fd, off);
}
static inline long tawcroot_fd_record_reserved(int fd) { (void)fd; return 0; }
static inline void tawcroot_fd_forget_reserved(int fd) { (void)fd; }
static inline unsigned tawcroot_identity_euid(void) { return getuid(); }
static inline int tawc_starts_with(const char *a, const char *b) { return !strncmp(a, b, strlen(b)); }
static inline int tawc_streq(const char *a, const char *b) { return !strcmp(a, b); }
// Chromium can install a thread-synchronised filter while a Binder read is
// blocked. Its reply must still use kernel-checked user copies after
// process_vm_{readv,writev} starts returning ENOSYS. A private nonblocking pipe
// provides copy_from_user + copy_to_user without changing any signal handler
// or sandbox policy. No pipe or buffered data survives the call or a failure.
static inline long ac_pipe_copy(void *to, const void *from, size_t n) {
    int fds[2];
    if (syscall(SYS_pipe2, fds, O_CLOEXEC | O_NONBLOCK) < 0) return -1;
    long status = 0;
    for (size_t at = 0; at < n;) {
        size_t chunk = n - at > 4096 ? 4096 : n - at;
        long rc;
        do { rc = syscall(SYS_write, fds[1], (const void *)((uintptr_t)from + at), chunk); }
        while (rc < 0 && errno == EINTR);
        if (rc != (long)chunk) { if (rc >= 0) errno = EFAULT; status = -1; break; }
        do { rc = syscall(SYS_read, fds[0], (void *)((uintptr_t)to + at), chunk); }
        while (rc < 0 && errno == EINTR);
        if (rc != (long)chunk) { if (rc >= 0) errno = EFAULT; status = -1; break; }
        at += chunk;
    }
    int error = errno;
    syscall(SYS_close, fds[0]);
    syscall(SYS_close, fds[1]);
    errno = error;
    return status;
}
static inline long ac_copy_guest(void *to, const void *from, size_t n, int output,
                                 const char *site, int line) {
    if (!n) return 0;
    struct iovec local = {output ? (void *)from : to, n};
    struct iovec remote = {output ? to : (void *)from, n};
    static _Thread_local int unavailable[2];
    long rc = -1;
    if (!unavailable[output]) {
        rc = syscall(output ? SYS_process_vm_writev : SYS_process_vm_readv,
                     getpid(), &local, 1, &remote, 1, 0);
        if (rc < 0 && (errno == ENOSYS || errno == EPERM)) {
            unavailable[output] = errno;
            fprintf(stderr, "ContainerBinder: copy transport pid=%d tid=%ld direction=%s "
                    "process_vm_errno=%d fallback=private-pipe\n", getpid(),
                    syscall(SYS_gettid), output ? "out" : "in", unavailable[output]);
        }
    }
    if (unavailable[output]) rc = ac_pipe_copy(to, from, n) ? -1 : (long)n;
    if (rc == (long)n) return 0;
    int error = errno;
    static unsigned failures;
    if (__atomic_fetch_add(&failures, 1, __ATOMIC_RELAXED) < 8)
        fprintf(stderr, "ContainerBinder: copy %s pid=%d tid=%ld site=%s:%d via=%s size=%zu "
                "local=%p remote=%p result=%ld errno=%d\n",
                output ? "out" : "in", getpid(), syscall(SYS_gettid), site, line,
                unavailable[output] ? "pipe" : "process_vm", n, local.iov_base,
                remote.iov_base, rc, rc < 0 ? error : 0);
    errno = error;
    return -EFAULT;
}
#define tawc_copy_from_guest(to, n, from) ac_copy_guest(to, from, n, 0, __func__, __LINE__)
#define tawc_copy_to_guest(to, from, n) ac_copy_guest(to, from, n, 1, __func__, __LINE__)
typedef struct { long a,b,c,d,e,f; } tawcroot_syscall_args;

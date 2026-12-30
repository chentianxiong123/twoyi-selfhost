// Hosted adapter for the pinned MIT tawcroot Binder client. No seccomp/loader hooks.
#pragma once
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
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
static inline long tawc_copy_from_guest(void *to, size_t n, const void *from) {
    if (!n) return 0;
    struct iovec local = {to, n}, remote = {(void *)from, n};
    long rc = syscall(SYS_process_vm_readv, getpid(), &local, 1, &remote, 1, 0);
    return rc == (long)n ? 0 : -EFAULT;
}
static inline long tawc_copy_to_guest(void *to, const void *from, size_t n) {
    if (!n) return 0;
    struct iovec local = {(void *)from, n}, remote = {to, n};
    long rc = syscall(SYS_process_vm_writev, getpid(), &local, 1, &remote, 1, 0);
    return rc == (long)n ? 0 : -EFAULT;
}
typedef struct { long a,b,c,d,e,f; } tawcroot_syscall_args;

/* Loader shim M2b–M4.
 *
 * Raw mode (M2a regression):
 *   loader_shim GUEST_ELF [args...]
 *
 * Root mode (M2b):
 *   loader_shim --root ROOT EXE_REL [guest args...]
 *   - maps ROOT/EXE_REL and the Android linker named by its PT_INTERP
 *   - sets AT_BASE to the linker, AT_PHDR/ENTRY to the main
 *   - installs an AT_FDCWD-only seccomp TRAP for
 *     openat/newfstatat/faccessat/readlinkat
 *   - traps execve for a second guest handoff (single-threaded PIE probe)
 *   - reports the selected guest linker for /proc/self/exe
 *   - jumps to the linker entry (no exec, so the SIGSYS handler survives)
 *
 * Set SHIM_NO_TRAP=1 to skip seccomp (QEMU / debugging).
 */
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <ucontext.h>
#include <unistd.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif

#define STACK_SIZE (1UL << 20)
#define PAGE_MASK  (~0xfffUL)

struct image {
    uintptr_t bias;
    uintptr_t entry;
    uintptr_t phdr;
    uint16_t phnum;
    uint16_t phentsize;
    const char *interp;
};

static int elf_load(const char *path, struct image *img) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "open %s: %s\n", path, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fd, &st) < 0) { perror("fstat"); close(fd); return -1; }
    if (st.st_size < (off_t)sizeof(Elf64_Ehdr)) { close(fd); errno = ENOEXEC; return -1; }
    void *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) { perror("mmap elf"); close(fd); return -1; }

    const Elf64_Ehdr *eh = map;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_machine != EM_AARCH64 ||
        eh->e_phentsize != sizeof(Elf64_Phdr) ||
        eh->e_phoff > (size_t)st.st_size ||
        eh->e_phnum > ((size_t)st.st_size - eh->e_phoff) / sizeof(Elf64_Phdr)) {
        fprintf(stderr, "not an aarch64 ELF64: %s\n", path);
        munmap(map, (size_t)st.st_size); close(fd); return -1;
    }
    const Elf64_Phdr *ph = (const Elf64_Phdr *)((const char *)map + eh->e_phoff);
    /* Store a stable pointer before releasing the ELF header mapping. Only
       these two interpreters are provided in the relocatable guest tree. */
    static const char bootstrap[] = "/system/bin/bootstrap/linker64";
    static const char runtime[] = "/system/bin/linker64";
    img->interp = NULL;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_INTERP) continue;
        size_t off = ph[i].p_offset, len = ph[i].p_filesz;
        if (!img->interp && off <= (size_t)st.st_size && len <= (size_t)st.st_size - off) {
            const char *name = (const char *)map + off;
            if (len == sizeof(bootstrap) && !memcmp(name, bootstrap, len)) {
                img->interp = bootstrap;
                continue;
            }
            if (len == sizeof(runtime) && !memcmp(name, runtime, len)) {
                img->interp = runtime;
                continue;
            }
        }
        munmap(map, (size_t)st.st_size);
        close(fd);
        errno = ENOEXEC;
        return -1;
    }
    uintptr_t min_v = ~0UL, max_v = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        uintptr_t s = ph[i].p_vaddr & PAGE_MASK;
        uintptr_t e = (ph[i].p_vaddr + ph[i].p_memsz + 0xfff) & PAGE_MASK;
        if (s < min_v) min_v = s;
        if (e > max_v) max_v = e;
    }
    if (max_v <= min_v) { fprintf(stderr, "no PT_LOAD: %s\n", path); munmap(map, (size_t)st.st_size); close(fd); return -1; }
    size_t span = max_v - min_v;

    uintptr_t bias;
    void *reserve;
    if (eh->e_type == ET_DYN) {
        reserve = mmap(NULL, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (reserve == MAP_FAILED) { perror("reserve"); munmap(map, (size_t)st.st_size); close(fd); return -1; }
        bias = (uintptr_t)reserve - min_v;
    } else if (eh->e_type == ET_EXEC) {
        reserve = mmap((void *)min_v, span, PROT_NONE,
                       MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (reserve == MAP_FAILED) { perror("reserve exec"); munmap(map, (size_t)st.st_size); close(fd); return -1; }
        bias = 0;
    } else {
        fprintf(stderr, "unsupported ELF type %u: %s\n", eh->e_type, path);
        munmap(map, (size_t)st.st_size); close(fd); return -1;
    }

    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        int prot = 0;
        if (ph[i].p_flags & PF_R) prot |= PROT_READ;
        if (ph[i].p_flags & PF_W) prot |= PROT_WRITE;
        if (ph[i].p_flags & PF_X) prot |= PROT_EXEC;
        uintptr_t addr = bias + (ph[i].p_vaddr & PAGE_MASK);
        off_t off = (off_t)(ph[i].p_offset & PAGE_MASK);
        size_t mlen = (ph[i].p_filesz + (ph[i].p_vaddr & 0xfff) + 0xfff) & PAGE_MASK;
        if (mlen) {
            void *m = mmap((void *)addr, mlen, prot, MAP_FIXED | MAP_PRIVATE, fd, off);
            if (m == MAP_FAILED) { perror("mmap segment"); munmap(map, (size_t)st.st_size); close(fd); return -1; }
        }
        uintptr_t bss = bias + ph[i].p_vaddr + ph[i].p_filesz;
        uintptr_t end = bias + ph[i].p_vaddr + ph[i].p_memsz;
        if (end > bss) {
            uintptr_t bp = (bss + 0xfff) & PAGE_MASK;
            uintptr_t ep = (end + 0xfff) & PAGE_MASK;
            if (ep > bp) {
                void *m = mmap((void *)bp, ep - bp, prot,
                               MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (m == MAP_FAILED) { perror("mmap bss"); munmap(map, (size_t)st.st_size); close(fd); return -1; }
            }
            memset((void *)bss, 0, end - bss);
        }
    }

    img->bias = bias;
    img->entry = bias + eh->e_entry;
    img->phdr = bias + eh->e_phoff;
    img->phnum = eh->e_phnum;
    img->phentsize = eh->e_phentsize;
    munmap(map, (size_t)st.st_size);
    close(fd);
    return 0;
}

struct aux_ent { uint64_t type, val; };

static char *push_str(uintptr_t *pp, const char *s) {
    size_t n = strlen(s) + 1;
    *pp -= n;
    char *p = (char *)*pp;
    memcpy(p, s, n);
    return p;
}

static int build_stack(int argc, char **argv, char **envp,
                       const struct image *img, uintptr_t base, uintptr_t *sp_out, void *stk) {
    /* Reserve auxv, padding, random bytes, platform, argc and both NULLs.
       Bound the strings and pointers together before writing to the stack. */
    if (argc < 1 || !argv || !argv[0]) { errno = EINVAL; return -1; }
    size_t room = STACK_SIZE - 32 * sizeof(struct aux_ent) - 128;
    int envc = 0;
    for (int i = -1; i < argc; ++i) {
        size_t n = strlen(argv[i < 0 ? 0 : i]) + 1; /* include AT_EXECFN */
        if (room < sizeof(char *) || n > room - sizeof(char *)) goto too_big;
        room -= n + sizeof(char *);
    }
    while (envp && envp[envc]) {
        size_t n = strlen(envp[envc++]) + 1;
        if (room < sizeof(char *) || n > room - sizeof(char *)) goto too_big;
        room -= n + sizeof(char *);
    }
    if (!stk) stk = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stk == MAP_FAILED) { perror("mmap stack"); return -1; }
    uintptr_t p = (uintptr_t)stk + STACK_SIZE;

    char *exe = push_str(&p, argv[0]);
    /* AndroidRuntime::setArgv0 clears the entire argument block starting at
       argv[0]. As on Linux the strings must be consecutive in ascending order. */
    for (int i = envc; i-- > 0;) push_str(&p, envp[i]);
    uintptr_t env_strings = p;
    for (int i = argc; i-- > 0;) push_str(&p, argv[i]);
    uintptr_t arg_strings = p;
    char *platform = push_str(&p, "aarch64");

    p -= 16;
    uint8_t *random = (uint8_t *)p;
    const uint8_t *host_random = (const uint8_t *)getauxval(AT_RANDOM);
    if (host_random) memcpy(random, host_random, 16);
    else memset(random, 0, 16);

    struct aux_ent a[32];
    int n = 0;
#define A(t, v) do { a[n].type = (t); a[n].val = (uint64_t)(v); n++; } while (0)
    A(AT_PHDR, img->phdr);
    A(AT_PHNUM, img->phnum);
    A(AT_PHENT, img->phentsize);
    A(AT_ENTRY, img->entry);
    A(AT_BASE, base);
    A(AT_FLAGS, 0);
    A(AT_PAGESZ, getauxval(AT_PAGESZ) ? getauxval(AT_PAGESZ) : 4096);
    A(AT_CLKTCK, getauxval(AT_CLKTCK));
    A(AT_HWCAP, getauxval(AT_HWCAP));
    A(AT_HWCAP2, getauxval(AT_HWCAP2));
    A(AT_UID, getauxval(AT_UID));
    A(AT_EUID, getauxval(AT_EUID));
    A(AT_GID, getauxval(AT_GID));
    A(AT_EGID, getauxval(AT_EGID));
    A(AT_SECURE, 0);
    A(AT_RANDOM, random);
    A(AT_EXECFN, exe);
    A(AT_PLATFORM, platform);
    uint64_t vdso = getauxval(AT_SYSINFO_EHDR);
    if (vdso) A(AT_SYSINFO_EHDR, vdso);
    A(AT_NULL, 0);
#undef A

    /* Keep the initial stack in the kernel's contiguous layout:
     * argc, argv[], NULL, envp[], NULL, auxv[].  In particular, envp[] must
     * start immediately after argv's NULL; padding there makes the linker
     * read the wrong words as the environment and auxv. */
    uintptr_t aux_start = (p - (uintptr_t)n * sizeof(struct aux_ent)) & ~0xfUL;
    if (((argc + envc) & 1) == 0) aux_start -= sizeof(uintptr_t);
    if (aux_start < (uintptr_t)stk) return -1;
    memcpy((void *)aux_start, a, (size_t)n * sizeof(struct aux_ent));

    uintptr_t env_start = aux_start - (uintptr_t)(envc + 1) * sizeof(uintptr_t);
    uintptr_t *ep = (uintptr_t *)env_start;
    for (int i = 0; i < envc; i++) {
        ep[i] = env_strings;
        env_strings += strlen((const char *)env_strings) + 1;
    }
    ep[envc] = 0;

    size_t argv_bytes = (size_t)(argc + 1) * sizeof(uintptr_t);
    uintptr_t argv_start = env_start - argv_bytes;
    uintptr_t *ap = (uintptr_t *)argv_start;
    for (int i = 0; i < argc; i++) {
        ap[i] = arg_strings;
        arg_strings += strlen((const char *)arg_strings) + 1;
    }
    ap[argc] = 0;

    uintptr_t sp = argv_start - sizeof(uintptr_t);
    if (sp & 0xfUL) return -1;
    *(uintptr_t *)sp = (uintptr_t)argc;
    *sp_out = sp;
    return 0;

too_big:
    errno = E2BIG;
    return -1;
}

static void __attribute__((noreturn)) jump_to(uintptr_t sp, uintptr_t entry) {
    /* The kernel's ELF loader hands the interpreter stack pointer in x0;
       __dl___linker_init reads argc from [x0]. Mirror that exactly. */
    register uintptr_t stack __asm__("x0") = sp;
    register uintptr_t target __asm__("x1") = entry;
    __asm__ volatile("mov sp, %0\n\tbr %1"
                     :: "r"(stack), "r"(target) : "memory");
    __builtin_unreachable();
}

/* ---------------- seccomp TRAP ---------------- */

static int guest_root_fd = -1;
static int host_root_fd = -1;
static int report_fd = -1;
static char root_prefix[PATH_MAX];
static size_t root_prefix_len;
static const char *guest_linker;
static size_t guest_linker_len;
static int kernel_exec_control;
static int shim_exec_guest(const char *rel, char *const argv[], char *const envp[]);

static inline long raw6(long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
                     : "memory");
    return x0;
}

static size_t sl_strnlen(const char *s, size_t max) {
    size_t n = 0;
    while (n < max && s[n]) n++;
    return n;
}
static int sl_memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
static void sl_memcpy(void *d, const void *s, size_t n) {
    unsigned char *x = d; const unsigned char *y = s;
    for (size_t i = 0; i < n; i++) x[i] = y[i];
}

/* path -> relative path + which root fd. Returns 0 or -errno. */
static int translate(const char *path, char *out, size_t outsz, int *pass_host) {
    if (!path) return -EFAULT;
    size_t n = sl_strnlen(path, PATH_MAX);
    if (n >= PATH_MAX) return -ENAMETOOLONG;
    *pass_host = 0;
    const char *p = path;
    if (n >= 5 && sl_memcmp(p, "/proc", 5) == 0 && (n == 5 || p[5] == '/')) {
        *pass_host = 1;
    } else if (n >= 4 && sl_memcmp(p, "/dev", 4) == 0 && (n == 4 || p[4] == '/')) {
        *pass_host = 1;
    } else if (n >= 4 && sl_memcmp(p, "/sys", 4) == 0 && (n == 4 || p[4] == '/')) {
        *pass_host = 1;
    } else if (root_prefix_len && n >= root_prefix_len &&
               sl_memcmp(p, root_prefix, root_prefix_len) == 0 &&
               (n == root_prefix_len || p[root_prefix_len] == '/')) {
        *pass_host = 1;
    }

    if (*pass_host || p[0] == '/') p++;

    /* reject traversal components; the min root is trusted, but keep the clamp */
    const char *q = p;
    while (*q) {
        const char *s = q;
        while (*q && *q != '/') q++;
        size_t len = (size_t)(q - s);
        if (len == 2 && s[0] == '.' && s[1] == '.') return -EACCES;
        if (*q == '/') q++;
    }
    while (*p == '/') p++;
    size_t m = sl_strnlen(p, PATH_MAX);
    if (m == 0) {
        if (outsz < 2) return -ENAMETOOLONG;
        out[0] = '.'; out[1] = 0;
        return 0;
    }
    if (m + 1 > outsz) return -ENAMETOOLONG;
    sl_memcpy(out, p, m + 1);
    return 0;
}

static void raw_put(const char *s, size_t n) {
    if (report_fd >= 0) raw6(SYS_write, report_fd, (long)s, n, 0, 0, 0);
}

#define RAW_PUT_LITERAL(lit) raw_put((lit), sizeof(lit) - 1)

static void raw_hex(unsigned long v) {
    static const char digits[] = "0123456789abcdef";
    char buf[2 * sizeof(unsigned long)];
    int i = 0;
    do {
        buf[i++] = digits[v & 0xf];
        v >>= 4;
    } while (v);
    char rev[2 * sizeof(unsigned long)];
    for (int j = 0; j < i; j++) rev[j] = buf[i - 1 - j];
    raw_put(rev, (size_t)i);
}

static void sigsys_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    if (!info || info->si_code != SYS_SECCOMP) {
        raw6(SYS_exit_group, 128 + SIGSYS, 0, 0, 0, 0, 0);
    }
    ucontext_t *uc = opaque;
    long nr = info->si_syscall;
    char rel[PATH_MAX];
    int host = 0;
    int rc;
    long ret;
    const char *path_arg = (const char *)uc->uc_mcontext.regs[
            nr == SYS_execve ? 0 : 1];
    if (report_fd >= 0) {
        RAW_PUT_LITERAL("\nTRAP nr=0x");
        raw_hex((unsigned long)nr);
        if (nr == SYS_rt_sigaction) {
            RAW_PUT_LITERAL(" sig=0x");
            raw_hex((unsigned long)uc->uc_mcontext.regs[0]);
        } else {
            RAW_PUT_LITERAL(" path=");
            if (path_arg) {
                size_t pl = sl_strnlen(path_arg, 96);
                raw_put(path_arg, pl);
            } else {
                RAW_PUT_LITERAL("(null)");
            }
        }
    }

    if (nr == SYS_execve) {
        const char *path = (const char *)uc->uc_mcontext.regs[0];
        char *const *argv = (char *const *)uc->uc_mcontext.regs[1];
        char *const *envp = (char *const *)uc->uc_mcontext.regs[2];
        rc = translate(path, rel, sizeof(rel), &host);
        if (rc < 0 || host) {
            ret = rc < 0 ? rc : -EACCES;
        } else if (kernel_exec_control) {
            /* Static control only. Kernel exec resets caught signals. */
            long fd = raw6(SYS_openat, guest_root_fd, (long)rel,
                           O_RDONLY | O_CLOEXEC, 0, 0, 0);
            ret = fd;
            if (fd >= 0) {
                RAW_PUT_LITERAL("\nEXEC_KERNEL_CONTROL\n");
                ret = raw6(SYS_execveat, fd, (long)"", (long)argv,
                           (long)envp, AT_EMPTY_PATH, 0);
                raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            }
        } else {
            RAW_PUT_LITERAL("\nEXEC_GUEST_BEGIN\n");
            ret = shim_exec_guest(rel, argv, envp);
        }
    } else if (nr == SYS_openat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int flags = (int)uc->uc_mcontext.regs[2];
        mode_t mode = (mode_t)uc->uc_mcontext.regs[3];
        rc = translate(path, rel, sizeof(rel), &host);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_openat, host ? host_root_fd : guest_root_fd,
                        (long)rel, flags, mode, 0, 0);
    } else if (nr == SYS_newfstatat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        void *st = (void *)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        rc = translate(path, rel, sizeof(rel), &host);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_newfstatat, host ? host_root_fd : guest_root_fd,
                        (long)rel, (long)st, flags, 0, 0);
    } else if (nr == SYS_faccessat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int mode = (int)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        rc = translate(path, rel, sizeof(rel), &host);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_faccessat, host ? host_root_fd : guest_root_fd,
                        (long)rel, mode, flags, 0, 0);
    } else if (nr == SYS_readlinkat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        char *buf = (char *)uc->uc_mcontext.regs[2];
        size_t sz = (size_t)uc->uc_mcontext.regs[3];
        if (path && sl_strnlen(path, PATH_MAX) == 14 &&
            sl_memcmp(path, "/proc/self/exe", 14) == 0) {
            if (sz > guest_linker_len) {
                sl_memcpy(buf, guest_linker, guest_linker_len);
                ret = (long)guest_linker_len;
            } else {
                ret = -ERANGE;
            }
        } else {
            rc = translate(path, rel, sizeof(rel), &host);
            if (rc < 0) ret = rc;
            else ret = raw6(SYS_readlinkat, host ? host_root_fd : guest_root_fd,
                            (long)rel, (long)buf, sz, 0, 0);
        }
    } else if (nr == SYS_rt_sigaction &&
               (int)uc->uc_mcontext.regs[0] == SIGSYS) {
        /* The guest linker installs bionic's debuggerd SIGSYS handler after
         * startup. Keep ours in place; a later seccomp path trap must reach
         * this handler, not the guest crash reporter. */
        ret = 0;
    } else {
        ret = -ENOSYS;
    }

    /* arm64 seccomp trap context already points past svc; advancing pc would
     * skip the instruction following the trapped syscall. */
    uc->uc_mcontext.regs[0] = (uint64_t)ret;
    if (report_fd >= 0) {
        RAW_PUT_LITERAL(" -> ");
        if (ret < 0) {
            RAW_PUT_LITERAL("-");
            raw_hex((unsigned long)(-ret));
        } else {
            raw_hex((unsigned long)ret);
        }
        RAW_PUT_LITERAL("\n");
    }
}

static void sigsegv_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    ucontext_t *uc = opaque;
    RAW_PUT_LITERAL("\nSEGV pc=0x");
    raw_hex(uc ? uc->uc_mcontext.pc : 0);
    RAW_PUT_LITERAL(" addr=0x");
    raw_hex((unsigned long)(info ? info->si_addr : 0));
    RAW_PUT_LITERAL(" x0=0x");
    raw_hex(uc ? (unsigned long)uc->uc_mcontext.regs[0] : 0);
    RAW_PUT_LITERAL(" x30=0x");
    raw_hex(uc ? (unsigned long)uc->uc_mcontext.regs[30] : 0);
    RAW_PUT_LITERAL(" sp=0x");
    raw_hex(uc ? (unsigned long)uc->uc_mcontext.sp : 0);
    RAW_PUT_LITERAL("\n");
    raw6(SYS_exit_group, 139, 0, 0, 0, 0, 0);
}

static void install_trap(void) {
    /* Diagnostic SEGV capture must be armed first: if the crash happens before
       the first trapped syscall we still need PC/address. */
    struct sigaction segv;
    memset(&segv, 0, sizeof(segv));
    segv.sa_sigaction = sigsegv_handler;
    segv.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&segv.sa_mask);
    sigaction(SIGSEGV, &segv, NULL);
#ifdef SHIM_NO_TRAP_DEFAULT
    if (1)
#else
    if (getenv("SHIM_NO_TRAP"))
#endif
    {
        /* A direct linker jump does not apply FD_CLOEXEC. The diagnostic
           without path translation has no further use for either root. */
        close(guest_root_fd);
        close(host_root_fd);
        guest_root_fd = host_root_fd = -1;
        if (report_fd >= 0) dprintf(report_fd, "TRAP_SKIPPED\n");
        return;
    }
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0),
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
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_faccessat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_readlinkat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_execve, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_rt_sigaction, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SIGSYS, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = {
        .len = (unsigned short)(sizeof(code) / sizeof(code[0])),
        .filter = code,
    };
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsys_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSYS, &sa, NULL) < 0) { perror("sigaction"); return; }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) { perror("no_new_privs"); return; }
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) < 0) { perror("seccomp"); return; }
    if (report_fd >= 0) dprintf(report_fd, "TRAP_INSTALLED\n");
}

static int load_interpreter(const struct image *main_img, struct image *linker_img) {
    if (!main_img->interp) return -ENOEXEC;
    char path[PATH_MAX];
    int n = snprintf(path, sizeof(path), "%s%s", root_prefix, main_img->interp);
    if (n < 0 || n >= (int)sizeof(path)) return -ENAMETOOLONG;
    if (elf_load(path, linker_img) < 0) return -(errno ? errno : ENOEXEC);
    return 0;
}

static void select_interpreter(const struct image *main_img) {
    guest_linker = main_img->interp;
    guest_linker_len = strlen(guest_linker);
}

/* Build guest argv/stack and jump into the linker. Never returns on success.
 * Exported for the Android JNI probe: the fork child calls it directly, so no
 * execve(2) of an app-data ELF is needed (Android blocks that on Enforcing). */
int shim_run_root(const char *root, const char *exe_rel_in,
                         int nargs, char **nargv, char **envp) {
    const char *rp = getenv("SHIM_REPORT");
    if (rp && report_fd < 0)
        report_fd = !strcmp(rp, "/dev/stderr") ? fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3)
            : open(rp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    kernel_exec_control = getenv("SHIM_KERNEL_EXEC_CONTROL") != NULL;
    if (kernel_exec_control && report_fd >= 0 && dup2(report_fd, STDOUT_FILENO) < 0)
        return -1;
    const char *exe_rel = exe_rel_in;
    while (*exe_rel == '/') exe_rel++;

    char root_abs[PATH_MAX];
    if (!realpath(root, root_abs)) {
        fprintf(stderr, "realpath %s: %s\n", root, strerror(errno));
        return -1;
    }
    size_t rl = strlen(root_abs);
    while (rl > 1 && root_abs[rl - 1] == '/') root_abs[--rl] = 0;
    snprintf(root_prefix, sizeof(root_prefix), "%s", root_abs);
    root_prefix_len = strlen(root_prefix);

    guest_root_fd = open(root_abs, O_PATH | O_DIRECTORY | O_CLOEXEC);
    host_root_fd = open("/", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (guest_root_fd < 0 || host_root_fd < 0) {
        fprintf(stderr, "open roots: %s\n", strerror(errno));
        return -1;
    }

    char main_path[PATH_MAX], exe_guest[PATH_MAX];
    snprintf(main_path, sizeof(main_path), "%s/%s", root_abs, exe_rel);
    snprintf(exe_guest, sizeof(exe_guest), "/%s", exe_rel);

    struct image main_img, linker_img;
    if (elf_load(main_path, &main_img) < 0) return -1;
    int rc = load_interpreter(&main_img, &linker_img);
    if (rc < 0) return rc;
    select_interpreter(&main_img);

    int gac = 1 + nargs;
    char **gav = calloc((size_t)gac + 1, sizeof(char *));
    if (!gav) return -1;
    gav[0] = exe_guest;
    for (int i = 0; i < nargs; i++) gav[i + 1] = nargv[i];

    uintptr_t sp;
    /* ART derives the main thread bounds from /proc/self/stat. Keep the
       standalone handoff on that thread's real stack. JNI and repeated
       handoffs have different stack budgets and retain separate mappings. */
    void *initial = NULL;
#ifndef SHIM_LIB
    if (getenv("SHIM_MAIN_STACK")) initial = __builtin_alloca(STACK_SIZE);
#endif
    if (build_stack(gac, gav, envp, &main_img, linker_img.bias, &sp, initial) < 0) return -1;
    if (report_fd >= 0) {
        dprintf(report_fd,
                "MODE=root\nROOT=%s\nEXE=%s\nLINKER=%s\n"
                "MAIN_BASE=0x%lx\nMAIN_ENTRY=0x%lx\nLINKER_BASE=0x%lx\nLINKER_ENTRY=0x%lx\nSP=0x%lx\n",
                root_abs, exe_guest, guest_linker,
                (unsigned long)main_img.bias, (unsigned long)main_img.entry,
                (unsigned long)linker_img.bias, (unsigned long)linker_img.entry,
                (unsigned long)sp);
    }
    install_trap();
    if (report_fd >= 0) {
        RAW_PUT_LITERAL("\nJUMP pc=0x");
        raw_hex((unsigned long)linker_img.entry);
        RAW_PUT_LITERAL(" sp=0x");
        raw_hex((unsigned long)sp);
        RAW_PUT_LITERAL("\n");
        if (guest_root_fd < 0) {
            close(report_fd);
            report_fd = -1;
        }
    }
    jump_to(sp, linker_img.entry);
}

static int shim_exec_guest(const char *rel, char *const argv[], char *const envp[]) {
    RAW_PUT_LITERAL("EXEC_GUEST_ENTER\n");
    RAW_PUT_LITERAL("EXEC_PID=0x");
    raw_hex(raw6(SYS_getpid, 0, 0, 0, 0, 0, 0));
    RAW_PUT_LITERAL("\n");
    char main_path[PATH_MAX];
    char exe_guest[PATH_MAX];
    if (snprintf(main_path, sizeof(main_path), "%s/%s", root_prefix, rel)
            >= (int)sizeof(main_path) ||
        snprintf(exe_guest, sizeof(exe_guest), "/%s", rel)
            >= (int)sizeof(exe_guest)) return -ENAMETOOLONG;

    struct image main_img, linker_img;
    RAW_PUT_LITERAL("EXEC_LOAD_MAIN\n");
    if (elf_load(main_path, &main_img) < 0) return -(errno ? errno : ENOEXEC);
    RAW_PUT_LITERAL("EXEC_LOAD_LINKER\n");
    int rc = load_interpreter(&main_img, &linker_img);
    if (rc < 0) return rc;
    RAW_PUT_LITERAL("EXEC_LOAD_DONE\n");

    char *fallback_argv[2] = {exe_guest, NULL};
    if (!argv || !argv[0]) argv = fallback_argv;
    int argc = 0;
    while (argv[argc]) {
        if (++argc >= 4096) return -E2BIG;
    }
    uintptr_t sp;
    if (build_stack(argc, (char **)argv, (char **)envp,
                    &main_img, linker_img.bias, &sp, NULL) < 0)
        return -(errno ? errno : ENOMEM);
    select_interpreter(&main_img);
    RAW_PUT_LITERAL("EXEC_STACK_DONE\n");

    if (report_fd >= 0) {
        RAW_PUT_LITERAL("\nEXEC_HANDOFF exe=");
        raw_put(exe_guest, sl_strnlen(exe_guest, sizeof(exe_guest)));
        RAW_PUT_LITERAL(" linker=");
        raw_put(guest_linker, guest_linker_len);
        RAW_PUT_LITERAL(" entry=0x");
        raw_hex((unsigned long)linker_img.entry);
        RAW_PUT_LITERAL("\n");
    }
    jump_to(sp, linker_img.entry);
}

#ifndef SHIM_LIB
int main(int argc, char **argv, char **envp) {
    const char *rp = getenv("SHIM_REPORT");
    if (rp) report_fd = !strcmp(rp, "/dev/stderr") ? fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3)
            : open(rp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

    if (argc >= 4 && strcmp(argv[1], "--root") == 0) {
        (void)shim_run_root(argv[2], argv[3],
                            argc > 4 ? argc - 4 : 0,
                            argc > 4 ? &argv[4] : NULL, envp);
        return 2;
    }

    if (argc < 2) { fprintf(stderr, "usage: %s [--root ROOT EXE_REL] GUEST_ELF [args...]\n", argv[0]); return 2; }
    struct image img;
    if (elf_load(argv[1], &img) < 0) return 2;
    uintptr_t sp;
    if (build_stack(argc - 1, &argv[1], envp, &img, 0, &sp, NULL) < 0) return 2;
    fprintf(stderr, "SHIM: entry=0x%lx phdr=0x%lx sp=0x%lx\n",
            (unsigned long)img.entry, (unsigned long)img.phdr, (unsigned long)sp);
    jump_to(sp, img.entry);
}
#endif /* SHIM_LIB */

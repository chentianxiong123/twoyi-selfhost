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
#include <sys/un.h>
#include <sys/socket.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif
#ifndef SYS_accept
#define SYS_accept 202
#endif
#ifndef SYS_faccessat2
#define SYS_faccessat2 439
#endif
#ifndef SYS_fchmodat2
#define SYS_fchmodat2 452
#endif
#ifndef CLONE_VM
#define CLONE_VM 0x00000100
#endif
#ifndef CLONE_VFORK
#define CLONE_VFORK 0x00004000
#endif
#ifndef CLONE_THREAD
#define CLONE_THREAD 0x00010000
#endif
#ifndef PATH_FD_MIN
#define PATH_FD_MIN 1000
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
    char interp_buf[PATH_MAX];
};

/* ---- raw-syscall safe primitives (usable inside the SIGSYS handler) ---- */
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

/* A distinct syscall site lets the socket filter recognize handler calls
 * without a process-global sockaddr sentinel. Address storage must belong to
 * this signal invocation: ART threads connect to different services at once.
 * A lock held across a blocking connect could deadlock another guest thread. */
extern const char shim_socket_resume[] __attribute__((visibility("hidden")));
__attribute__((naked, noinline)) static long raw_socket(
        long n __attribute__((unused)), long fd __attribute__((unused)),
        const void *addr __attribute__((unused)), long len __attribute__((unused))) {
    __asm__ volatile(
        "mov x8, x0\n"
        "mov x0, x1\n"
        "mov x1, x2\n"
        "mov x2, x3\n"
        "svc #0\n"
        ".global shim_socket_resume\n"
        ".hidden shim_socket_resume\n"
        "shim_socket_resume:\n"
        "ret\n");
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
static void sl_memset(void *d, int c, size_t n) {
    unsigned char *x = d;
    for (size_t i = 0; i < n; i++) x[i] = (unsigned char)c;
}

/* Host auxv values captured before leaving host libc context; build_stack()
 * is invoked from the guest's SIGSYS handler for execve, where calling bionic
 * getauxval (or any bionic libc function touching TLS) is unsafe. */
static uintptr_t ax_random_ptr, ax_pagesz = 4096, ax_clktck, ax_hwcap, ax_hwcap2;
static uintptr_t ax_uid, ax_euid, ax_gid, ax_egid, ax_sysinfo_ehdr;
static void capture_aux(void) {
    ax_random_ptr = (uintptr_t)getauxval(AT_RANDOM);
    uintptr_t p = (uintptr_t)getauxval(AT_PAGESZ);
    ax_pagesz = p ? p : 4096;
    ax_clktck = (uintptr_t)getauxval(AT_CLKTCK);
    ax_hwcap = (uintptr_t)getauxval(AT_HWCAP);
    ax_hwcap2 = (uintptr_t)getauxval(AT_HWCAP2);
    ax_uid = (uintptr_t)getauxval(AT_UID);
    ax_euid = (uintptr_t)getauxval(AT_EUID);
    ax_gid = (uintptr_t)getauxval(AT_GID);
    ax_egid = (uintptr_t)getauxval(AT_EGID);
    ax_sysinfo_ehdr = (uintptr_t)getauxval(AT_SYSINFO_EHDR);
}

#define PATH_ROOT 0
#define PATH_HOST 1
#define PATH_CWD  2
static long path_base(int mode);

static int elf_load(const char *path, struct image *img) {
    long fd;
    if (path[0] == '/') {
        long base = path_base(PATH_HOST);
        if (base < 0) return (int)base;
        fd = raw6(SYS_openat, base, (long)(path + 1), O_RDONLY | O_CLOEXEC, 0, 0, 0);
    } else {
        fd = raw6(SYS_openat, AT_FDCWD, (long)path, O_RDONLY | O_CLOEXEC, 0, 0, 0);
    }
    if (fd < 0) return (int)fd;
    long sz = raw6(SYS_lseek, fd, 0, SEEK_END, 0, 0, 0);
    if (sz < (long)sizeof(Elf64_Ehdr)) {
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return -ENOEXEC;
    }
    long map = raw6(SYS_mmap, 0, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map < 0) {
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return (int)map;
    }
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)map;
    if (sl_memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_machine != EM_AARCH64 ||
        eh->e_phentsize != sizeof(Elf64_Phdr) ||
        eh->e_phoff > (size_t)sz ||
        eh->e_phnum > ((size_t)sz - eh->e_phoff) / sizeof(Elf64_Phdr)) {
        raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return -ENOEXEC;
    }
    const Elf64_Phdr *ph = (const Elf64_Phdr *)((const char *)map + eh->e_phoff);
    img->interp = NULL;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_INTERP) continue;
        size_t off = ph[i].p_offset, len = ph[i].p_filesz;
        if (!img->interp && off <= (size_t)sz && len <= (size_t)sz - off &&
            len > 0 && len < sizeof(img->interp_buf)) {
            const char *name = (const char *)map + off;
            sl_memcpy(img->interp_buf, name, len);
            if (img->interp_buf[len - 1] == 0) len--;
            img->interp_buf[len] = 0;
            img->interp = img->interp_buf;
            continue;
        }
        raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return -ENOEXEC;
    }
    uintptr_t min_v = ~0UL, max_v = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        uintptr_t s = ph[i].p_vaddr & PAGE_MASK;
        uintptr_t e = (ph[i].p_vaddr + ph[i].p_memsz + 0xfff) & PAGE_MASK;
        if (s < min_v) min_v = s;
        if (e > max_v) max_v = e;
    }
    if (max_v <= min_v) {
        raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return -ENOEXEC;
    }
    size_t span = max_v - min_v;

    uintptr_t bias;
    long reserve;
    if (eh->e_type == ET_DYN) {
        reserve = raw6(SYS_mmap, 0, (long)span, PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (reserve < 0) {
            raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
            raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            return (int)reserve;
        }
        bias = (uintptr_t)reserve - min_v;
    } else if (eh->e_type == ET_EXEC) {
        reserve = raw6(SYS_mmap, (long)min_v, (long)span, PROT_NONE,
                       MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (reserve < 0) {
            raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
            raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            return (int)reserve;
        }
        bias = 0;
    } else {
        raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
        raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        return -ENOEXEC;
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
            long m = raw6(SYS_mmap, (long)addr, (long)mlen, prot,
                          MAP_FIXED | MAP_PRIVATE, fd, (long)off);
            if (m < 0) {
                raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
                raw6(SYS_close, fd, 0, 0, 0, 0, 0);
                return (int)m;
            }
        }
        uintptr_t bss = bias + ph[i].p_vaddr + ph[i].p_filesz;
        uintptr_t end = bias + ph[i].p_vaddr + ph[i].p_memsz;
        if (end > bss) {
            uintptr_t bp = (bss + 0xfff) & PAGE_MASK;
            uintptr_t ep = (end + 0xfff) & PAGE_MASK;
            if (ep > bp) {
                long m = raw6(SYS_mmap, (long)bp, (long)(ep - bp), prot,
                              MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (m < 0) {
                    raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
                    raw6(SYS_close, fd, 0, 0, 0, 0, 0);
                    return (int)m;
                }
            }
            sl_memset((void *)bss, 0, end - bss);
        }
    }

    img->bias = bias;
    img->entry = bias + eh->e_entry;
    img->phdr = bias + min_v + eh->e_phoff;
    img->phnum = eh->e_phnum;
    img->phentsize = eh->e_phentsize;
    raw6(SYS_munmap, map, sz, 0, 0, 0, 0);
    raw6(SYS_close, fd, 0, 0, 0, 0, 0);
    return 0;
}

struct aux_ent { uint64_t type, val; };

static char *push_str(uintptr_t *pp, const char *s) {
    size_t n = sl_strnlen(s, 262144) + 1;
    *pp -= n;
    char *p = (char *)*pp;
    sl_memcpy(p, s, n);
    return p;
}

static int build_stack(int argc, char **argv, char **envp,
                       const struct image *img, uintptr_t base, uintptr_t *sp_out, void *stk) {
    /* Reserve auxv, padding, random bytes, platform, argc and both NULLs.
       Bound the strings and pointers together before writing to the stack. */
    if (argc < 1 || !argv || !argv[0]) return -EINVAL;
    size_t room = STACK_SIZE - 32 * sizeof(struct aux_ent) - 128;
    int envc = 0;
    for (int i = -1; i < argc; ++i) {
        size_t n = sl_strnlen(argv[i < 0 ? 0 : i], 262144) + 1; /* include AT_EXECFN */
        if (room < sizeof(char *) || n > room - sizeof(char *)) return -E2BIG;
        room -= n + sizeof(char *);
    }
    while (envp && envp[envc]) {
        size_t n = sl_strnlen(envp[envc++], 262144) + 1;
        if (room < sizeof(char *) || n > room - sizeof(char *)) return -E2BIG;
        room -= n + sizeof(char *);
    }
    if (!stk) {
        long m = raw6(SYS_mmap, 0, STACK_SIZE, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m < 0) return (int)m;
        stk = (void *)m;
    }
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
    if (ax_random_ptr)
        sl_memcpy(random, (const void *)ax_random_ptr, 16);
    else
        sl_memset(random, 0, 16);

    struct aux_ent a[32];
    int n = 0;
#define A(t, v) do { a[n].type = (t); a[n].val = (uint64_t)(v); n++; } while (0)
    A(AT_PHDR, img->phdr);
    A(AT_PHNUM, img->phnum);
    A(AT_PHENT, img->phentsize);
    A(AT_ENTRY, img->entry);
    A(AT_BASE, base);
    A(AT_FLAGS, 0);
    A(AT_PAGESZ, ax_pagesz);
    A(AT_CLKTCK, ax_clktck);
    A(AT_HWCAP, ax_hwcap);
    A(AT_HWCAP2, ax_hwcap2);
    A(AT_UID, ax_uid);
    A(AT_EUID, ax_euid);
    A(AT_GID, ax_gid);
    A(AT_EGID, ax_egid);
    A(AT_SECURE, 0);
    A(AT_RANDOM, random);
    A(AT_EXECFN, exe);
    A(AT_PLATFORM, platform);
    if (ax_sysinfo_ehdr) A(AT_SYSINFO_EHDR, ax_sysinfo_ehdr);
    A(AT_NULL, 0);
#undef A

    /* Keep the initial stack in the kernel's contiguous layout:
     * argc, argv[], NULL, envp[], NULL, auxv[].  In particular, envp[] must
     * start immediately after argv's NULL; padding there makes the linker
     * read the wrong words as the environment and auxv. */
    uintptr_t aux_start = (p - (uintptr_t)n * sizeof(struct aux_ent)) & ~0xfUL;
    if (((argc + envc) & 1) == 0) aux_start -= sizeof(uintptr_t);
    if (aux_start < (uintptr_t)stk) return -EINVAL;
    sl_memcpy((void *)aux_start, a, (size_t)n * sizeof(struct aux_ent));

    uintptr_t env_start = aux_start - (uintptr_t)(envc + 1) * sizeof(uintptr_t);
    uintptr_t *ep = (uintptr_t *)env_start;
    for (int i = 0; i < envc; i++) {
        ep[i] = env_strings;
        env_strings += sl_strnlen((const char *)env_strings, 262144) + 1;
    }
    ep[envc] = 0;

    size_t argv_bytes = (size_t)(argc + 1) * sizeof(uintptr_t);
    uintptr_t argv_start = env_start - argv_bytes;
    uintptr_t *ap = (uintptr_t *)argv_start;
    for (int i = 0; i < argc; i++) {
        ap[i] = arg_strings;
        arg_strings += sl_strnlen((const char *)arg_strings, 262144) + 1;
    }
    ap[argc] = 0;

    uintptr_t sp = argv_start - sizeof(uintptr_t);
    if (sp & 0xfUL) return -EINVAL;
    *(uintptr_t *)sp = (uintptr_t)argc;
    *sp_out = sp;
    return 0;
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
/* SHIM_LINK_COPY=1: linkat() is refused by SELinux on app_data_file
   (EACCES/EPERM, hard links are not allowed there).  With this switch the
   shim falls back to a byte copy so package managers (apk, npm) can finish.
   The result is a plain file -- st_nlink stays 1 -- and every fallback is
   written to the report as "linkat->copy".  Off by default: never fake a
   hard link silently. */
static int link_copy_enabled;
static char root_prefix[PATH_MAX];
static size_t root_prefix_len;
static char guest_cwd[PATH_MAX] = ".";
static int guest_cwd_mode = 0;
static char shim_statfs_path[PATH_MAX];
#ifdef SHIM_PRIVATE_DEV
/* Guest init owns just this immutable property snapshot. The backing file
 * stays owned by the application. Never change process or host credentials. */
static struct stat guest_properties;
static void property_metadata(struct stat *st) {
    if (guest_properties.st_ino && st->st_ino == guest_properties.st_ino &&
        st->st_dev == guest_properties.st_dev && st->st_uid == guest_properties.st_uid &&
        S_ISREG(st->st_mode) && !(st->st_mode & 0222)) st->st_uid = st->st_gid = 0;
}
#endif
/* Translated xattr path. The filter only skips the trap when arg0 is exactly
   this pointer, so the shim's own call cannot re-enter the handler. */
static char shim_xattr_path[PATH_MAX];

static char guest_exe_path[PATH_MAX];
static char guest_cmdline[4096];
static size_t guest_cmdline_len;
struct shim_open_how { uint64_t flags, mode, resolve; };
struct shim_clone_args {
    uint64_t flags, pidfd, child_tid, parent_tid, exit_signal;
    uint64_t stack, stack_size, tls, set_tid, set_tid_size, cgroup;
};

/* Rewrite PATH for the guest so it searches the guest root only (and the
   canonical /bin,/usr/bin which the path layer maps into the guest root).
   Raw-safe: may be called from the SIGSYS handler for execve, so it uses
   static storage and no bionic libc calls. */
static char env_area[16384];
static char *env_out[256];
static int env_append(size_t *off, const char *s, size_t n) {
    if (*off + n + 1 > sizeof(env_area)) return -1;
    sl_memcpy(env_area + *off, s, n);
    env_area[*off + n] = 0;
    *off += n + 1;
    return 0;
}
static char **guest_env_with_path(char **envp) {
    size_t off = 0;
    int j = 0;
    if (envp) {
        for (int i = 0; envp[i]; i++) {
            const char *e = envp[i];
            size_t l = sl_strnlen(e, 4096);
            if (l >= 5 && sl_memcmp(e, "PATH=", 5) == 0) continue;
            if (l >= 3 && sl_memcmp(e, "LD_", 3) == 0) continue;
            if ((l >= 7 && sl_memcmp(e, "TMPDIR=", 7) == 0) ||
                (l >= 4 && sl_memcmp(e, "TMP=", 4) == 0) ||
                (l >= 5 && sl_memcmp(e, "TEMP=", 5) == 0)) continue;
            if (j >= 250 || off + l + 1 > sizeof(env_area)) continue;
            env_out[j++] = env_area + off;
            sl_memcpy(env_area + off, e, l + 1);
            off += l + 1;
        }
    }
    /* Canonical guest PATH: the path layer maps these into the guest root. */
    const char *defpath = "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    size_t dpl = sl_strnlen(defpath, 128);
    if (env_append(&off, defpath, dpl) == 0) env_out[j++] = env_area + off - (dpl + 1);
    if (env_append(&off, "TMPDIR=/tmp", 11) == 0) env_out[j++] = env_area + off - 12;
    if (env_append(&off, "TMP=/tmp", 8) == 0) env_out[j++] = env_area + off - 9;
    if (env_append(&off, "TEMP=/tmp", 9) == 0) env_out[j++] = env_area + off - 10;
    env_out[j] = NULL;
    return env_out;
}
static void set_guest_identity(const char *exe, int argc, char **argv) {
    if (exe) {
        size_t el = sl_strnlen(exe, sizeof(guest_exe_path) - 1);
        sl_memcpy(guest_exe_path, exe, el);
        guest_exe_path[el] = 0;
    }
    size_t off = 0;
    for (int i = 0; i < argc && argv && argv[i]; i++) {
        size_t n = sl_strnlen(argv[i], 4096) + 1;
        if (off + n > sizeof(guest_cmdline)) break;
        sl_memcpy(guest_cmdline + off, argv[i], n);
        off += n;
    }
    guest_cmdline_len = off;
}
static int join_root_rel(char *out, size_t outsz, const char *rel) {
    size_t rl = sl_strnlen(rel, outsz);
    if (root_prefix_len + 1 + rl + 1 > outsz) return -ENAMETOOLONG;
    sl_memcpy(out, root_prefix, root_prefix_len);
    out[root_prefix_len] = '/';
    sl_memcpy(out + root_prefix_len + 1, rel, rl + 1);
    return 0;
}
static int join_slash_rel(char *out, size_t outsz, const char *rel) {
    size_t rl = sl_strnlen(rel, outsz);
    if (1 + rl + 1 > outsz) return -ENAMETOOLONG;
    out[0] = '/';
    sl_memcpy(out + 1, rel, rl + 1);
    return 0;
}
static char guest_linker_buf[PATH_MAX];
static const char *guest_linker = guest_linker_buf;
static size_t guest_linker_len;
static int kernel_exec_control;
static int shim_exec_guest(const char *rel, char *const argv[], char *const envp[]);
/* ---- internal root fd management (S7) ----
 * Keep internal fds well above the guest's low fd range and reopen them
 * lazily if a guest closefrom()/close_range() closed them. */

static int move_fd_high(int fd) {
    if (fd < 0 || fd >= PATH_FD_MIN) return fd;
    long nfd = raw6(SYS_fcntl, fd, F_DUPFD_CLOEXEC, PATH_FD_MIN, 0, 0, 0);
    if (nfd < 0) return fd;
    raw6(SYS_close, fd, 0, 0, 0, 0, 0);
    return (int)nfd;
}

static int reopen_root(int *fdp, const char *root_path) {
    long fd = raw6(SYS_openat, AT_FDCWD, (long)root_path,
                   O_PATH | O_DIRECTORY | O_CLOEXEC, 0, 0, 0);
    if (fd < 0) return -1;
    *fdp = move_fd_high((int)fd);
    return 0;
}

static int ensure_root(int *fdp, const char *root_path) {
    if (*fdp >= 0 && raw6(SYS_fcntl, *fdp, F_GETFD, 0, 0, 0, 0) >= 0)
        return 0;
    *fdp = -1;
    return reopen_root(fdp, root_path);
}

static long path_base(int mode) {
    if (mode == PATH_CWD) return AT_FDCWD;
    if (mode == PATH_ROOT) {
        if (ensure_root(&guest_root_fd, root_prefix) < 0) return -1;
        return guest_root_fd;
    }
    if (ensure_root(&host_root_fd, "/") < 0) return -1;
    return host_root_fd;
}

static int is_host_prefix(const char *p, size_t n) {
#ifdef SHIM_PRIVATE_DEV
    /* The app's service tree has no host device mounts. Retain procfs for
       process state and fd resolution, not the host mount inventory. */
    if ((n == 17 && !sl_memcmp(p, "/proc/filesystems", 17)) ||
        (n == 12 && !sl_memcmp(p, "/proc/mounts", 12)) ||
        (n >= 16 && !sl_memcmp(p, "/proc/self/mount", 16))) return 0;
    /* App-local services own their sockets, properties and device namespace.
       Only exact paths to ordinary character streams use the host. */
    if ((n == 9 && (!sl_memcmp(p, "/dev/null", 9) || !sl_memcmp(p, "/dev/zero", 9))) ||
        (n == 11 && !sl_memcmp(p, "/dev/random", 11)) ||
        (n == 12 && !sl_memcmp(p, "/dev/urandom", 12))) return 1;
#else
    if (n >= 4 && sl_memcmp(p, "/dev", 4) == 0 && (n == 4 || p[4] == '/')) return 1;
    if (n >= 4 && sl_memcmp(p, "/sys", 4) == 0 && (n == 4 || p[4] == '/')) return 1;
#endif
    if (n >= 5 && sl_memcmp(p, "/proc", 5) == 0 && (n == 5 || p[5] == '/')) return 1;
    if (root_prefix_len && n >= root_prefix_len &&
        sl_memcmp(p, root_prefix, root_prefix_len) == 0 &&
        (n == root_prefix_len || p[root_prefix_len] == '/')) return 1;
    return 0;
}

/* Normalize a slash-separated path (after the leading slash was removed):
 * drop "." and empty components, resolve ".." lexically (clamped at root). */
static int normalize_components(const char *p, char *out, size_t outsz) {
    size_t outlen = 0;
    const char *q = p;
    while (*q) {
        while (*q == '/') q++;
        if (!*q) break;
        const char *s = q;
        while (*q && *q != '/') q++;
        size_t len = (size_t)(q - s);
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (outlen > 0) {
                while (outlen > 0 && out[outlen - 1] != '/') outlen--;
                if (outlen > 0) outlen--; /* drop separator */
            }
            continue;
        }
        if (outlen > 0) {
            if (outlen + 1 >= outsz) return -ENAMETOOLONG;
            out[outlen++] = '/';
        }
        if (outlen + len >= outsz) return -ENAMETOOLONG;
        sl_memcpy(out + outlen, s, len);
        outlen += len;
    }
    if (outlen == 0) {
        if (outsz < 2) return -ENAMETOOLONG;
        out[0] = '.'; out[1] = 0;
        return 0;
    }
    out[outlen] = 0;
    return 0;
}

/* Build a host-visible path from a normalized rel path + mode without libc. */
static int build_host_path(char *out, size_t outsz, int mode, const char *rel) {
    size_t rl = sl_strnlen(rel, outsz);
    int isdot = (rl == 1 && rel[0] == '.');
    size_t o = 0;
    if (mode == PATH_ROOT) {
        if (rl == 0 || root_prefix_len + 2 > outsz) return -ENAMETOOLONG;
        sl_memcpy(out, root_prefix, root_prefix_len);
        o = root_prefix_len;
        if (!isdot) {
            if (o + 1 + rl + 1 > outsz) return -ENAMETOOLONG;
            out[o++] = '/';
            sl_memcpy(out + o, rel, rl);
            o += rl;
        }
    } else {
        if (isdot) {
            if (outsz < 2) return -ENAMETOOLONG;
            out[0] = '/'; o = 1;
        } else {
            if (1 + rl + 1 > outsz) return -ENAMETOOLONG;
            out[0] = '/';
            sl_memcpy(out + 1, rel, rl);
            o = 1 + rl;
        }
    }
    out[o] = 0;
    return (int)o;
}

/* The kernel's cwd can move without us seeing it: fchdir() is not trapped and
 * guests routinely open()+fchdir() (busybox mkdir -p, cp -r, tar ...). Refresh
 * guest_cwd from /proc/self/cwd, reached through the host root fd so the
 * filter's AT_FDCWD rule never fires, before resolving a relative path. */
static int refresh_guest_cwd(void) {
    char lnk[PATH_MAX], exp[PATH_MAX];
    long n = raw6(SYS_readlinkat, host_root_fd, (long)"proc/self/cwd",
                  (long)lnk, sizeof(lnk) - 1, 0, 0);
    if (n <= 0) return -1;
    lnk[n] = 0;
    if (build_host_path(exp, sizeof(exp), guest_cwd_mode, guest_cwd) > 0) {
        size_t el = sl_strnlen(exp, sizeof(exp));
        if (el == (size_t)n && sl_memcmp(exp, lnk, el) == 0) return 0;
    }
    if (root_prefix_len && (size_t)n >= root_prefix_len &&
        sl_memcmp(lnk, root_prefix, root_prefix_len) == 0 &&
        ((size_t)n == root_prefix_len || lnk[root_prefix_len] == '/')) {
        const char *q = lnk + root_prefix_len;
        while (*q == '/') q++;
        if (normalize_components(q, guest_cwd, sizeof(guest_cwd)) < 0) return -1;
        guest_cwd_mode = PATH_ROOT;
    } else {
        if (normalize_components(lnk + 1, guest_cwd, sizeof(guest_cwd)) < 0) return -1;
        guest_cwd_mode = PATH_HOST;
    }
    return 0;
}

/* Translate guest path into (base-mode, relative path).
 * Absolute paths: /proc,/dev,/sys and host absolute paths under root_prefix
 * pass through the host root; everything else lands under the guest root.
 * ".." is normalized lexically (S9), clamped at root.
 * Relative paths: leave to the kernel against the real cwd (which the shim
 * keeps inside the guest root via chdir/fchdir). */
static int translate2(const char *path, char *out, size_t outsz, int *mode) {
    if (!path) return -EFAULT;
    size_t n = sl_strnlen(path, PATH_MAX);
    if (n >= PATH_MAX) return -ENAMETOOLONG;
    if (n == 0) return -ENOENT;
    if (path[0] != '/') {
        if (n + 1 > outsz) return -ENAMETOOLONG;
        sl_memcpy(out, path, n + 1);
        *mode = PATH_CWD;
        return 0;
    }
    int host = is_host_prefix(path, n);
    *mode = host ? PATH_HOST : PATH_ROOT;
    return normalize_components(path + 1, out, outsz);
}

/* Resolve any guest path (absolute or cwd-relative) into a path relative to
 * either the guest root or the host root (never PATH_CWD). Relative paths use
 * the shim-tracked guest cwd so internal raw syscalls never need AT_FDCWD
 * (which the seccomp filter traps). */
static int resolve_path(const char *path, char *out, size_t outsz, int *mode) {
    if (!path) return -EFAULT;
    size_t n = sl_strnlen(path, PATH_MAX);
    if (n >= PATH_MAX) return -ENAMETOOLONG;
    if (n == 0) return -ENOENT;
    if (path[0] == '/') return translate2(path, out, outsz, mode);
    char combo[PATH_MAX * 2];
    refresh_guest_cwd();
    const char *base = guest_cwd;
    if (!base[0] || (base[0] == '.' && base[1] == 0)) {
        if (n + 1 > sizeof(combo)) return -ENAMETOOLONG;
        sl_memcpy(combo, path, n + 1);
    } else {
        size_t bl = sl_strnlen(base, PATH_MAX);
        if (bl + 1 + n + 1 > sizeof(combo)) return -ENAMETOOLONG;
        sl_memcpy(combo, base, bl);
        combo[bl] = '/';
        sl_memcpy(combo + bl + 1, path, n + 1);
    }
    int rc = normalize_components(combo, out, outsz);
    if (rc == 0) *mode = guest_cwd_mode;
    return rc;
}

/* Byte-copy fallback for linkat().  Returns 0 or -errno.  The copy keeps the
   source mode but is a separate inode; callers must report the substitution. */
static long link_copy_file(long sbase, const char *srel, long dbase,
                           const char *dpath) {
    static char buf[65536];
    struct stat st;
    long sfd, dfd, n, off;
    /* openat/newfstatat/unlinkat are themselves trapped for AT_FDCWD:
       calling them from here would recurse into the handler. */
    if (sbase == AT_FDCWD || dbase == AT_FDCWD) return -EXDEV;
    if (!srel || !*srel || !dpath || !*dpath) return -EXDEV;
    sfd = raw6(SYS_openat, sbase, (long)srel, O_RDONLY | O_CLOEXEC, 0, 0, 0);
    if (sfd < 0) return sfd;
    if (raw6(SYS_fstat, sfd, (long)&st, 0, 0, 0, 0) < 0) {
        raw6(SYS_close, sfd, 0, 0, 0, 0, 0);
        return -EIO;
    }
    dfd = raw6(SYS_openat, dbase, (long)dpath,
               O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC,
               (long)(st.st_mode & 07777), 0, 0);
    if (dfd < 0) { raw6(SYS_close, sfd, 0, 0, 0, 0, 0); return dfd; }
    for (;;) {
        n = raw6(SYS_read, sfd, (long)buf, (long)sizeof buf, 0, 0, 0);
        if (n < 0) goto fail;
        if (n == 0) break;
        for (off = 0; off < n; ) {
            long w = raw6(SYS_write, dfd, (long)buf + off, n - off, 0, 0, 0);
            if (w < 0) { n = w; goto fail; }
            off += w;
        }
    }
    raw6(SYS_close, sfd, 0, 0, 0, 0, 0);
    if (raw6(SYS_close, dfd, 0, 0, 0, 0, 0) < 0) return -EIO;
    return 0;
fail:
    /* unlinkat() may itself be trapped, so leave no half-written file behind
       by truncating through the fd we already own. */
    raw6(SYS_ftruncate, dfd, 0, 0, 0, 0, 0);
    raw6(SYS_close, sfd, 0, 0, 0, 0, 0);
    raw6(SYS_close, dfd, 0, 0, 0, 0, 0);
    return n;
}

static int debug_stderr = 0;
static void raw_put(const char *s, size_t n) {
    if (report_fd >= 0) raw6(SYS_write, report_fd, (long)s, n, 0, 0, 0);
    if (debug_stderr) raw6(SYS_write, 2, (long)s, n, 0, 0, 0);
}

/* Shim-managed sigset used to replay rt_sigprocmask without the SIGSYS bit. */
static uint64_t cleared_sigset;
/* Sanitized (SIGSYS bit removed from sa_mask) kernel sigaction for replay. */
static unsigned char sanitized_act[64];

__attribute__((naked)) static void sigsys_restorer(void) {
    __asm__ volatile("mov x8, #139\n\tsvc #0");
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

static int is_at_path_arg1(long nr) {
    switch (nr) {
    case SYS_openat: case SYS_newfstatat: case SYS_faccessat:
    case SYS_faccessat2:
    case SYS_readlinkat: case SYS_statx:
    case SYS_mkdirat: case SYS_mknodat: case SYS_unlinkat:
    case SYS_fchmodat: case SYS_fchmodat2: case SYS_fchownat:
    case SYS_utimensat:
        return 1;
    default:
        return 0;
    }
}

/* xattr family: path at arg0, no dirfd. */
static int is_xattr_nr(long nr) {
    switch (nr) {
    case SYS_getxattr: case SYS_lgetxattr: case SYS_setxattr: case SYS_lsetxattr:
    case SYS_listxattr: case SYS_llistxattr: case SYS_removexattr: case SYS_lremovexattr:
        return 1;
    default:
        return 0;
    }
}

static void sigsys_handler(int signo, siginfo_t *info, void *opaque) {
    (void)signo;
    if (report_fd >= 0) raw_put("H", 1);
    if (!info || info->si_code != SYS_SECCOMP) {
        raw6(SYS_exit_group, 128 + SIGSYS, 0, 0, 0, 0, 0);
    }
    ucontext_t *uc = opaque;
    long nr = info->si_syscall;
    /* Never let a restored signal mask keep SIGSYS blocked. */
    *(uint64_t *)&uc->uc_sigmask &= ~(1ULL << 30);
    char rel[PATH_MAX];
    int mode = PATH_ROOT;
    int rc;
    long ret = 0;
    const char *logpath = NULL;
    if (nr == SYS_execve || nr == SYS_statfs || nr == SYS_truncate ||
        nr == SYS_chdir || is_xattr_nr(nr))
        logpath = (const char *)uc->uc_mcontext.regs[0];
    else if (nr == SYS_execveat)
        logpath = (const char *)uc->uc_mcontext.regs[1];
    else if (is_at_path_arg1(nr) || nr == SYS_openat2 || nr == SYS_symlinkat)
        logpath = (const char *)uc->uc_mcontext.regs[nr == SYS_symlinkat ? 2 : 1];
    else if (nr == SYS_linkat)
        logpath = (const char *)uc->uc_mcontext.regs[1];
    if (report_fd >= 0) {
        RAW_PUT_LITERAL("\nTRAP nr=0x");
        raw_hex((unsigned long)nr);
        if (nr == SYS_rt_sigaction) {
            RAW_PUT_LITERAL(" sig=0x");
            raw_hex((unsigned long)uc->uc_mcontext.regs[0]);
        } else if (logpath) {
            RAW_PUT_LITERAL(" path=");
            size_t pl = sl_strnlen(logpath, 96);
            raw_put(logpath, pl);
        } else {
            RAW_PUT_LITERAL(" unknown");
        }
    }

    if (nr == SYS_execve || nr == SYS_execveat) {
        /* execveat: dirfd at arg0, path at arg1. Only AT_FDCWD reaches the
           handler; fd-relative/AT_EMPTY_PATH calls go to the kernel because
           that fd already refers to the translated host file. */
        long ao = (nr == SYS_execveat) ? 1 : 0;
        const char *path = (const char *)uc->uc_mcontext.regs[ao];
        char *const *argv = (char *const *)uc->uc_mcontext.regs[ao + 1];
        char *const *envp = (char *const *)uc->uc_mcontext.regs[ao + 2];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) {
            ret = rc;
        } else if (mode == PATH_HOST) {
            ret = -EACCES;
        } else if (kernel_exec_control) {
            long fd = raw6(SYS_openat, path_base(mode), (long)rel,
                           O_RDONLY | O_CLOEXEC, 0, 0, 0);
            ret = fd;
            if (fd >= 0) {
                RAW_PUT_LITERAL("\nEXEC_KERNEL_CONTROL\n");
                ret = raw6(SYS_execveat, fd, (long)"", (long)argv,
                           (long)envp, AT_EMPTY_PATH, 0);
                raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            }
        } else {
            /* Support "#!" scripts (npm/git helpers etc.): load the ELF
               interpreter with kernel-style argv [interp, optional-arg,
               script, original argv[1..]]. */
            static char sb_interp[PATH_MAX];
            static char sb_arg[PATH_MAX];
            static char sb_script[PATH_MAX];
            static char *sb_argv[512];
            char hdr[257];
            long sfd = raw6(SYS_openat, path_base(mode), (long)rel,
                            O_RDONLY | O_CLOEXEC, 0, 0, 0);
            long hn = sfd >= 0 ? raw6(SYS_read, sfd, (long)hdr,
                                      sizeof(hdr) - 1, 0, 0, 0) : -1;
            if (sfd >= 0) raw6(SYS_close, sfd, 0, 0, 0, 0, 0);
            int has_sb = 0;
            if (hn > 2 && hdr[0] == '#' && hdr[1] == '!') {
                hdr[hn] = 0;
                int i = 2;
                while (hdr[i] == ' ' || hdr[i] == '\t') i++;
                int a = i;
                while (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r' &&
                       hdr[i] != ' ' && hdr[i] != '\t') i++;
                int b = i;
                if (b > a && (size_t)(b - a) < sizeof(sb_interp)) {
                    sl_memcpy(sb_interp, hdr + a, (size_t)(b - a));
                    sb_interp[b - a] = 0;
                    while (hdr[i] == ' ' || hdr[i] == '\t') i++;
                    int argp = 0;
                    if (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r') {
                        int c = i;
                        while (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r') i++;
                        while (i > c && (hdr[i - 1] == ' ' || hdr[i - 1] == '\t')) i--;
                        if (i > c && (size_t)(i - c) < sizeof(sb_arg)) {
                            sl_memcpy(sb_arg, hdr + c, (size_t)(i - c));
                            sb_arg[i - c] = 0;
                            argp = 1;
                        }
                    }
                    size_t sp_len = sl_strnlen(path, sizeof(sb_script) - 1);
                    sl_memcpy(sb_script, path, sp_len);
                    sb_script[sp_len] = 0;
                    int k = 0;
                    sb_argv[k++] = sb_interp;
                    if (argp) sb_argv[k++] = sb_arg;
                    sb_argv[k++] = sb_script;
                    if (argv) {
                        for (int j = 1; argv[j] && k < 510; j++)
                            sb_argv[k++] = argv[j];
                    }
                    sb_argv[k] = NULL;
                    has_sb = 1;
                }
            }
            if (has_sb) {
                int imode = PATH_ROOT;
                rc = resolve_path(sb_interp, rel, sizeof(rel), &imode);
                if (rc < 0) ret = rc;
                else if (imode == PATH_HOST) ret = -EACCES;
                else {
                    RAW_PUT_LITERAL("\nEXEC_SHEBANG interp=");
                    raw_put(sb_interp, sl_strnlen(sb_interp, 96));
                    RAW_PUT_LITERAL("\n");
                    ret = shim_exec_guest(rel, sb_argv, envp);
                }
            } else {
                RAW_PUT_LITERAL("\nEXEC_GUEST_BEGIN\n");
                ret = shim_exec_guest(rel, argv, envp);
            }
        }
    } else if (nr == SYS_openat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int flags = (int)uc->uc_mcontext.regs[2];
        mode_t mb = (mode_t)uc->uc_mcontext.regs[3];
        if (path && sl_strnlen(path, 64) == 18 &&
            sl_memcmp(path, "/proc/self/cmdline", 18) == 0) {
            long fd = raw6(SYS_memfd_create, (long)"cmdline", 1, 0, 0, 0, 0);
            if (fd >= 0 && guest_cmdline_len > 0) {
                raw6(SYS_write, fd, (long)guest_cmdline, (long)guest_cmdline_len, 0, 0, 0);
                raw6(SYS_lseek, fd, 0, 0, 0, 0, 0);
            }
            ret = fd;
        } else {
            rc = resolve_path(path, rel, sizeof(rel), &mode);
            if (rc < 0) ret = rc;
            else ret = raw6(SYS_openat, path_base(mode), (long)rel, flags, mb, 0, 0);
        }
#ifdef SHIM_PRIVATE_DEV
    } else if (nr == SYS_fstat) {
        int fd = (int)uc->uc_mcontext.regs[0];
        struct stat *st = (struct stat *)uc->uc_mcontext.regs[1];
        ret = fd < 0 ? -EBADF : raw6(SYS_newfstatat, fd, (long)"", (long)st, AT_EMPTY_PATH, 0, 0);
        if (!ret) property_metadata(st);
#endif
    } else if (nr == SYS_newfstatat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        void *st = (void *)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_newfstatat, path_base(mode), (long)rel, (long)st, flags, 0, 0);
#ifdef SHIM_PRIVATE_DEV
        if (!ret) property_metadata(st);
#endif
    } else if (nr == SYS_faccessat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int fmode = (int)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_faccessat, path_base(mode), (long)rel, fmode, flags, 0, 0);
    } else if (nr == SYS_faccessat2) {
        /* The app seccomp policy traps 439 itself (whitelist + RET_TRAP), so
           replaying 439 here re-enters this handler forever. flags==0 is the
           common case and is exactly faccessat(48); anything else stays
           ENOSYS rather than being silently mis-answered. */
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int fmode = (int)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else if (flags == 0)
            ret = raw6(SYS_faccessat, path_base(mode), (long)rel, fmode, 0, 0, 0);
        else
            ret = -ENOSYS;
    } else if (nr == SYS_statx) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        int flags = (int)uc->uc_mcontext.regs[2];
        unsigned int mask = (unsigned int)uc->uc_mcontext.regs[3];
        void *stx = (void *)uc->uc_mcontext.regs[4];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_statx, path_base(mode), (long)rel, flags, (long)mask, (long)stx, 0);
    } else if (nr == SYS_openat2) {
        int dirfd = (int)uc->uc_mcontext.regs[0];
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        const struct shim_open_how *how = (const struct shim_open_how *)uc->uc_mcontext.regs[2];
        size_t hsize = (size_t)uc->uc_mcontext.regs[3];
        if (!how || hsize < sizeof(*how)) {
            ret = -EINVAL;
        } else {
            uint64_t fl = how->flags, md = how->mode, rv = how->resolve;
            if (rv != 0) {
                ret = -EINVAL;
            } else {
                int oflags = (int)(uint32_t)fl;
                if (dirfd == AT_FDCWD) {
                    rc = resolve_path(path, rel, sizeof(rel), &mode);
                    if (rc < 0) ret = rc;
                    else ret = raw6(SYS_openat, path_base(mode), (long)rel,
                                    oflags, (long)md, 0, 0);
                } else {
                    ret = raw6(SYS_openat, dirfd, (long)path, oflags, (long)md, 0, 0);
                }
            }
        }
    } else if (nr == SYS_clone3) {
        const struct shim_clone_args *ca = (const struct shim_clone_args *)uc->uc_mcontext.regs[0];
        size_t csize = (size_t)uc->uc_mcontext.regs[1];
        if (!ca || csize < 64) {
            ret = -EINVAL;
        } else {
            struct shim_clone_args c;
            sl_memset(&c, 0, sizeof(c));
            sl_memcpy(&c, ca, csize < sizeof(c) ? csize : sizeof(c));
            if (c.pidfd || c.set_tid || c.set_tid_size || c.cgroup) {
                ret = -ENOSYS;
            } else {
                unsigned long fl = (unsigned long)c.flags;
                if ((fl & CLONE_VM) && !(fl & CLONE_THREAD))
                    fl &= ~(unsigned long)(CLONE_VM | CLONE_VFORK);
                fl |= (c.exit_signal & 0xffUL);
                unsigned long stk = c.stack ? (c.stack + c.stack_size) : 0;
                uc->uc_mcontext.regs[8] = SYS_clone;
                uc->uc_mcontext.regs[0] = fl;
                uc->uc_mcontext.regs[1] = stk;
                uc->uc_mcontext.regs[2] = (uint64_t)c.parent_tid;
                uc->uc_mcontext.regs[3] = (uint64_t)c.child_tid;
                uc->uc_mcontext.regs[4] = (uint64_t)c.tls;
                uc->uc_mcontext.pc -= 4;
                return;
            }
        }
    } else if (nr == SYS_clone) {
        unsigned long flags = uc->uc_mcontext.regs[0];
        /* vfork/posix_spawn used CLONE_VM without CLONE_THREAD: sharing the
         * address space with the shim's in-process ELF loader corrupts the
         * parent. Degrade to fork-like clone. */
        if ((flags & CLONE_VM) && !(flags & CLONE_THREAD)) {
            flags &= ~(unsigned long)(CLONE_VM | CLONE_VFORK);
            uc->uc_mcontext.regs[0] = flags;
            uc->uc_mcontext.pc -= 4;
            return;
        }
        ret = -ENOSYS;
    } else if (nr == SYS_readlinkat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        char *buf = (char *)uc->uc_mcontext.regs[2];
        size_t sz = (size_t)uc->uc_mcontext.regs[3];
        if (path && sl_strnlen(path, PATH_MAX) == 14 &&
            sl_memcmp(path, "/proc/self/exe", 14) == 0) {
#ifdef SHIM_PRIVATE_DEV
            /* Bionic selects the vendor or system namespace from this path. */
            const char *fake = guest_exe_path;
#else
            int bionic = guest_linker && guest_linker_len > 12 &&
                         sl_memcmp(guest_linker, "/system/bin/", 12) == 0;
            const char *fake = bionic ? guest_linker : guest_exe_path;
#endif
            size_t flen = sl_strnlen(fake, sizeof(guest_exe_path));
            if (sz > flen) {
                sl_memcpy(buf, fake, flen);
                ret = (long)flen;
            } else {
                ret = -ERANGE;
            }
        } else if (sz == 0) {
            ret = -EINVAL;
        } else {
            rc = resolve_path(path, rel, sizeof(rel), &mode);
            if (rc < 0) ret = rc;
            else {
                char tmp[PATH_MAX];
                long rr = raw6(SYS_readlinkat, path_base(mode), (long)rel,
                               (long)tmp, sizeof(tmp) - 1, 0, 0);
                if (rr < 0) ret = rr;
                else {
                    size_t olen = (size_t)rr;
                    if (root_prefix_len && olen == root_prefix_len &&
                        sl_memcmp(tmp, root_prefix, root_prefix_len) == 0) {
                        tmp[0] = '/'; olen = 1;
                    } else if (root_prefix_len && olen > root_prefix_len &&
                               sl_memcmp(tmp, root_prefix, root_prefix_len) == 0 &&
                               tmp[root_prefix_len] == '/') {
                        sl_memcpy(tmp, tmp + root_prefix_len, olen - root_prefix_len);
                        olen -= root_prefix_len;
                    }
                    if (olen > sz) olen = sz;
                    sl_memcpy(buf, tmp, olen);
                    ret = (long)olen;
                }
            }
        }
    } else if (nr == SYS_rt_sigprocmask) {
        unsigned long setp = (unsigned long)uc->uc_mcontext.regs[1];
        if (setp) {
            uint64_t v = *(volatile uint64_t *)setp;
            uint64_t nv = v & ~(1ULL << 30);
            cleared_sigset = nv;
            uc->uc_mcontext.regs[1] = (unsigned long)&cleared_sigset;
            if (report_fd >= 0) {
                RAW_PUT_LITERAL(" how=");
                raw_hex((unsigned long)uc->uc_mcontext.regs[0]);
                RAW_PUT_LITERAL(" p=");
                raw_hex((unsigned long)setp);
                RAW_PUT_LITERAL(" old=");
                raw_hex((unsigned long)uc->uc_mcontext.regs[2]);
                RAW_PUT_LITERAL(" sigmask=");
                raw_hex((unsigned long)v);
                RAW_PUT_LITERAL("->");
                raw_hex((unsigned long)nv);
                RAW_PUT_LITERAL(" pc=0x");
                raw_hex((unsigned long)uc->uc_mcontext.pc);
                RAW_PUT_LITERAL(" marked");
            }
            uc->uc_mcontext.pc -= 4;
            return;
        }
        ret = -EINVAL;
    } else if (nr == SYS_rt_sigaction) {
        int sig = (int)uc->uc_mcontext.regs[0];
        unsigned long actp = (unsigned long)uc->uc_mcontext.regs[1];
        unsigned long oldp = (unsigned long)uc->uc_mcontext.regs[2];
        if (sig == SIGSYS) {
            if (oldp) {
                struct ka {
                    void (*handler)(int);
                    unsigned long flags;
                    void (*restorer)(void);
                    uint64_t mask;
                } old = { (void (*)(int))sigsys_handler,
                          0x04000000UL | 0x00000004UL | 0x40000000UL,
                          sigsys_restorer, 0 };
                *(volatile struct ka *)oldp = old;
            }
            ret = 0;
        } else {
            struct ka {
                void (*handler)(int);
                unsigned long flags;
                void (*restorer)(void);
                uint64_t mask;
            } ka;
            sl_memcpy(&ka, (const void *)actp, sizeof ka);
            ka.mask &= ~(1ULL << 30);
            *(struct ka *)sanitized_act = ka;
            uc->uc_mcontext.regs[1] = (unsigned long)sanitized_act;
            uc->uc_mcontext.pc -= 4;
            return;
        }
    } else if (nr == SYS_mkdirat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_mkdirat, path_base(mode), (long)rel,
                        (long)uc->uc_mcontext.regs[2], 0, 0, 0);
    } else if (nr == SYS_mknodat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_mknodat, path_base(mode), (long)rel,
                        (long)uc->uc_mcontext.regs[2],
                        (long)uc->uc_mcontext.regs[3], 0, 0);
    } else if (nr == SYS_unlinkat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_unlinkat, path_base(mode), (long)rel,
                        (long)uc->uc_mcontext.regs[2], 0, 0, 0);
    } else if (nr == SYS_symlinkat) {
        const char *target = (const char *)uc->uc_mcontext.regs[0];
        const char *newpath = (const char *)uc->uc_mcontext.regs[2];
        char tgt[PATH_MAX];
        int terr = 0;
        if (!target) {
            terr = -EFAULT;
        } else {
            size_t tn = sl_strnlen(target, PATH_MAX);
            if (tn >= PATH_MAX) {
                terr = -ENAMETOOLONG;
            } else if (target[0] == '/' && !is_host_prefix(target, tn)) {
                char trel[PATH_MAX];
                int tmode = PATH_ROOT;
                rc = resolve_path(target, trel, sizeof(trel), &tmode);
                if (rc < 0) terr = rc;
                else if (build_host_path(tgt, sizeof(tgt), PATH_ROOT, trel) < 0)
                    terr = -ENAMETOOLONG;
            } else {
                if (tn + 1 > sizeof(tgt)) terr = -ENAMETOOLONG;
                else sl_memcpy(tgt, target, tn + 1);
            }
        }
        if (terr < 0) ret = terr;
        else {
            rc = resolve_path(newpath, rel, sizeof(rel), &mode);
            if (rc < 0) ret = rc;
            else ret = raw6(SYS_symlinkat, (long)tgt, path_base(mode),
                            (long)rel, 0, 0, 0);
        }
    } else if (nr == SYS_linkat) {
        /* Hard links are refused by SELinux on app_data_file, and linkat()
           is trapped unconditionally (F_ANY) so dirfd-relative calls are seen
           too -- which means the handler must never replay it, or the replay
           would trap itself and recurse.  Either copy the bytes (explicit
           opt-in, reported as "linkat->copy") or fail honestly. */
        const char *oldpath = (const char *)uc->uc_mcontext.regs[1];
        int newdirfd = (int)uc->uc_mcontext.regs[2];
        const char *newpath = (const char *)uc->uc_mcontext.regs[3];
        char rel2[PATH_MAX];
        int mode2 = PATH_ROOT;
        long cbase;
        const char *cpath;
        rc = resolve_path(oldpath, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else {
            cbase = newdirfd;
            cpath = newpath;
            if (newdirfd == AT_FDCWD) {
                rc = resolve_path(newpath, rel2, sizeof(rel2), &mode2);
                if (rc < 0) ret = rc;
                else { cbase = path_base(mode2); cpath = rel2; }
            }
            if (rc >= 0) {
                if (link_copy_enabled) {
                    long lr = link_copy_file(path_base(mode), rel, cbase,
                                             cpath);
                    if (lr == 0) {
                        ret = 0;
                        if (report_fd >= 0)
                            raw6(SYS_write, report_fd,
                                 (long)"linkat->copy\n", 13, 0, 0, 0);
                    } else {
                        ret = lr;
                    }
                } else {
                    ret = -EACCES;
                }
            }
        }
    } else if (nr == SYS_renameat || nr == SYS_renameat2) {
        const char *oldpath = (const char *)uc->uc_mcontext.regs[1];
        int newdirfd = (int)uc->uc_mcontext.regs[2];
        const char *newpath = (const char *)uc->uc_mcontext.regs[3];
        long flags = nr == SYS_renameat2 ? (long)uc->uc_mcontext.regs[4] : 0;
        char rel2[PATH_MAX];
        int mode2 = PATH_ROOT;
        int base2;
        long base1;
        rc = resolve_path(oldpath, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else if (newdirfd == AT_FDCWD) {
            rc = resolve_path(newpath, rel2, sizeof(rel2), &mode2);
            if (rc < 0) ret = rc;
            else {
                base1 = path_base(mode);
                base2 = (int)path_base(mode2);
                ret = raw6(nr, base1, (long)rel, base2, (long)rel2, flags, 0);
            }
        } else {
            base1 = path_base(mode);
            ret = raw6(nr, base1, (long)rel, newdirfd, (long)newpath, flags, 0);
        }
    } else if (nr == SYS_fchmodat || nr == SYS_fchmodat2) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(nr, path_base(mode), (long)rel,
                        (long)uc->uc_mcontext.regs[2],
                        nr == SYS_fchmodat2 ? (long)uc->uc_mcontext.regs[3] : 0,
                        0, 0);
    } else if (nr == SYS_fchownat) {
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else ret = raw6(SYS_fchownat, path_base(mode), (long)rel,
                        (long)uc->uc_mcontext.regs[2],
                        (long)uc->uc_mcontext.regs[3],
                        (long)uc->uc_mcontext.regs[4], 0);
    } else if (nr == SYS_utimensat) {
        int dirfd = (int)uc->uc_mcontext.regs[0];
        const char *path = (const char *)uc->uc_mcontext.regs[1];
        long times = (long)uc->uc_mcontext.regs[2];
        int flags = (int)uc->uc_mcontext.regs[3];
        if (!path) {
            ret = raw6(SYS_utimensat, dirfd, 0, times, flags, 0, 0);
        } else {
            rc = resolve_path(path, rel, sizeof(rel), &mode);
            if (rc < 0) ret = rc;
            else ret = raw6(SYS_utimensat, path_base(mode), (long)rel,
                            times, flags, 0, 0);
        }
    } else if (nr == SYS_statfs) {
        const char *path = (const char *)uc->uc_mcontext.regs[0];
        void *buf = (void *)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else {
            int pn = build_host_path(shim_statfs_path, sizeof(shim_statfs_path), mode, rel);
            if (pn < 0) ret = pn;
            else ret = raw6(SYS_statfs, (long)shim_statfs_path, (long)buf, 0, 0, 0, 0);
        }
    } else if (nr == SYS_truncate) {
        const char *path = (const char *)uc->uc_mcontext.regs[0];
        long len = (long)uc->uc_mcontext.regs[1];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else {
            long fd = raw6(SYS_openat, path_base(mode), (long)rel,
                           O_WRONLY | O_CLOEXEC, 0, 0, 0);
            if (fd < 0) ret = fd;
            else {
                ret = raw6(SYS_ftruncate, fd, len, 0, 0, 0, 0);
                raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            }
        }
    } else if (is_xattr_nr(nr)) {
        /* Before this, getxattr(&co) ran on the host path: ENOENT for any
           guest-only file (coreutils ls printed a bogus "No such file" and
           libacl/libattr users mis-detected ACLs), and for guest paths that
           also exist on the host it leaked the host's SELinux xattr. */
        const char *path = (const char *)uc->uc_mcontext.regs[0];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else {
            int pn = build_host_path(shim_xattr_path, sizeof(shim_xattr_path), mode, rel);
            if (pn < 0) ret = pn;
            else ret = raw6(nr, (long)shim_xattr_path,
                            (long)uc->uc_mcontext.regs[1],
                            (long)uc->uc_mcontext.regs[2],
                            (long)uc->uc_mcontext.regs[3], 0, 0);
        }
    } else if (nr == SYS_chdir) {
        const char *path = (const char *)uc->uc_mcontext.regs[0];
        rc = resolve_path(path, rel, sizeof(rel), &mode);
        if (rc < 0) ret = rc;
        else {
            long fd = raw6(SYS_openat, path_base(mode), (long)rel,
                           O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0, 0, 0);
            if (fd < 0) ret = fd;
            else {
                ret = raw6(SYS_fchdir, fd, 0, 0, 0, 0, 0);
                raw6(SYS_close, fd, 0, 0, 0, 0, 0);
                if (ret == 0) {
                    guest_cwd_mode = mode;
                    size_t rl = sl_strnlen(rel, sizeof(rel));
                    sl_memcpy(guest_cwd, rel, rl + 1);
                }
            }
        }
    } else if (nr == SYS_getcwd) {
        char *buf = (char *)uc->uc_mcontext.regs[0];
        size_t size = (size_t)uc->uc_mcontext.regs[1];
        char tmp[PATH_MAX];
        size_t gl = 0;
        if (guest_cwd[0] == '.' && guest_cwd[1] == 0) {
            tmp[0] = '/'; tmp[1] = 0; gl = 1;
        } else {
            size_t cl = sl_strnlen(guest_cwd, sizeof(guest_cwd));
            if (cl + 2 > sizeof(tmp)) {
                ret = -ERANGE;
                goto getcwd_done;
            }
            tmp[0] = '/';
            sl_memcpy(tmp + 1, guest_cwd, cl);
            tmp[cl + 1] = 0;
            gl = cl + 1;
        }
        if (gl + 1 > size) ret = -ERANGE;
        else {
            sl_memcpy(buf, tmp, gl + 1);
            ret = (long)gl;
        }
getcwd_done:
        ;
    } else if (nr == SYS_accept) {
        ret = raw6(SYS_accept4, (long)uc->uc_mcontext.regs[0],
                   (long)uc->uc_mcontext.regs[1],
                   (long)uc->uc_mcontext.regs[2], 0, 0, 0);
    } else if (nr == SYS_bind || nr == SYS_connect) {
        unsigned char address[4097] __attribute__((aligned(8)));
        int fd = (int)uc->uc_mcontext.regs[0];
        const unsigned char *addr = (const unsigned char *)uc->uc_mcontext.regs[1];
        size_t alen = (size_t)uc->uc_mcontext.regs[2];
        if (!addr || alen < 2 || alen >= sizeof(address)) {
            ret = -EINVAL;
        } else {
            sl_memcpy(address, addr, alen);
            address[alen] = 0;
            struct sockaddr_un *su = (struct sockaddr_un *)address;
            size_t send_len = alen;
            if (su->sun_family == AF_UNIX && su->sun_path[0] != 0) {
                rc = resolve_path(su->sun_path, rel, sizeof(rel), &mode);
                if (rc < 0) ret = rc;
                else {
                    char full[PATH_MAX];
                    int pn = build_host_path(full, sizeof(full), mode, rel);
                    if (pn < 0 || pn >= (int)sizeof(su->sun_path)) ret = -ENAMETOOLONG;
                    else {
                        sl_memcpy(su->sun_path, full, (size_t)pn + 1);
                        send_len = offsetof(struct sockaddr_un, sun_path) + (size_t)pn + 1;
                        ret = raw_socket(nr, fd, address, (long)send_len);
                    }
                }
            } else {
                ret = raw_socket(nr, fd, address, (long)send_len);
            }
        }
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

#define F_LD_NR BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr))
#define F_LD_ARG0 BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]))
#define F_RET_TRAP BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP)
#define F_RET_ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define F_AT(nr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 3), \
    F_LD_ARG0, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1), \
    F_RET_TRAP
#define F_ANY(nr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), \
    F_RET_TRAP
/* dirfd in args[1] (symlinkat) */
#define F_AT1(nr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 3), \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1), \
    F_RET_TRAP
/* dirfds in args[0] and args[2] (linkat/renameat/renameat2) */
#define F_AT02(nr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 5), \
    F_LD_ARG0, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 2, 0), \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2])), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)AT_FDCWD, 0, 1), \
    F_RET_TRAP
#define F_SENTINEL(nr, argidx, addr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 4), \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[argidx])), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(uintptr_t)(addr), 0, 1), \
    F_RET_ALLOW, \
    F_RET_TRAP
/* AArch64 seccomp observes the instruction after svc. Match the complete
 * 64-bit address and only these two syscall numbers; all guest sites trap. */
#define F_SOCKET(nr) \
    F_LD_NR, \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 6), \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, instruction_pointer) + 4), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)((uintptr_t)shim_socket_resume >> 32), 0, 3), \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, instruction_pointer)), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(uintptr_t)shim_socket_resume, 0, 1), \
    F_RET_ALLOW, \
    F_RET_TRAP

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
        F_AT(SYS_openat),
#ifdef SHIM_PRIVATE_DEV
        F_ANY(SYS_fstat),
#endif
        F_AT(SYS_newfstatat),
        F_AT(SYS_faccessat),
        F_AT(SYS_faccessat2),
        F_AT(SYS_readlinkat),
        F_AT(SYS_statx),
        F_AT(SYS_mkdirat),
        F_AT(SYS_mknodat),
        F_AT(SYS_unlinkat),
        F_AT1(SYS_symlinkat),
        /* linkat() must be trapped even for dirfd-relative calls: SELinux
           refuses hard links on app_data_file and apk/npm use
           linkat(dirfd, tmp, dirfd, name) inside the target directory. */
        F_ANY(SYS_linkat),
        F_AT02(SYS_renameat),
        F_AT02(SYS_renameat2),
        F_AT(SYS_fchmodat),
        F_AT(SYS_fchmodat2),
        F_AT(SYS_fchownat),
        F_AT(SYS_utimensat),
        F_ANY(SYS_execve),
        F_AT(SYS_execveat),
        F_ANY(SYS_openat2),
        F_ANY(SYS_clone3),
        F_SENTINEL(SYS_statfs, 0, shim_statfs_path),
        F_ANY(SYS_truncate),
        F_SENTINEL(SYS_getxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_lgetxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_setxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_lsetxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_listxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_llistxattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_removexattr, 0, shim_xattr_path),
        F_SENTINEL(SYS_lremovexattr, 0, shim_xattr_path),
        F_ANY(SYS_chdir),
        F_ANY(SYS_getcwd),
        F_ANY(SYS_accept),
        F_SOCKET(SYS_bind),
        F_SOCKET(SYS_connect),
        /* clone: trap only CLONE_VM without CLONE_THREAD (vfork/posix_spawn) */
        F_LD_NR,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_clone, 0, 4),
        F_LD_ARG0,
        BPF_STMT(BPF_ALU | BPF_AND | BPF_K, CLONE_VM | CLONE_THREAD),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, CLONE_VM, 0, 1),
        F_RET_TRAP,
        /* rt_sigaction: trap when act!=NULL unless already sanitized */
        F_LD_NR,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_rt_sigaction, 0, 5),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(uintptr_t)&sanitized_act, 1, 0),
        F_RET_TRAP,
        F_RET_ALLOW,
        /* rt_sigprocmask: trap unless set==NULL or set==&cleared_sigset (replay) */
        F_LD_NR,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_rt_sigprocmask, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(uintptr_t)&cleared_sigset, 1, 0),
        F_RET_TRAP,
        F_RET_ALLOW,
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
    size_t il = sl_strnlen(main_img->interp, PATH_MAX);
    if (root_prefix_len + il + 1 > sizeof(path)) return -ENAMETOOLONG;
    sl_memcpy(path, root_prefix, root_prefix_len);
    sl_memcpy(path + root_prefix_len, main_img->interp, il + 1);
    int rc = elf_load(path, linker_img);
    if (rc < 0) return rc;
    return 0;
}

static void select_interpreter(const struct image *main_img) {
    size_t n = sl_strnlen(main_img->interp, sizeof(guest_linker_buf) - 1);
    sl_memcpy(guest_linker_buf, main_img->interp, n);
    guest_linker_buf[n] = 0;
    guest_linker = guest_linker_buf;
    guest_linker_len = n;
}

/* Build guest argv/stack and jump into the linker. Never returns on success.
 * Exported for the Android JNI probe: the fork child calls it directly, so no
 * execve(2) of an app-data ELF is needed (Android blocks that on Enforcing). */
int shim_run_root_on_stack(const char *root, const char *exe_rel_in,
                           int nargs, char **nargv, char **envp, void *stack_top, size_t available) {
    if (stack_top && available < STACK_SIZE) return -1;
    const char *rp = getenv("SHIM_REPORT");
    link_copy_enabled = getenv("SHIM_LINK_COPY") != NULL;
    if (rp && report_fd < 0) {
        report_fd = !strcmp(rp, "/dev/stderr") ? fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3)
            : open(rp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (report_fd >= 0) report_fd = move_fd_high(report_fd);
    }
    kernel_exec_control = getenv("SHIM_KERNEL_EXEC_CONTROL") != NULL;
    if (kernel_exec_control && report_fd >= 0 && dup2(report_fd, STDOUT_FILENO) < 0)
        return -1;
    capture_aux();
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
#ifdef SHIM_PRIVATE_DEV
    if (fstatat(guest_root_fd, "dev/__properties__", &guest_properties, AT_SYMLINK_NOFOLLOW) ||
        guest_properties.st_uid != getuid() || !S_ISREG(guest_properties.st_mode) ||
        (guest_properties.st_mode & 0222)) return -1;
#endif
    guest_root_fd = move_fd_high(guest_root_fd);
    host_root_fd = move_fd_high(host_root_fd);
    /* Start the guest at its own "/" so relative paths and getcwd() agree. */
    guest_cwd[0] = '.'; guest_cwd[1] = 0;
    guest_cwd_mode = PATH_ROOT;
    if (raw6(SYS_fchdir, guest_root_fd, 0, 0, 0, 0, 0) < 0) {
        fprintf(stderr, "fchdir guest root: %s\n", strerror(errno));
        return -1;
    }

    char main_path[PATH_MAX], exe_guest[PATH_MAX];
    snprintf(main_path, sizeof(main_path), "%s/%s", root_abs, exe_rel);
    snprintf(exe_guest, sizeof(exe_guest), "/%s", exe_rel);

    /* Kernel-equivalent "#!" handling for the CLI entry point. The execve
       handler already does this inside the guest; a direct ./shim invocation
       never reaches execve, so a script was handed to elf_load() and rejected
       with a silent rc=2. Rewrite to the interpreter with kernel argv. */
    {
        static char sb_interp[PATH_MAX], sb_arg[PATH_MAX], sb_script[PATH_MAX];
        static char *sb_argv[512];
        static char sb_exe_rel[PATH_MAX];
        char hdr[257];
        long fd = raw6(SYS_openat, AT_FDCWD, (long)main_path,
                       O_RDONLY | O_CLOEXEC, 0, 0, 0);
        long hn = fd >= 0 ? raw6(SYS_read, fd, (long)hdr, sizeof(hdr) - 1, 0, 0, 0) : -1;
        if (fd >= 0) raw6(SYS_close, fd, 0, 0, 0, 0, 0);
        if (hn > 2 && hdr[0] == '#' && hdr[1] == '!') {
            hdr[hn] = 0;
            int i = 2, argp = 0, ok = 0;
            while (hdr[i] == ' ' || hdr[i] == '\t') i++;
            int a = i;
            while (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r' &&
                   hdr[i] != ' ' && hdr[i] != '\t') i++;
            int b = i;
            if (b > a && (size_t)(b - a) < sizeof(sb_interp)) {
                sl_memcpy(sb_interp, hdr + a, (size_t)(b - a));
                sb_interp[b - a] = 0;
                while (hdr[i] == ' ' || hdr[i] == '\t') i++;
                if (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r') {
                    int c = i;
                    while (hdr[i] && hdr[i] != '\n' && hdr[i] != '\r') i++;
                    while (i > c && (hdr[i - 1] == ' ' || hdr[i - 1] == '\t')) i--;
                    if (i > c && (size_t)(i - c) < sizeof(sb_arg)) {
                        sl_memcpy(sb_arg, hdr + c, (size_t)(i - c));
                        sb_arg[i - c] = 0;
                        argp = 1;
                    }
                }
                ok = 1;
            }
            if (ok) {
                const char *ip = sb_interp;
                while (*ip == '/') ip++;
                if (*ip) {
                    size_t il = sl_strnlen(ip, sizeof(sb_exe_rel) - 1);
                    sl_memcpy(sb_exe_rel, ip, il + 1);
                    size_t cl = sl_strnlen(exe_guest, sizeof(sb_script) - 1);
                    sl_memcpy(sb_script, exe_guest, cl + 1);
                    int k = 0;
                    sb_argv[k++] = sb_interp;
                    if (argp) sb_argv[k++] = sb_arg;
                    sb_argv[k++] = sb_script;
                    for (int j = 0; j < nargs && k < 510; j++)
                        sb_argv[k++] = nargv[j];
                    sb_argv[k] = NULL;
                    exe_rel = sb_exe_rel;
                    nargs = k - 1;
                    nargv = sb_argv + 1;
                    snprintf(main_path, sizeof(main_path), "%s/%s", root_abs, exe_rel);
                    snprintf(exe_guest, sizeof(exe_guest), "/%s", exe_rel);
                }
            }
        }
    }

    debug_stderr = getenv("SHIM_DEBUG") != NULL;
    struct image main_img, linker_img;
    memset(&linker_img, 0, sizeof(linker_img));
    if (elf_load(main_path, &main_img) < 0) return -1;
    uintptr_t jump_entry;
    if (main_img.interp) {
        int rc = load_interpreter(&main_img, &linker_img);
        if (rc < 0) return rc;
        select_interpreter(&main_img);
        jump_entry = linker_img.entry;
    } else {
        /* Static guest (no PT_INTERP): jump straight to its e_entry. */
        size_t eg = sl_strnlen(exe_guest, sizeof(guest_linker_buf) - 1);
        sl_memcpy(guest_linker_buf, exe_guest, eg + 1);
        guest_linker = guest_linker_buf;
        guest_linker_len = eg;
        jump_entry = main_img.entry;
    }

    int gac = 1 + nargs;
    char **gav = calloc((size_t)gac + 1, sizeof(char *));
    if (!gav) return -1;
    gav[0] = exe_guest;
    for (int i = 0; i < nargs; i++) gav[i + 1] = nargv[i];

    uintptr_t sp;
    /* ART derives the main thread bounds from /proc/self/stat. Keep the
       standalone handoff on that thread's real stack. A forked JNI worker
       can supply the now-unused child copy of the original main stack. */
    void *initial = stack_top ? (char *)stack_top - STACK_SIZE : NULL;
#ifndef SHIM_LIB
    if (getenv("SHIM_MAIN_STACK")) initial = __builtin_alloca(STACK_SIZE);
#endif
    set_guest_identity(exe_guest, gac, gav);
    char **genv = guest_env_with_path(envp);
    if (build_stack(gac, gav, genv, &main_img, linker_img.bias, &sp, initial) < 0) return -1;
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
        raw_hex((unsigned long)jump_entry);
        RAW_PUT_LITERAL(" sp=0x");
        raw_hex((unsigned long)sp);
        RAW_PUT_LITERAL("\n");
        if (guest_root_fd < 0) {
            close(report_fd);
            report_fd = -1;
        }
    }
    jump_to(sp, jump_entry);
}

int shim_run_root(const char *root, const char *exe_rel_in,
                  int nargs, char **nargv, char **envp) {
    return shim_run_root_on_stack(root, exe_rel_in, nargs, nargv, envp, NULL, 0);
}

struct shim_dirent64 {
    uint64_t d_ino;
    int64_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[];
};

/* Emulate exec's FD_CLOEXEC sweep for the in-process handoff. Keep the
 * shim's own high-numbered root/report fds alive. */
static void close_cloexec_guest_fds(void) {
    long dfd = raw6(SYS_openat, AT_FDCWD, (long)"/proc/self/fd",
                    O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0, 0, 0);
    if (dfd < 0) return;
    char buf[4096] __attribute__((aligned(8)));
    for (;;) {
        long n = raw6(SYS_getdents64, dfd, (long)buf, sizeof(buf), 0, 0, 0);
        if (n <= 0) break;
        long off = 0;
        while (off < n) {
            struct shim_dirent64 *de = (struct shim_dirent64 *)(buf + off);
            if (de->d_reclen == 0) break;
            const char *nm = de->d_name;
            int fd = 0, ok = 1;
            for (const char *q = nm; *q; q++) {
                if (*q < '0' || *q > '9') { ok = 0; break; }
                fd = fd * 10 + (*q - '0');
            }
            if (ok && fd > 2 && (long)fd != dfd &&
                fd != guest_root_fd && fd != host_root_fd && fd != report_fd) {
                long fl = raw6(SYS_fcntl, fd, F_GETFD, 0, 0, 0, 0);
                if (fl >= 0 && (fl & FD_CLOEXEC))
                    raw6(SYS_close, fd, 0, 0, 0, 0, 0);
            }
            off += de->d_reclen;
        }
    }
    raw6(SYS_close, dfd, 0, 0, 0, 0, 0);
}

static int shim_exec_guest(const char *rel, char *const argv[], char *const envp[]) {
    RAW_PUT_LITERAL("EXEC_GUEST_ENTER\n");
    RAW_PUT_LITERAL("EXEC_PID=0x");
    raw_hex(raw6(SYS_getpid, 0, 0, 0, 0, 0, 0));
    RAW_PUT_LITERAL("\n");
    char main_path[PATH_MAX];
    char exe_guest[PATH_MAX];
    int rc = join_root_rel(main_path, sizeof(main_path), rel);
    if (rc < 0) return rc;
    rc = join_slash_rel(exe_guest, sizeof(exe_guest), rel);
    if (rc < 0) return rc;

    struct image main_img, linker_img;
    sl_memset(&linker_img, 0, sizeof(linker_img));
    RAW_PUT_LITERAL("EXEC_LOAD_MAIN\n");
    rc = elf_load(main_path, &main_img);
    if (rc < 0) return rc;
    RAW_PUT_LITERAL("EXEC_LOAD_LINKER\n");
    rc = load_interpreter(&main_img, &linker_img);
    if (rc < 0) return rc;
    RAW_PUT_LITERAL("EXEC_LOAD_DONE\n");

    char *fallback_argv[2] = {exe_guest, NULL};
    if (!argv || !argv[0]) argv = fallback_argv;
    int argc = 0;
    while (argv[argc]) {
        if (++argc >= 4096) return -E2BIG;
    }
    uintptr_t sp;
    set_guest_identity(exe_guest, argc, (char **)argv);
    char **genv = guest_env_with_path((char **)envp);
    rc = build_stack(argc, (char **)argv, genv,
                     &main_img, linker_img.bias, &sp, NULL);
    if (rc < 0) return rc;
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
    close_cloexec_guest_fds();
    jump_to(sp, linker_img.entry);
}

#ifndef SHIM_LIB
int main(int argc, char **argv, char **envp) {
    capture_aux();
    link_copy_enabled = getenv("SHIM_LINK_COPY") != NULL;
    const char *rp = getenv("SHIM_REPORT");
    if (rp) {
        report_fd = !strcmp(rp, "/dev/stderr") ? fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3)
            : open(rp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (report_fd >= 0) report_fd = move_fd_high(report_fd);
    }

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

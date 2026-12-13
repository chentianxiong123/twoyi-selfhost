/* M2a loader shim: map a guest ELF, build the initial stack/auxv, jump.
 *
 * No seccomp yet. This milestone validates the hard part that the kernel
 * normally does for PT_INTERP: map the main image (and later a linker),
 * synthesize AT_PHDR/AT_ENTRY/AT_BASE/AT_EXECFN, and enter at e_entry.
 *
 * Build (prototype, Debian aarch64 gcc):
 *   aarch64-linux-gnu-gcc -O2 -static -o loader_shim loader_shim.c
 * Run:
 *   qemu-aarch64 ./loader_shim ./guest_ok
 */
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define STACK_SIZE (1UL << 20)
#define PAGE_MASK  (~0xfffUL)

struct image {
    uintptr_t bias;
    uintptr_t entry;
    uintptr_t phdr;
    uint16_t phnum;
    uint16_t phentsize;
};

static int elf_load(const char *path, struct image *img) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { perror("open guest"); return -1; }
    struct stat st;
    if (fstat(fd, &st) < 0) { perror("fstat guest"); close(fd); return -1; }
    void *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) { perror("mmap guest"); close(fd); return -1; }

    const Elf64_Ehdr *eh = map;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_machine != EM_AARCH64 ||
        eh->e_phentsize != sizeof(Elf64_Phdr)) {
        fprintf(stderr, "not an aarch64 ELF64: %s\n", path);
        munmap(map, (size_t)st.st_size); close(fd); return -1;
    }
    const Elf64_Phdr *ph = (const Elf64_Phdr *)((const char *)map + eh->e_phoff);
    uintptr_t min_v = ~0UL, max_v = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        uintptr_t s = ph[i].p_vaddr & PAGE_MASK;
        uintptr_t e = (ph[i].p_vaddr + ph[i].p_memsz + 0xfff) & PAGE_MASK;
        if (s < min_v) min_v = s;
        if (e > max_v) max_v = e;
    }
    if (max_v <= min_v) { fprintf(stderr, "no PT_LOAD\n"); munmap(map, (size_t)st.st_size); close(fd); return -1; }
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
        fprintf(stderr, "unsupported ELF type %u\n", eh->e_type);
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
                       const struct image *img, uintptr_t base, uintptr_t *sp_out) {
    void *stk = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stk == MAP_FAILED) { perror("mmap stack"); return -1; }
    uintptr_t p = (uintptr_t)stk + STACK_SIZE;

    /* strings: argv/env, platform, random */
    char *exe = push_str(&p, argv[0]);
    char **argp = calloc((size_t)argc, sizeof(char *));
    for (int i = 0; i < argc; i++) argp[i] = push_str(&p, argv[i]);
    int envc = 0;
    while (envp && envp[envc]) envc++;
    char **envpp = calloc((size_t)envc, sizeof(char *));
    for (int i = 0; i < envc; i++) envpp[i] = push_str(&p, envp[i]);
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

    p &= ~0xfUL;
    p -= (uintptr_t)n * sizeof(struct aux_ent);
    memcpy((void *)p, a, (size_t)n * sizeof(struct aux_ent));
    uintptr_t aux_start = p;

    p -= (uintptr_t)(envc + 1) * sizeof(uintptr_t);
    uintptr_t *ep = (uintptr_t *)p;
    for (int i = 0; i < envc; i++) ep[i] = (uintptr_t)envpp[i];
    ep[envc] = 0;

    /* keep argv[] immediately after argc; pad before argv only (envp pointer
       is explicit, so a gap between envp and argv is harmless). */
    size_t argv_bytes = (size_t)(argc + 1) * sizeof(uintptr_t);
    uintptr_t argv_start = (p - argv_bytes) & ~0xfUL;
    if (((argv_start - 8) & 0xfUL) != 0) argv_start -= 8;
    uintptr_t *ap = (uintptr_t *)argv_start;
    for (int i = 0; i < argc; i++) ap[i] = (uintptr_t)argp[i];
    ap[argc] = 0;

    uintptr_t sp = argv_start - sizeof(uintptr_t);
    *(uintptr_t *)sp = (uintptr_t)argc;
    (void)aux_start;
    *sp_out = sp;
    return 0;
}

static void __attribute__((noreturn)) jump_to(uintptr_t sp, uintptr_t entry) {
    __asm__ volatile("mov sp, %0\n\tbr %1" :: "r"(sp), "r"(entry) : "memory");
    __builtin_unreachable();
}

int main(int argc, char **argv, char **envp) {
    if (argc < 2) { fprintf(stderr, "usage: %s GUEST_ELF [args...]\n", argv[0]); return 2; }
    struct image img;
    if (elf_load(argv[1], &img) < 0) return 2;
    uintptr_t sp;
    if (build_stack(argc - 1, &argv[1], envp, &img, 0, &sp) < 0) return 2;
    fprintf(stderr, "SHIM: entry=0x%lx phdr=0x%lx sp=0x%lx\n",
            (unsigned long)img.entry, (unsigned long)img.phdr, (unsigned long)sp);
    jump_to(sp, img.entry);
}

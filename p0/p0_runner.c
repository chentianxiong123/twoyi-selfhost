#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <unistd.h>
#include "guest_root.h"

extern void p0_enter(void *guest_sp, void *guest_entry, void *tls) __attribute__((noreturn));

static void die(const char *what) {
    fprintf(stderr, "p0_runner: %s: %s\n", what, strerror(errno));
    exit(127);
}
static uint64_t page_down(uint64_t v, uint64_t a) { return v & ~(a - 1); }
static uint64_t page_up(uint64_t v, uint64_t a) {
    if (v > UINT64_MAX - (a - 1)) { fprintf(stderr, "p0_runner: address overflow\n"); exit(127); }
    return (v + a - 1) & ~(a - 1);
}
static void read_exact(int fd, void *buf, size_t len, off_t off) {
    unsigned char *p = buf;
    while (len) {
        ssize_t n = pread(fd, p, len, off);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) die("pread");
        if (n == 0) { fprintf(stderr, "p0_runner: truncated ELF\n"); exit(127); }
        p += n; len -= (size_t)n; off += n;
    }
}
static int segment_prot(uint32_t flags) {
    int p = 0;
    if (flags & PF_R) p |= PROT_READ;
    if (flags & PF_W) p |= PROT_WRITE;
    if (flags & PF_X) p |= PROT_EXEC;
    return p;
}

typedef struct {
    Elf64_Ehdr eh;
    Elf64_Phdr *phdrs;
    uintptr_t bias;
    uintptr_t entry;
    uintptr_t phdr_addr;
    void *image;
    size_t image_len;
    void *tls_image;
    size_t tls_size;
} LoadedElf;

static void apply_relative_relocations(LoadedElf *obj, long page_size) {
    const Elf64_Phdr *dyn_ph = NULL;
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        if (obj->phdrs[i].p_type == PT_DYNAMIC) {
            dyn_ph = &obj->phdrs[i];
            break;
        }
    }
    if (!dyn_ph) return;
    if (dyn_ph->p_memsz < sizeof(Elf64_Dyn) ||
        dyn_ph->p_vaddr > UINT64_MAX - dyn_ph->p_memsz ||
        dyn_ph->p_vaddr < page_down(dyn_ph->p_vaddr, (uint64_t)page_size)) {
        fprintf(stderr, "p0_runner: invalid PT_DYNAMIC\n");
        exit(126);
    }
    uintptr_t dyn_start = obj->bias + dyn_ph->p_vaddr;
    size_t dyn_count = (size_t)(dyn_ph->p_memsz / sizeof(Elf64_Dyn));
    const Elf64_Dyn *dyn = (const Elf64_Dyn *)dyn_start;
    uintptr_t rela_addr = 0;
    uint64_t rela_size = 0, rela_ent = sizeof(Elf64_Rela);
    uintptr_t relr_addr = 0;
    uint64_t relr_size = 0, relr_ent = sizeof(Elf64_Addr);
    for (size_t i = 0; i < dyn_count; ++i) {
        if (dyn[i].d_tag == DT_NULL) break;
        switch (dyn[i].d_tag) {
        case DT_RELA: rela_addr = obj->bias + dyn[i].d_un.d_ptr; break;
        case DT_RELASZ: rela_size = dyn[i].d_un.d_val; break;
        case DT_RELAENT: rela_ent = dyn[i].d_un.d_val; break;
        case DT_RELR: relr_addr = obj->bias + dyn[i].d_un.d_ptr; break;
        case DT_RELRSZ: relr_size = dyn[i].d_un.d_val; break;
        case DT_RELRENT: relr_ent = dyn[i].d_un.d_val; break;
        }
    }
    if (rela_addr && rela_size) {
      if (rela_ent != sizeof(Elf64_Rela) || rela_size % rela_ent != 0) {
        fprintf(stderr, "p0_runner: unsupported RELA layout\n");
        exit(126);
      }
      for (uint64_t off = 0; off < rela_size; off += rela_ent) {
        const Elf64_Rela *rel = (const Elf64_Rela *)(rela_addr + off);
        unsigned type = ELF64_R_TYPE(rel->r_info);
        uintptr_t where = obj->bias + rel->r_offset;
        if (type != R_AARCH64_RELATIVE) {
            fprintf(stderr, "p0_runner: unsupported AArch64 relocation %u\n", type);
            exit(126);
        }
        * (Elf64_Addr *)where = obj->bias + (uintptr_t)rel->r_addend;
      }
    }
    // Android/AArch64 linkers may use packed relative relocations (DT_RELR).
    if (relr_addr && relr_size) {
      if (relr_ent != sizeof(Elf64_Addr) || relr_size % relr_ent != 0) {
        fprintf(stderr, "p0_runner: unsupported RELR layout\n");
        exit(126);
      }
      uintptr_t where = 0;
      const Elf64_Addr *entries = (const Elf64_Addr *)relr_addr;
      for (uint64_t i = 0; i < relr_size / relr_ent; ++i) {
        Elf64_Addr entry = entries[i];
        if ((entry & 1) == 0) {
          where = obj->bias + (uintptr_t)entry;
          *(Elf64_Addr *)where += obj->bias;
          where += sizeof(Elf64_Addr);
        } else {
          if (!where) {
            fprintf(stderr, "p0_runner: RELR bitmap without base\n");
            exit(126);
          }
          for (unsigned bit = 1; bit < 64; ++bit) {
            if (entry & ((Elf64_Addr)1 << bit))
              *(Elf64_Addr *)where += obj->bias;
            where += sizeof(Elf64_Addr);
          }
        }
      }
    }
}

static void prepare_tls(LoadedElf *obj, long page_size, int fd) {
    const Elf64_Phdr *tls = NULL;
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        if (obj->phdrs[i].p_type == PT_TLS) { tls = &obj->phdrs[i]; break; }
    }
    if (!tls) return;
    if (tls->p_memsz < tls->p_filesz || tls->p_align == 0 ||
        (tls->p_align & (tls->p_align - 1)) != 0) {
        fprintf(stderr, "p0_runner: invalid PT_TLS\n");
        exit(126);
    }
    size_t alloc_size = (size_t)page_up(tls->p_memsz ? tls->p_memsz : 1, (uint64_t)page_size);
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) die("mmap guest TLS");
    if (tls->p_filesz) read_exact(fd, mem, (size_t)tls->p_filesz, (off_t)tls->p_offset);
    obj->tls_image = mem;
    obj->tls_size = alloc_size;
}

static uintptr_t find_phdr_addr(const LoadedElf *obj) {
    for (size_t i = 0; i < obj->eh.e_phnum; ++i)
        if (obj->phdrs[i].p_type == PT_PHDR)
            return obj->bias + obj->phdrs[i].p_vaddr;
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        const Elf64_Phdr *ph = &obj->phdrs[i];
        if (ph->p_type == PT_LOAD && obj->eh.e_phoff >= ph->p_offset &&
            obj->eh.e_phoff + obj->eh.e_phnum * sizeof(Elf64_Phdr) <= ph->p_offset + ph->p_filesz)
            return obj->bias + ph->p_vaddr + (obj->eh.e_phoff - ph->p_offset);
    }
    return obj->bias + obj->eh.e_phoff;
}

static void load_elf_fd(int fd, LoadedElf *obj, long page_size, int fixture_abi) {
    memset(obj, 0, sizeof(*obj));
    read_exact(fd, &obj->eh, sizeof(obj->eh), 0);
    if (memcmp(obj->eh.e_ident, ELFMAG, SELFMAG) != 0 ||
        obj->eh.e_ident[EI_CLASS] != ELFCLASS64 || obj->eh.e_ident[EI_DATA] != ELFDATA2LSB ||
        obj->eh.e_machine != EM_AARCH64 ||
        (obj->eh.e_type != ET_EXEC && obj->eh.e_type != ET_DYN) ||
        obj->eh.e_phentsize != sizeof(Elf64_Phdr) || obj->eh.e_phnum == 0) {
        fprintf(stderr, "p0_runner: unsupported ELF object\\n"); exit(126);
    }
    size_t phdr_bytes = (size_t)obj->eh.e_phnum * sizeof(Elf64_Phdr);
    obj->phdrs = calloc(1, phdr_bytes);
    if (!obj->phdrs) die("calloc phdrs");
    read_exact(fd, obj->phdrs, phdr_bytes, (off_t)obj->eh.e_phoff);
    uint64_t min_vaddr = UINT64_MAX, max_vaddr = 0;
    size_t load_count = 0;
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        const Elf64_Phdr *ph = &obj->phdrs[i];
        if (ph->p_type != PT_LOAD) continue;
        if (ph->p_memsz < ph->p_filesz || ph->p_vaddr > UINT64_MAX - ph->p_memsz || ph->p_offset > (uint64_t)INT64_MAX) {
            fprintf(stderr, "p0_runner: invalid PT_LOAD\\n"); exit(126);
        }
        uint64_t s = page_down(ph->p_vaddr, (uint64_t)page_size);
        uint64_t e = page_up(ph->p_vaddr + ph->p_memsz, (uint64_t)page_size);
        if (s < min_vaddr) min_vaddr = s;
        if (e > max_vaddr) max_vaddr = e;
        ++load_count;
    }
    if (!load_count || max_vaddr <= min_vaddr) { fprintf(stderr, "p0_runner: no PT_LOAD\\n"); exit(126); }
    obj->image_len = (size_t)(max_vaddr - min_vaddr);
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
    void *hint = NULL;
    if (obj->eh.e_type == ET_EXEC) { flags |= MAP_FIXED; hint = (void *)(uintptr_t)min_vaddr; }
    obj->image = mmap(hint, obj->image_len, PROT_READ | PROT_WRITE | PROT_EXEC, flags, -1, 0);
    if (obj->image == MAP_FAILED) die("mmap ELF object");
    obj->bias = (uintptr_t)obj->image - min_vaddr;
    obj->entry = obj->bias + obj->eh.e_entry;
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        const Elf64_Phdr *ph = &obj->phdrs[i];
        if (ph->p_type == PT_LOAD && ph->p_filesz)
            read_exact(fd, (void *)(obj->bias + ph->p_vaddr), (size_t)ph->p_filesz, (off_t)ph->p_offset);
    }
    // A real ELF interpreter owns relocation and TLS setup. The hand-written
    // interpreter fixtures deliberately omit both and opt in to this toy ABI.
    if (fixture_abi) {
        apply_relative_relocations(obj, page_size);
        prepare_tls(obj, page_size, fd);
    }
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        const Elf64_Phdr *ph = &obj->phdrs[i];
        if (ph->p_type != PT_LOAD) continue;
        uintptr_t s = obj->bias + page_down(ph->p_vaddr, (uint64_t)page_size);
        uintptr_t e = obj->bias + page_up(ph->p_vaddr + ph->p_memsz, (uint64_t)page_size);
        if (mprotect((void *)s, (size_t)(e - s), segment_prot(ph->p_flags)) != 0) die("mprotect ELF object");
    }
    obj->phdr_addr = find_phdr_addr(obj);
}
static void push_word(uintptr_t **sp, uintptr_t value) { --*sp; **sp = value; }
static uintptr_t make_stack(uintptr_t top, uintptr_t phdr, const Elf64_Ehdr *eh,
                            uintptr_t main_entry, uintptr_t interp_base, const char *path) {
    // Preserve the incoming security state; Bionic requires this auxv entry.
    errno = 0;
    unsigned long secure = getauxval(AT_SECURE);
    if (errno != 0) die("getauxval AT_SECURE");
    uintptr_t *sp = (uintptr_t *)top;
    size_t n = strlen(path) + 1;
    sp = (uintptr_t *)((uintptr_t)sp - n);
    char *execfn = (char *)sp;
    memcpy(execfn, path, n);
    sp = (uintptr_t *)((uintptr_t)sp & ~(uintptr_t)15);
    sp = (uintptr_t *)((uintptr_t)sp - 16);
    unsigned char *random_addr = (unsigned char *)sp;
    for (size_t i = 0; i < 16; ++i) random_addr[i] = (unsigned char)(0xa5 ^ i);
    sp = (uintptr_t *)((uintptr_t)sp & ~(uintptr_t)15);
    // Build auxv in the order the guest reads it: tag, value, ..., AT_NULL, 0.
    const uintptr_t auxv[] = {
        AT_BASE, interp_base,
        AT_PAGESZ, 4096,
        AT_PHDR, phdr,
        AT_PHENT, eh->e_phentsize,
        AT_PHNUM, eh->e_phnum,
        AT_ENTRY, main_entry,
        AT_SECURE, secure,
        AT_RANDOM, (uintptr_t)random_addr,
        AT_EXECFN, (uintptr_t)execfn,
        AT_NULL, 0,
    };
    sp = (uintptr_t *)((uintptr_t)sp - sizeof(auxv));
    memcpy(sp, auxv, sizeof(auxv));
    push_word(&sp, 0);                    // envp terminator
    push_word(&sp, 0);                    // argv terminator
    push_word(&sp, (uintptr_t)execfn);    // argv[0]
    push_word(&sp, 1);                    // argc
    return (uintptr_t)sp;
}
static int interp_path(const LoadedElf *obj, char *out, size_t out_size) {
    for (size_t i = 0; i < obj->eh.e_phnum; ++i) {
        const Elf64_Phdr *ph = &obj->phdrs[i];
        if (ph->p_type != PT_INTERP) continue;
        if (ph->p_filesz == 0 || ph->p_filesz > out_size) return -1;
        // The PT_INTERP string lives in the mapped main image.
        memcpy(out, (const void *)(obj->bias + ph->p_vaddr), (size_t)ph->p_filesz);
        out[ph->p_filesz - 1] = 0;
        return 0;
    }
    return 1;
}

static int open_interpreter(const char *interp, int rootfd) {
    const char *override = getenv("P0_INTERP");
    if (override && *override) return open(override, O_RDONLY | O_CLOEXEC);
    if (rootfd >= 0) {
        if (interp[0] != '/' || interp[1] == '\0') {
            fprintf(stderr, "p0_runner: PT_INTERP is not an absolute guest path\n");
            exit(126);
        }
        return guest_root_open(rootfd, interp, O_RDONLY, 0);
    }
    return open(interp, O_RDONLY | O_CLOEXEC);
}

static int open_guest_file(const char *path, int rootfd) {
    if (rootfd < 0) return open(path, O_RDONLY | O_CLOEXEC);
    if (!path[0]) { errno = ENOENT; return -1; }
    char absolute[PATH_MAX];
    int n = path[0] == '/' ? snprintf(absolute, sizeof(absolute), "%s", path)
                           : snprintf(absolute, sizeof(absolute), "/%s", path);
    if (n < 0 || (size_t)n >= sizeof(absolute)) { errno = ENAMETOOLONG; return -1; }
    return guest_root_open(rootfd, absolute, O_RDONLY, 0);
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s GUEST-ELF\n", argv[0]); return 2; }
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0 || (page_size & (page_size - 1)) != 0) { fprintf(stderr, "p0_runner: bad page size\n"); return 127; }
    int rootfd = -1;
    const char *root = getenv("P0_ROOT");
    if (root && *root) {
        rootfd = open(root, O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (rootfd < 0) die("open guest root");
    }
    int main_fd = open_guest_file(argv[1], rootfd);
    if (main_fd < 0) die("open guest");
    int fixture_abi = getenv("P0_FIXTURE_ABI") &&
                      strcmp(getenv("P0_FIXTURE_ABI"), "1") == 0;
    LoadedElf main_obj;
    load_elf_fd(main_fd, &main_obj, page_size, fixture_abi);

    char interp[256] = {0};
    int has_interp = interp_path(&main_obj, interp, sizeof(interp));
    if (has_interp < 0) { fprintf(stderr, "p0_runner: invalid PT_INTERP\n"); return 126; }
    LoadedElf interp_obj;
    memset(&interp_obj, 0, sizeof(interp_obj));
    int interp_fd = -1;
    if (has_interp == 0) {
        interp_fd = open_interpreter(interp, rootfd);
        if (interp_fd < 0) die("open interpreter");
        load_elf_fd(interp_fd, &interp_obj, page_size, fixture_abi);
    }

    size_t stack_size = 1u << 20;
    void *stack = mmap(NULL, stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stack == MAP_FAILED) die("mmap guest stack");
    uintptr_t guest_sp = make_stack((uintptr_t)stack + stack_size - 16,
                                    main_obj.phdr_addr, &main_obj.eh,
                                    main_obj.entry,
                                    interp_obj.image ? interp_obj.bias : 0,
                                    argv[1]);
    uintptr_t guest_entry = interp_obj.image ? interp_obj.entry : main_obj.entry;
    fprintf(stderr, "p0_runner: abi=%s type=%u interp=%s main_bias=0x%" PRIxPTR
                    " interp_bias=0x%" PRIxPTR " entry=0x%" PRIxPTR
                    " sp=0x%" PRIxPTR " phdr=0x%" PRIxPTR "\n",
            fixture_abi ? "fixture" : "interpreter-owned",
            main_obj.eh.e_type, has_interp == 0 ? interp : "<none>",
            main_obj.bias, interp_obj.image ? interp_obj.bias : 0,
            guest_entry, guest_sp, main_obj.phdr_addr);
    fflush(stderr);
    close(main_fd);
    if (interp_fd >= 0) close(interp_fd);
    if (rootfd >= 0) close(rootfd);
    free(main_obj.phdrs);
    free(interp_obj.phdrs);
    p0_enter((void *)guest_sp, (void *)guest_entry,
             interp_obj.tls_image ? interp_obj.tls_image : main_obj.tls_image);
}

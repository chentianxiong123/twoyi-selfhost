#define _GNU_SOURCE
#include "inherited_art.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define LOW_LIMIT UINT64_C(0x100000000)
#define MAP_LIMIT 512

static int suffix(const char *name, const char *end) {
    size_t n = strlen(name), e = strlen(end);
    return n >= e && !strcmp(name + n - e, end);
}

static int boot_file(const char *name) {
    static const char *const roots[] = {
        "/system/framework/", "/system_ext/framework/", "/product/framework/",
        "/apex/com.android.art/javalib/"
    };
    int trusted = 0;
    for (size_t i = 0; i < sizeof(roots) / sizeof(*roots); ++i)
        if (!strncmp(name, roots[i], strlen(roots[i]))) trusted = 1;
    const char *base = strrchr(name, '/');
    return trusted && base && !strncmp(base + 1, "boot", 4) &&
        (base[5] == '.' || base[5] == '-') &&
        (suffix(base, ".art") || suffix(base, ".oat") || suffix(base, ".vdex"));
}

int inherited_art_parse(const char *line, InheritedArtMap *map) {
    unsigned long start, end, offset;
    unsigned major, minor;
    unsigned long long inode;
    char perms[5];
    int at = 0;
    if (sscanf(line, "%lx-%lx %4s %lx %x:%x %llu %n", &start, &end, perms,
               &offset, &major, &minor, &inode, &at) != 7 || !at || start >= end)
        return -1;
    map->start = start;
    map->end = end;
    map->kind = INHERITED_KEEP;
    if (end > LOW_LIMIT) return 0;
    char name[4096];
    size_t length = strcspn(line + at, "\r\n");
    if (length >= sizeof(name)) return -1;
    memcpy(name, line + at, length);
    name[length] = 0;
    if ((!strncmp(name, "[anon:dalvik-", 13) && suffix(name, "]")) ||
        !strcmp(name, "/memfd:jit-cache (deleted)") ||
        !strcmp(name, "/memfd:jit-zygote-cache (deleted)"))
        map->kind = INHERITED_ART;
    else if (boot_file(name)) map->kind = INHERITED_BOOT;
    else if (!strcmp(name, "[anon:.bss]") && !strcmp(perms, "rw-p"))
        map->kind = INHERITED_BSS;
    return 0;
}

int inherited_art_drop(const InheritedArtMap *maps, size_t count, size_t index) {
    if (index >= count) return 0;
    const InheritedArtMap *map = maps + index;
    if (map->end > LOW_LIMIT) return 0;
    if (map->kind == INHERITED_ART || map->kind == INHERITED_BOOT) return 1;
    /* An anonymous native .bss is not enough: only the one-page/short region
       surrounded by contiguous boot-file segments belongs to the old image. */
    return map->kind == INHERITED_BSS && index && index + 1 < count &&
        maps[index - 1].kind == INHERITED_BOOT && maps[index + 1].kind == INHERITED_BOOT &&
        maps[index - 1].end == map->start && map->end == maps[index + 1].start;
}

int release_inherited_art(pid_t parent) {
    InheritedArtMap maps[MAP_LIMIT];
    /* Native code and the launcher's working stack must stay outside the
       compressed-reference range. Never run this cleanup in the host VM. */
    if (getpid() == parent || getppid() != parent ||
        (uintptr_t)&release_inherited_art < LOW_LIMIT || (uintptr_t)maps < LOW_LIMIT) {
        errno = EPERM;
        return -1;
    }
    FILE *input = fopen("/proc/self/maps", "re");
    if (!input) return -1;
    char line[4608];
    size_t count = 0;
    int error = 0;
    /* Collect/validate the complete plan before changing any mapping. Neither
       stdio's high native allocation nor the caller's JNI stack is removed. */
    while (fgets(line, sizeof(line), input)) {
        InheritedArtMap map;
        if (!strchr(line, '\n') || inherited_art_parse(line, &map)) {
            error = EINVAL;
            break;
        }
        if (map.start >= LOW_LIMIT) continue;
        if (count == MAP_LIMIT) { error = E2BIG; break; }
        maps[count++] = map;
    }
    if (ferror(input)) error = EIO;
    fclose(input);
    if (error) { errno = error; return -1; }
    size_t bytes = 0;
    unsigned removed = 0;
    for (size_t i = 0; i < count; ++i) if (inherited_art_drop(maps, count, i)) {
        size_t size = maps[i].end - maps[i].start;
        if (munmap((void *)maps[i].start, size)) return -1;
        bytes += size;
        ++removed;
    }
    fprintf(stderr, "ContainerExec: inherited ART released maps=%u virtualBytes=%zu\n", removed, bytes);
    return 0;
}

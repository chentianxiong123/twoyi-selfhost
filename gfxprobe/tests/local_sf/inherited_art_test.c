#define _GNU_SOURCE
#include "inherited_art.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static InheritedArtMap mapping(const char *name, unsigned expected) {
    char line[4608];
    snprintf(line, sizeof(line), "70000000-70001000 rw-p 00000000 00:00 0 %s\n", name);
    InheritedArtMap map;
    assert(!inherited_art_parse(line, &map));
    assert(map.start == 0x70000000 && map.end == 0x70001000 && map.kind == expected);
    return map;
}

int main(void) {
    mapping("[anon:dalvik-main space (region space)]", INHERITED_ART);
    mapping("[anon:dalvik-Sentinel fault page]", INHERITED_ART);
    mapping("/memfd:jit-zygote-cache (deleted)", INHERITED_ART);
    mapping("/memfd:jit-cache (deleted)", INHERITED_ART);
    mapping("/system/framework/arm64/boot.oat", INHERITED_BOOT);
    mapping("/apex/com.android.art/javalib/arm64/boot-core-libart.vdex", INHERITED_BOOT);
    mapping("/system_ext/framework/arm64/boot-oem.art", INHERITED_BOOT);
    mapping("/system/lib64/libc.so", INHERITED_KEEP);
    mapping("/system/framework/arm64/not-boot.oat", INHERITED_KEEP);
    mapping("/system/framework/arm64/bootleg.oat", INHERITED_KEEP);
    mapping("/data/user/0/io.androidcontainer.localsf/files/b/system/framework/arm64/boot.art", INHERITED_KEEP);
    mapping("/memfd:other-cache (deleted)", INHERITED_KEEP);
    mapping("[anon:other-native]", INHERITED_KEEP);
    mapping("", INHERITED_KEEP);
    InheritedArtMap maps[] = {
        {0x70000000, 0x70001000, INHERITED_BOOT},
        {0x70001000, 0x70002000, INHERITED_BSS},
        {0x70002000, 0x70003000, INHERITED_BOOT}
    };
    assert(inherited_art_drop(maps, 3, 1));
    maps[2].start++;
    assert(!inherited_art_drop(maps, 3, 1));
    maps[2].start--;
    maps[2].kind = INHERITED_KEEP;
    assert(!inherited_art_drop(maps, 3, 1));
    assert(!inherited_art_drop(maps, 3, 3));
    InheritedArtMap high;
    assert(!inherited_art_parse("100000000-100001000 rw-p 0 00:00 0 [anon:dalvik-host]\n", &high));
    assert(high.kind == INHERITED_KEEP);
    assert(inherited_art_parse("bad map\n", &high) < 0);
    assert(inherited_art_parse("70001000-70000000 rw-p 0 00:00 0\n", &high) < 0);
    assert(release_inherited_art(getpid()) < 0 && errno == EPERM);

    /* Real fork: remove an explicitly named JIT memfd copy; leave the native
       mapping next to it and the parent's two mappings intact. No MAP_FIXED. */
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    int jit = memfd_create("jit-cache", MFD_CLOEXEC);
    assert(jit >= 0 && !ftruncate(jit, (off_t)page));
    unsigned char *old = mmap((void *)0x60000000, page, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_FIXED_NOREPLACE, jit, 0);
    assert(!close(jit));
    unsigned char *keep = mmap((void *)0x60010000, page, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(old != MAP_FAILED && keep != MAP_FAILED);
    *old = 17;
    *keep = 29;
    pid_t parent = getpid(), child = fork();
    assert(child >= 0);
    if (!child) {
        if (release_inherited_art(parent)) _exit(1);
        unsigned char resident;
        if (mincore(old, page, &resident) != -1 || errno != ENOMEM || *keep != 29) _exit(2);
        _exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(*old == 17 && *keep == 29);
    assert(!munmap(old, page) && !munmap(keep, page));
    puts("Inherited ART cleanup: classification, preserved native memory, parent guard and child-only unmap passed");
    return 0;
}

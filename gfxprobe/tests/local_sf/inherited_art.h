#ifndef CONTAINER_INHERITED_ART_H
#define CONTAINER_INHERITED_ART_H

#include <stdint.h>
#include <sys/types.h>

enum { INHERITED_KEEP, INHERITED_ART, INHERITED_BOOT, INHERITED_BSS };
typedef struct {
    uintptr_t start, end;
    unsigned kind;
} InheritedArtMap;

int inherited_art_parse(const char *line, InheritedArtMap *map);
int inherited_art_drop(const InheritedArtMap *maps, size_t count, size_t index);
/* Only the fork child immediately handing off to a new VM may call this. */
int release_inherited_art(pid_t parent);

#endif

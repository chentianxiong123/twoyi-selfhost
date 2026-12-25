#pragma once
#include "frame_protocol.h"

typedef struct { size_t count; const void *rects; } Region;
typedef struct {
    int channel, backing, acquire;
    BufferInfo target;
    bool validated;
    unsigned sequence, releases;
    unsigned action;
    bool visible;
    BufferInfo overlay;
    Rect crop, dest;
    int overlay_fd, overlay_acquire; // owned only while action == UPDATE
} ClientComposer;

// Stage geometry and buffer together before validation. No update keeps the
// previous layer without re-submitting its backing or releasing it early.
int32_t stage_overlay(ClientComposer *, const ClientHandle *, int, Rect, Rect);
int32_t remove_overlay(ClientComposer *);
int32_t validate_display(ClientComposer *, uint64_t, uint32_t *, uint32_t *);
int32_t set_client_target(ClientComposer *, uint64_t, const ClientHandle *, int, int32_t, Region);
int32_t present_display(ClientComposer *, uint64_t, int *, int *overlay_release);
void clear_composer(ClientComposer *);

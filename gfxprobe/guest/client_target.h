#pragma once
#include "frame_protocol.h"

// Android 13 HWC2 call shapes for a single display, client target and one optional overlay.
// This is a linked test adapter, not a loadable HAL. The private native handle
// carries one dma-buf and five integers. No vendor handle is cast to this type.
typedef struct {
    int version, num_fds, num_ints, fd;
    BufferInfo info;
} ClientHandle;
typedef struct { size_t count; const void *rects; } Region;
typedef struct {
    int channel, backing, acquire;
    BufferInfo target;
    bool validated;
    unsigned sequence, presents, releases, overlay_releases;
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
int32_t present_display(ClientComposer *, uint64_t, int *);
bool wait_and_close(int fd);

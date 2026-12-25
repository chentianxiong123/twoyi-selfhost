#pragma once
#include "frame_protocol.h"

// Android 13 HWC2 call shapes for a single display, precomposed client target.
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
    unsigned sequence, presents, releases;
} ClientComposer;

int32_t validate_display(ClientComposer *, uint64_t, uint32_t *, uint32_t *);
int32_t set_client_target(ClientComposer *, uint64_t, const ClientHandle *, int, int32_t, Region);
int32_t present_display(ClientComposer *, uint64_t, int *);
bool wait_and_close(int fd);

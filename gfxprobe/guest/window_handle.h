#pragma once
#include <cutils/native_handle.h>
#include <string.h>
#include "frame_protocol.h"

// Only local SF window inputs carry a second FD. HIDL and GraphicBuffer
// duplicate both descriptors; the last writer closing ends the host loan.
// Normalize the variable native_handle layout for the existing pixel code.
static inline bool unpack_graphic_handle(const native_handle_t *h, ClientHandle *out) {
#ifdef __cplusplus
    static_assert(sizeof(native_handle_t) == 12 && sizeof(ClientHandle) == 36, "handle ABI");
#else
    _Static_assert(sizeof(native_handle_t) == 12 && sizeof(ClientHandle) == 36, "handle ABI");
#endif
    if (!h || h->version != 12 || (h->numFds != 1 && h->numFds != 2) || h->numInts != 5) return false;
    *out = (ClientHandle){.version=12, .num_fds=1, .num_ints=5, .fd=h->data[0]};
    memcpy(&out->info, h->data + h->numFds, sizeof(out->info));
    return window_slot(out->info.slot) || bitmap_slot(out->info.slot) ?
        h->numFds == 2 && h->data[1] >= 0 : h->numFds == 1;
}

#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// Private transport between the test composer and the APK, not an HIDL wire format.
enum { SLOT_COUNT = 2, WIDTH = 480, HEIGHT = 800, FRAME_COUNT = 180, FORMAT_RGBA8888 = 1, FORMAT_RGBX8888 = 2 };
static inline bool window_format(uint32_t f) { return f == FORMAT_RGBA8888 || f == FORMAT_RGBX8888; }
enum { OVERLAY_W = 256, OVERLAY_H = 128, POOL_SIZE = 2 * SLOT_COUNT, MAX_FDS = 4 };
// Local SF window inputs never overlap display targets or overlay slots.
// Desktop, WebView and a transient SystemUI Toast can hold more than 24
// simultaneous leases. The host still enforces its independent 64 MiB cap.
enum { WINDOW_FIRST = POOL_SIZE, WINDOW_COUNT = 32 };
static inline bool window_slot(uint32_t slot) { return slot - WINDOW_FIRST < WINDOW_COUNT; }
// Sampled hardware bitmaps are independent of BufferQueue/window loans.
// Permit full-resolution photos; the allocator separately enforces its 64 MiB
// retained backing budget, including stride, before publishing any lease.
enum { BITMAP_FIRST = 64, BITMAP_COUNT = 128, BITMAP_MAX = 4096 };
static inline bool bitmap_slot(uint32_t slot) { return slot - BITMAP_FIRST < BITMAP_COUNT; }
static inline bool bitmap_size(uint32_t w, uint32_t h) {
    return w && h && w <= BITMAP_MAX && h <= BITMAP_MAX;
}
// Wallpapers span two display widths; rotation can exchange the axes. Keep
// insets bounded and never import these producer windows as display targets.
#define PANEL_SLOT (UINT32_MAX - 1u)
static inline bool panel_size(uint32_t w, uint32_t h) {
    return w && h && ((w <= 2*WIDTH + 256 && h <= 2*HEIGHT + 256) ||
                     (w <= 2*HEIGHT + 256 && h <= 2*WIDTH + 256));
}
enum { KEEP, UPDATE, REMOVE, MOVE };
enum { BUFFER = 1, PRESENT, COMPLETE, FINISHED, DRAW, DRAW_FENCE, COMPOSER_CLOSED, SHARED_MEMORY, ALLOC_TARGET, ALLOC_WINDOW, ALLOC_PANEL, ALLOC_BITMAP };
enum { PRESENT_FD = 1, RELEASE_FD = 2, OVERLAY_RELEASE_FD = 4 };
typedef struct {
    uint32_t slot, width, height, stride, format;
} BufferInfo;
// Private transport under the HWC2 device. The private native handle
// carries one dma-buf and five integers. No vendor handle is cast to this type.
typedef struct {
    int version, num_fds, num_ints, fd;
    BufferInfo info;
} ClientHandle;
typedef struct { int32_t left, top, right, bottom; } Rect;
bool fits(Rect r, int width, int height);
typedef struct {
    uint32_t type, sequence;
    BufferInfo info;
    uint32_t action;
    BufferInfo overlay;
    Rect crop, dest;
    uint32_t fences, presents, releases, overlay_releases;
    uint32_t direct_frames; // COMPOSER_CLOSED: fullscreen DEVICE presents
} Packet;

// PRESENT: target backing, optional overlay backing, then optional acquires
// (bit 0 target, bit 1 overlay). COMPLETE: present, target release, overlay
// release, omitting absent descriptors. Receiver owns every delivered FD.
bool wait_and_close(int fd);
bool send_rights(int socket, const void *data, size_t length, const int *fds, unsigned count);
int receive_message(int socket, void *data, size_t capacity, size_t *length, int *fds, unsigned limit);
bool send_packet(int socket, const Packet *p, const int *fds, unsigned count);
int receive_packet(int socket, Packet *p, int fds[MAX_FDS]);
int receive_rights(int socket, void *data, size_t capacity, size_t required, int *fds, unsigned limit);

#include <sys/stat.h>
typedef struct {
    BufferInfo info;
    struct stat identity;
} RegisteredBuffer;
bool matches_buffer(const RegisteredBuffer *slot, const BufferInfo *info, int fd);
// Validate the entire batch before giving any FD to SurfaceControl.
bool match_frame(const Packet *p, const int *fds, int count, unsigned sequence,
                 const RegisteredBuffer pool[POOL_SIZE], int current_overlay);
#ifdef __cplusplus
}
#endif

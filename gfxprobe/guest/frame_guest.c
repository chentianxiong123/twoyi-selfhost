#define _GNU_SOURCE
#include "frame_protocol.h"
#include "composer.h"
#include <dlfcn.h>
#include <string.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

// RGBA8888, little endian. A moving disc and eight sequence bits distinguish
// stale slots, flipped images and solid-color fallbacks on the actual display.
static void paint(uint32_t *pixels, size_t stride, unsigned frame) {
    int phase = frame % 180;
    int cx = 38 + 2 * (phase <= 90 ? phase : 180 - phase);
    for (int row = 0; row < HEIGHT; ++row) {
        int y = row * 256 / HEIGHT;
        for (int col = 0; col < WIDTH; ++col) {
            int x = col * 256 / WIDTH;
            uint32_t color = 0xff302015;
            if (y >= 24 && y < 48 && x % 32 >= 4 && x % 32 < 28)
                color = (frame >> (x / 32)) & 1 ? 0xffd6e344 : 0xff604433;
            if (y >= 124 && y < 132) color = 0xff604433;
            int dx = x - cx, dy = y - 128;
            if (dx * dx + dy * dy < 28 * 28) color = 0xffd6e344;
            if (y >= 208 && y < 224 && x < (int)((frame + 1) * 256 / FRAME_COUNT))
                color = 0xff529ffa;
            pixels[row * stride + col] = color;
        }
    }
}

// The green border is outside the source crop. Eight cells encode a separate
// counter so a stale overlay cannot pass by matching the base frame alone.
static int render_overlay(int socket, const ClientHandle *h, unsigned sequence, unsigned tick) {
    Packet draw = {.type = DRAW, .sequence = sequence, .overlay = h->info};
    FillBatch *batch = &draw.batch;
    batch->fills[batch->count++] = (Fill){{0, 0, OVERLAY_W, OVERLAY_H}, 0xff00ff00};
    for (int bit = 0; bit < 8; ++bit) {
        int x = 32 + bit * 24;
        uint32_t color = (tick >> bit) & 1 ? 0xff32dcf0 : 0xffb432d2;
        batch->fills[batch->count++] = (Fill){{x, 16, x + 24, 112}, color};
    }
    if (!send_packet(socket, &draw, NULL, 0)) return -1;
    Packet reply;
    int fds[MAX_FDS];
    int n = receive_packet(socket, &reply, fds);
    if (n == 1 && reply.type == DRAW_FENCE && reply.sequence == sequence &&
        reply.overlay.slot == h->info.slot) return fds[0];
    for (int i = 0; i < n; ++i) close(fds[i]);
    return -1;
}

static bool draw(const ClientHandle *h, uint32_t *pixels, unsigned n, bool dma) {
    // Anonymous shared memory is coherent on the offline peer. The Android
    // host always sends BUFFER; a failed DMA sync never falls back to SHM.
    struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE};
    if (dma && ioctl(h->fd, DMA_BUF_IOCTL_SYNC, &sync)) return false;
    paint(pixels, h->info.stride, n);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;
    return !dma || !ioctl(h->fd, DMA_BUF_IOCTL_SYNC, &sync);
}

static void hotplug(void *data, hwc2_display_t display, int32_t connection) {
    *(bool *)data = display == 0 && connection == HWC2_CONNECTION_CONNECTED;
}

#define LOAD(key, name) \
    union { hwc2_function_pointer_t raw; HWC2_PFN_##key fn; } name##_ptr = \
        {.raw = dev->getFunction(dev, HWC2_FUNCTION_##key)}; \
    HWC2_PFN_##key name = name##_ptr.fn; \
    if (!name) return 125

int main(int argc, char **argv) {
    if (argc != 2) return 110;
    int socket = atoi(argv[1]);
    if (setenv(AC_COMPOSER_CHANNEL, argv[1], 1)) return 122;
#ifdef AC_DYNAMIC_HWC
    void *library = dlopen(AC_COMPOSER_PATH, RTLD_NOW | RTLD_LOCAL);
    if (!library) return 123;
    const hw_module_t *module = dlsym(library, HAL_MODULE_INFO_SYM_AS_STR);
#else
    const hw_module_t *module = &HAL_MODULE_INFO_SYM;
#endif
    hwc2_device_t *dev = NULL;
    if (!module || module->tag != HARDWARE_MODULE_TAG || strcmp(module->id, HWC_HARDWARE_MODULE_ID) ||
        hwc2_open(module, &dev) || !dev || dev->common.tag != HARDWARE_DEVICE_TAG ||
        dev->common.version != HWC_DEVICE_API_VERSION_2_0) return 124;
    LOAD(REGISTER_CALLBACK, callback);
    LOAD(GET_DISPLAY_ATTRIBUTE, attribute);
    LOAD(SET_POWER_MODE, power);
    LOAD(CREATE_LAYER, create);
    LOAD(DESTROY_LAYER, destroy);
    LOAD(SET_LAYER_COMPOSITION_TYPE, set_type);
    LOAD(SET_LAYER_Z_ORDER, set_z);
    LOAD(SET_LAYER_SOURCE_CROP, crop);
    LOAD(SET_LAYER_DISPLAY_FRAME, frame);
    LOAD(SET_LAYER_BUFFER, buffer);
    LOAD(VALIDATE_DISPLAY, validate);
    LOAD(GET_CHANGED_COMPOSITION_TYPES, changes);
    LOAD(ACCEPT_DISPLAY_CHANGES, accept_changes);
    LOAD(SET_CLIENT_TARGET, target);
    LOAD(PRESENT_DISPLAY, present_display_fn);
    LOAD(GET_RELEASE_FENCES, releases);
    bool connected = false;
    int32_t w, h;
    if (callback(dev, HWC2_CALLBACK_HOTPLUG, &connected, (hwc2_function_pointer_t)hotplug) ||
        !connected || attribute(dev, 0, 0, HWC2_ATTRIBUTE_WIDTH, &w) || w != WIDTH ||
        attribute(dev, 0, 0, HWC2_ATTRIBUTE_HEIGHT, &h) || h != HEIGHT ||
        power(dev, 0, HWC2_POWER_MODE_ON)) return 126;
    hwc2_layer_t base, overlay;
    // Start with a device request for the base. It has no matching overlay
    // backing and must be negotiated to CLIENT by validateDisplay.
    if (create(dev, 0, &base) || create(dev, 0, &overlay) ||
        set_type(dev, 0, base, HWC2_COMPOSITION_DEVICE) ||
        set_type(dev, 0, overlay, HWC2_COMPOSITION_DEVICE) || set_z(dev, 0, overlay, 1) ||
        crop(dev, 0, overlay, (hwc_frect_t){32, 16, 224, 112})) return 127;
    unsigned presents = 0, released = 0;
    ClientHandle targets[POOL_SIZE];
    uint32_t *pixels[SLOT_COUNT];
    bool dma[SLOT_COUNT];
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        unsigned width = i < SLOT_COUNT ? WIDTH : OVERLAY_W;
        unsigned height = i < SLOT_COUNT ? HEIGHT : OVERLAY_H;
        Packet packet;
        int fds[MAX_FDS];
        if (receive_packet(socket, &packet, fds) != 1 ||
            (packet.type != BUFFER && packet.type != SHARED_MEMORY) ||
            packet.info.slot != i || packet.info.width != width || packet.info.height != height ||
            packet.info.format != FORMAT_RGBA8888 || packet.info.stride < width ||
            packet.info.stride > 16384) return 109;
        targets[i] = (ClientHandle){12, 1, 5, fds[0], packet.info};
        if (i >= SLOT_COUNT) continue; // no guest CPU access to GPU targets
        dma[i] = packet.type == BUFFER;
        struct stat st;
        if (!dma[i] && (fstat(fds[0], &st) || !S_ISREG(st.st_mode) ||
                        st.st_size < (off_t)packet.info.stride * height * 4)) return 108;
        pixels[i] = mmap(NULL, packet.info.stride * height * 4, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fds[0], 0);
        if (pixels[i] == MAP_FAILED) return 108;
    }
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        unsigned i = n % SLOT_COUNT;
        if (!draw(&targets[i], pixels[i], n, dma[i])) return 113;
        if (n < 160 && !(n % 2)) {
            unsigned tick = n / 2, j = SLOT_COUNT + tick % SLOT_COUNT;
            int left = 30 + 2 * (int)tick;
            int fence = render_overlay(socket, &targets[j], n, tick);
            if (fence < 0) return 112;
            int rc = frame(dev, 0, overlay, (hwc_rect_t){left, 180, left + 240, 280});
            if (!rc) rc = buffer(dev, 0, overlay, (buffer_handle_t)&targets[j], fence);
            close(fence);
            if (rc) return 118;
        } else if (n == 160 && destroy(dev, 0, overlay)) return 119;
        uint32_t types, requests;
        int rc = validate(dev, 0, &types, &requests);
        if (requests) return 111;
        if (!n) {
            hwc2_layer_t changed;
            int32_t type;
            if (rc != HWC2_ERROR_HAS_CHANGES || types != 1 || changes(dev, 0, &types, &changed, &type) ||
                types != 1 || changed != base || type != HWC2_COMPOSITION_CLIENT || accept_changes(dev, 0))
                return 128;
        } else if (rc || types) return 111;
        if (target(dev, 0, (buffer_handle_t)&targets[i], -1, 0, (hwc_region_t){0})) return 114;
        int present;
        if (present_display_fn(dev, 0, &present)) return 115;
        uint32_t count = 0;
        if (releases(dev, 0, &count, NULL, NULL) || count > 1) return 129;
        if (count) {
            hwc2_layer_t id;
            int release;
            if (releases(dev, 0, &count, &id, &release) || count != 1 || id != overlay ||
                n >= 160 || n % 2 || release < 0 || !wait_and_close(release)) return 130;
            ++released;
        }
        if (!wait_and_close(present)) return 116;
        if (present >= 0) ++presents;
    }
    if (destroy(dev, 0, base) || hwc2_close(dev)) return 131;
#ifdef AC_DYNAMIC_HWC
    dlclose(library);
#endif
    Packet done = {.type = FINISHED, .sequence = FRAME_COUNT,
                   .presents = presents, .overlay_releases = released};
    return send_packet(socket, &done, NULL, 0) ? 0 : 117;
}

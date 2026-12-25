#include "client_target.h"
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

static bool draw(const ClientHandle *h, uint32_t *pixels, unsigned n) {
    struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE};
    if (ioctl(h->fd, DMA_BUF_IOCTL_SYNC, &sync)) return false;
    paint(pixels, h->info.stride, n);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;
    return !ioctl(h->fd, DMA_BUF_IOCTL_SYNC, &sync);
}

int main(int argc, char **argv) {
    if (argc != 2) return 110;
    ClientComposer composer = {.channel = atoi(argv[1]), .backing = -1, .acquire = -1};
    ClientHandle targets[POOL_SIZE];
    uint32_t *pixels[SLOT_COUNT];
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        unsigned width = i < SLOT_COUNT ? WIDTH : OVERLAY_W;
        unsigned height = i < SLOT_COUNT ? HEIGHT : OVERLAY_H;
        Packet packet;
        int fds[MAX_FDS];
        if (receive_packet(composer.channel, &packet, fds) != 1 || packet.type != BUFFER ||
            packet.info.slot != i || packet.info.width != width || packet.info.height != height ||
            packet.info.format != FORMAT_RGBA8888 || packet.info.stride < width ||
            packet.info.stride > 16384) return 109;
        targets[i] = (ClientHandle){12, 1, 5, fds[0], packet.info};
        if (i >= SLOT_COUNT) continue; // no guest CPU access to GPU targets
        pixels[i] = mmap(NULL, packet.info.stride * height * 4, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fds[0], 0);
        if (pixels[i] == MAP_FAILED) return 108;
    }
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        unsigned i = n % SLOT_COUNT;
        if (!draw(&targets[i], pixels[i], n)) return 113;
        if (n < 160 && !(n % 2)) {
            unsigned tick = n / 2, j = SLOT_COUNT + tick % SLOT_COUNT;
            int left = 30 + 2 * (int)tick;
            int fence = render_overlay(composer.channel, &targets[j], n, tick);
            if (fence < 0) return 112;
            int rc = stage_overlay(&composer, &targets[j], fence, (Rect){32, 16, 224, 112},
                                   (Rect){left, 180, left + 240, 280});
            close(fence); // the composer retained its own reference, no CPU wait
            if (rc) return 118;
        } else if (n == 160 && remove_overlay(&composer)) return 119;
        uint32_t types, requests;
        if (validate_display(&composer, 0, &types, &requests) || types || requests) return 111;
        if (set_client_target(&composer, 0, &targets[i], -1, 0, (Region){0})) return 114;
        int present;
        if (present_display(&composer, 0, &present)) return 115;
        if (!wait_and_close(present)) return 116;
        if (present >= 0) ++composer.presents;
    }
    Packet done = {.type = FINISHED, .sequence = composer.sequence,
                   .presents = composer.presents, .releases = composer.releases,
                   .overlay_releases = composer.overlay_releases};
    return send_packet(composer.channel, &done, NULL, 0) ? 0 : 117;
}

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

int main(int argc, char **argv) {
    if (argc != 2) return 110;
    ClientComposer composer = {.channel = atoi(argv[1]), .backing = -1, .acquire = -1};
    ClientHandle targets[SLOT_COUNT];
    uint32_t *pixels[SLOT_COUNT];
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        Packet packet;
        int fds[2];
        if (receive_packet(composer.channel, &packet, fds) != 1 || packet.type != BUFFER ||
            packet.info.slot != i || packet.info.width != WIDTH || packet.info.height != HEIGHT ||
            packet.info.format != FORMAT_RGBA8888 || packet.info.stride < WIDTH ||
            packet.info.stride > 16384) return 109;
        targets[i] = (ClientHandle){12, 1, 5, fds[0], packet.info};
        pixels[i] = mmap(NULL, packet.info.stride * HEIGHT * 4, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fds[0], 0);
        if (pixels[i] == MAP_FAILED) return 108;
    }
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        unsigned i = n % SLOT_COUNT;
        uint32_t types, requests;
        if (validate_display(&composer, 0, &types, &requests) || types || requests) return 111;
        struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE};
        if (ioctl(targets[i].fd, DMA_BUF_IOCTL_SYNC, &sync)) return 112;
        paint(pixels[i], targets[i].info.stride, n);
        sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;
        if (ioctl(targets[i].fd, DMA_BUF_IOCTL_SYNC, &sync)) return 113;
        if (set_client_target(&composer, 0, &targets[i], -1, 0, (Region){0})) return 114;
        int present;
        if (present_display(&composer, 0, &present)) return 115;
        if (!wait_and_close(present)) return 116;
        if (present >= 0) ++composer.presents;
    }
    Packet done = {.type = FINISHED, .sequence = composer.sequence,
                   .presents = composer.presents, .releases = composer.releases};
    return send_packet(composer.channel, &done, NULL, 0) ? 0 : 117;
}

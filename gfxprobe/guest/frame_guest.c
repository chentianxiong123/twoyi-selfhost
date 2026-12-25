#include "frame_protocol.h"
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

// RGBA8888, little endian. A moving disc and eight sequence bits distinguish
// stale slots, flipped images and solid-color fallbacks on the actual display.
static void paint(uint32_t *pixels, size_t stride, unsigned frame) {
    int phase = frame % 180;
    int cx = 38 + 2 * (phase <= 90 ? phase : 180 - phase);
    for (int y = 0; y < SIDE; ++y) {
        for (int x = 0; x < SIDE; ++x) {
            uint32_t color = 0xff302015;
            if (y >= 24 && y < 48 && x % 32 >= 4 && x % 32 < 28)
                color = (frame >> (x / 32)) & 1 ? 0xffd6e344 : 0xff604433;
            if (y >= 124 && y < 132) color = 0xff604433;
            int dx = x - cx, dy = y - 128;
            if (dx * dx + dy * dy < 28 * 28) color = 0xffd6e344;
            if (y >= 208 && y < 224 && x < (int)((frame + 1) * SIDE / FRAME_COUNT))
                color = 0xff529ffa;
            pixels[y * stride + x] = color;
        }
    }
}

int main(int argc, char **argv) {
    if (argc != 2 + SLOT_COUNT * 2) return 110;
    int channel = atoi(argv[1]);
    uint32_t *pixels[SLOT_COUNT];
    size_t stride[SLOT_COUNT];
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        pixels[i] = (uint32_t *)(uintptr_t)strtoull(argv[2 + 2*i], NULL, 0);
        stride[i] = strtoul(argv[3 + 2*i], NULL, 0);
        if (!pixels[i] || stride[i] < SIDE) return 109;
    }
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        FrameGrant grant;
        if (recv(channel, &grant, sizeof(grant), MSG_TRUNC) != sizeof(grant) ||
            grant.sequence != n || grant.slot >= SLOT_COUNT) return 111;
        paint(pixels[grant.slot], stride[grant.slot], n);
        if (send(channel, &grant, sizeof(grant), MSG_NOSIGNAL) != sizeof(grant)) return 112;
    }
    return 0;
}

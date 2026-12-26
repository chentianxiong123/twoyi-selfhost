#define _GNU_SOURCE
#include "frame_protocol.h"
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv) {
    assert(argc == 4);
    bool render = !strcmp(argv[3], "--render");
    bool sf = render || !strcmp(argv[3], "--surfaceflinger");
    unsigned frames = sf ? 1 : !strcmp(argv[3], "--remote") ? FRAME_COUNT : 4;
    int allocator = atoi(argv[1]), composer = atoi(argv[2]);
    RegisteredBuffer pool[POOL_SIZE] = {0};
    const uint32_t *maps[SLOT_COUNT];
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        int fd = memfd_create("hidl-target", MFD_CLOEXEC);
        BufferInfo b = {i, WIDTH, HEIGHT, 512, FORMAT_RGBA8888};
        size_t bytes = b.stride * b.height * 4;
        assert(fd >= 0 && !ftruncate(fd, bytes));
        pool[i].info = b;
        assert(!fstat(fd, &pool[i].identity));
        maps[i] = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
        assert(maps[i] != MAP_FAILED);
        Packet packet = {.type = SHARED_MEMORY, .info = b};
        assert(send_packet(allocator, &packet, &fd, 1));
        close(fd);
    }
    close(allocator);
    if (sf) {
        // RenderEngine can take longer than a normal inter-frame read.
        struct pollfd first = {.fd = composer, .events = POLLIN};
        if (poll(&first, 1, 22000) != 1 || !(first.revents & POLLIN)) {
            fputs("SurfaceFlinger: no HWC submission before timeout or service exit\n", stderr);
            return 1;
        }
    }
    for (unsigned n = 0; n < frames; ++n) {
        Packet p;
        int fds[MAX_FDS];
        int count = receive_packet(composer, &p, fds);
        // SF preallocates both slots. BufferQueue may dequeue either first;
        // bind the first sequence to the actual registered slot, retaining
        // the metadata and inode checks used by the deterministic client.
        if (sf && count > 0 && p.info.slot < SLOT_COUNT) pool[0] = pool[p.info.slot];
        if (count < 0 || !match_frame(&p, fds, count, n, pool, -1) || p.action != KEEP ||
            (!sf && count != 1)) {
            fputs("Missing or invalid HWC submission\n", stderr);
            return 1;
        }
        close(fds[0]);
        if (p.fences && !wait_and_close(fds[1])) return 1;
        // SF's first frame need not contain the HIDL client's test pattern.
        const uint32_t *pixels = maps[p.info.slot];
        if (render) {
            unsigned mismatches = 0;
            for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < p.info.stride; ++x) {
                uint32_t actual = pixels[y * p.info.stride + x];
                uint32_t expected = x >= WIDTH ? 0 : (x >= 100 && x < 164 && y >= 200 && y < 264) ?
                    0xff00ff00 : 0xff0000ff;
                if (actual != expected && !mismatches++)
                    fprintf(stderr, "Scene mismatch at %u,%u: %08x != %08x\n", x,y,actual,expected);
            }
            if (mismatches) { fprintf(stderr, "%u wrong pixels\n", mismatches); return 1; }
        }
        for (unsigned y = 0; !sf && y < HEIGHT; ++y) {
            for (unsigned x = 0; x < WIDTH; ++x)
                assert(pixels[y * p.info.stride + x] == (0xff000000 | (((y << 9) | x) ^ (n * 0x010101u))));
            for (unsigned x = WIDTH; x < p.info.stride; ++x)
                assert(pixels[y * p.info.stride + x] == 0);
        }
        Packet reply = {.type = COMPLETE, .sequence = n, .info.slot = p.info.slot,
                        .fences = PRESENT_FD | (n ? RELEASE_FD : 0)};
        if (sf) {
            // Synchronous completion: eventfd is not an Android sync_file.
            reply.fences = 0;
            assert(send_packet(composer, &reply, NULL, 0));
            continue;
        }
        int out[] = {eventfd(n + 1, EFD_CLOEXEC), eventfd(1, EFD_CLOEXEC)};
        assert(send_packet(composer, &reply, out, n ? 2 : 1));
        close(out[0]); close(out[1]);
    }
    if (sf) {
        if (render) puts("PASS SurfaceFlinger: red background + green image, all pixels and padding on original backing");
        else puts("SurfaceFlinger: received first HWC present on original backing (pixels not checked)");
        return 0;
    }
    printf("PASS host: %u HIDL frames, both original inodes, all RGBA pixels and stride padding\n", frames);
}

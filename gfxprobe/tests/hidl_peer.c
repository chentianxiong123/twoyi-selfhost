#define _GNU_SOURCE
#include "frame_protocol.h"
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char **argv) {
    assert(argc == 7);
    bool render = !strcmp(argv[3], "--render");
    bool boot = !strcmp(argv[3], "--system");
    bool sf = boot || render || !strcmp(argv[3], "--surfaceflinger");
    int step = atoi(argv[5]), submit = atoi(argv[6]);
    unsigned used = 0;
    unsigned frames = sf ? atoi(argv[4]) : !strcmp(argv[3], "--remote") ? FRAME_COUNT : 4;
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
    for (unsigned n = 0; boot || n < frames; ++n) {
        if (boot || (sf && !n)) {
            // Boot may have long idle gaps. system_cpu.py owns its deadline.
            struct pollfd next = {.fd = composer, .events = POLLIN};
            if (poll(&next, 1, boot ? -1 : 22000) != 1 || !(next.revents & POLLIN)) {
                fputs("SurfaceFlinger: no HWC submission before timeout or service exit\n", stderr);
                return 1;
            }
        }
        Packet p;
        int fds[MAX_FDS];
        int count = receive_packet(composer, &p, fds);
        // SF preallocates both slots. BufferQueue may dequeue either first;
        // bind the first sequence to the actual registered slot, retaining
        // the metadata and inode checks used by the deterministic client.
        RegisteredBuffer expected_pool[POOL_SIZE];
        memcpy(expected_pool, pool, sizeof(pool));
        if (sf && count > 0 && p.info.slot < SLOT_COUNT)
            expected_pool[n % SLOT_COUNT] = pool[p.info.slot];
        if (count < 0 || !match_frame(&p, fds, count, n, expected_pool, -1) || p.action != KEEP ||
            (!sf && count != 1)) {
            fputs("Missing or invalid HWC submission\n", stderr);
            return 1;
        }
        close(fds[0]);
        if (p.fences && !wait_and_close(fds[1])) return 1;
        // SF's first frame need not contain the HIDL client's test pattern.
        const uint32_t *pixels = maps[p.info.slot];
        used |= 1u << p.info.slot;
        if (render) {
            unsigned left = 100 + n*37 % 300, top = 200 + n*53 % 500;
            unsigned mismatches = 0;
            uint64_t hash = 14695981039346656037ull;
            for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < p.info.stride; ++x) {
                uint32_t actual = pixels[y * p.info.stride + x];
                uint32_t expected = x >= WIDTH ? 0 : (x >= left && x < left+64 && y >= top && y < top+64) ?
                    0xff00ff00 : 0xff0000ff;
                if (submit >= 0) {
                    // In direct mode the memfd is identity-only. No raster should
                    // have crossed ADB. The phone hashes its actual AHB rows.
                    if (x < WIDTH) hash = (hash ^ expected) * 1099511628211ull;
                    expected = 0;
                }
                if (actual != expected && !mismatches++)
                    fprintf(stderr, "Scene mismatch at %u,%u: %08x != %08x\n", x,y,actual,expected);
            }
            if (mismatches) { fprintf(stderr, "%u wrong pixels at frame %u\n", mismatches, n); return 1; }
            if (submit >= 0) {
                uint32_t request[] = {n, p.info.slot};
                uint64_t actual = 0;
                if (send(submit, request, sizeof(request), MSG_NOSIGNAL) != sizeof(request) ||
                    recv(submit, &actual, sizeof(actual), MSG_TRUNC) != sizeof(actual) || actual != hash) {
                    fprintf(stderr, "Phone AHB mismatch frame=%u slot=%u got=%llx want=%llx\n", n,
                            p.info.slot, (unsigned long long)actual, (unsigned long long)hash);
                    return 1;
                }
            }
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
            if (!boot && n + 1 < frames && write(step, "N", 1) != 1) return 1;
            continue;
        }
        int out[] = {eventfd(n + 1, EFD_CLOEXEC), eventfd(1, EFD_CLOEXEC)};
        assert(send_packet(composer, &reply, out, n ? 2 : 1));
        close(out[0]); close(out[1]);
    }
    if (sf) {
        if (render && frames > 1 && used != 3) { fputs("missing second slot\n", stderr); return 1; }
        if (render) printf("PASS SurfaceFlinger: %u verified presents, slot mask=%#x, %s\n", frames, used,
                           submit >= 0 ? "phone AHB hashes; no raster returned" : "all pixels and padding on original backing");
        else puts("SurfaceFlinger: received first HWC present on original backing (pixels not checked)");
        return 0;
    }
    printf("PASS host: %u HIDL frames, both original inodes, all RGBA pixels and stride padding\n", frames);
}

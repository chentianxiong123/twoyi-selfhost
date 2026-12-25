// Offline transport peer. Runs the APK's actual ARM64 guest under qemu-user.
// memfd/eventfd test sequencing and lifetime only; no physical display or GPU.
#define _GNU_SOURCE
#include "frame_protocol.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static Packet read_message(int channel, int fds[MAX_FDS], int *count, pid_t child) {
    Packet p;
    *count = receive_packet(channel, &p, fds);
    if (*count < 0) {
        int status;
        close(channel);
        if (waitpid(child, &status, 0) == child) fprintf(stderr, "guest status=%#x\n", status);
        exit(1);
    }
    return p;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        close(pair[0]);
        char fd[32];
        snprintf(fd, sizeof(fd), "%d", pair[1]);
        assert(!chdir(argv[1]));
        execlp("qemu-aarch64", "qemu-aarch64", "-L", argv[1], "-E", "LD_LIBRARY_PATH=/system/lib64",
               "-E", "AC_MEMFD_PEER=1", "system/bin/frame_guest", fd, (char *)NULL);
        _exit(200);
    }
    close(pair[1]);
    int channel = pair[0];
    RegisteredBuffer pool[POOL_SIZE];
    const uint32_t *maps[SLOT_COUNT];
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        bool base = i < SLOT_COUNT;
        BufferInfo b = {i, base ? WIDTH : OVERLAY_W, base ? HEIGHT : OVERLAY_H,
                        base ? 768 : OVERLAY_W, FORMAT_RGBA8888};
        int fd = memfd_create("hwc-peer", MFD_CLOEXEC);
        size_t bytes = b.stride * b.height * 4;
        assert(fd >= 0 && !ftruncate(fd, bytes));
        pool[i].info = b;
        assert(!fstat(fd, &pool[i].identity));
        if (base) {
            maps[i] = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
            assert(maps[i] != MAP_FAILED);
        }
        Packet p = {.type = SHARED_MEMORY, .info = b};
        assert(send_packet(channel, &p, &fd, 1));
        close(fd);
    }
    int active = -1, fds[MAX_FDS], count;
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        Packet p = read_message(channel, fds, &count, pid);
        bool update = n < 160 && !(n % 2);
        if (update) {
            assert(p.type == DRAW && !count && p.sequence == n && p.batch.count == 9);
            int acquire = eventfd(n + 1, EFD_CLOEXEC | EFD_NONBLOCK);
            Packet fence = {.type = DRAW_FENCE, .sequence = n, .overlay.slot = p.overlay.slot};
            assert(send_packet(channel, &fence, &acquire, 1));
            close(acquire);
            p = read_message(channel, fds, &count, pid);
        }
        assert(match_frame(&p, fds, count, n, pool, active));
        assert(p.action == (update ? UPDATE : n == 160 ? REMOVE : KEEP));
        assert(p.fences == (update ? 2u : 0u));
        if (update) {
            eventfd_t value;
            assert(!eventfd_read(fds[2], &value) && value == n + 1);
            assert(p.dest.left == (int)n + 30 && p.crop.left == 32);
        }
        for (int i = 0; i < count; ++i) close(fds[i]);
        const uint32_t *row = maps[p.info.slot] + 110 * p.info.stride;
        for (int bit = 0; bit < 8; ++bit)
            assert(row[30 + 60 * bit] == ((n >> bit) & 1 ? 0xffd6e344 : 0xff604433));
        Packet reply = {.type = COMPLETE, .sequence = n, .info.slot = p.info.slot,
                        .action = p.action, .overlay.slot = p.overlay.slot, .fences = PRESENT_FD};
        int out[3], k = 0;
        out[k++] = eventfd(1, EFD_CLOEXEC);
        if (n) { reply.fences |= RELEASE_FD; out[k++] = eventfd(1, EFD_CLOEXEC); }
        if (active >= 0 && (update || p.action == REMOVE)) {
            reply.fences |= OVERLAY_RELEASE_FD;
            out[k++] = eventfd(1, EFD_CLOEXEC);
        }
        if (update) active = p.overlay.slot;
        if (p.action == REMOVE) active = -1;
        assert(send_packet(channel, &reply, out, k));
        while (k) close(out[--k]);
    }
    Packet closed = read_message(channel, fds, &count, pid);
    assert(!count && closed.type == COMPOSER_CLOSED && closed.sequence == FRAME_COUNT &&
           closed.direct_frames == FRAME_COUNT && closed.releases == FRAME_COUNT - 1 && closed.overlay_releases == 1);
    Packet done = read_message(channel, fds, &count, pid);
    assert(!count && done.type == FINISHED && done.sequence == FRAME_COUNT &&
           done.presents == FRAME_COUNT && done.overlay_releases == 79);
    close(channel);
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    puts("PASS ARM64 HWC2: gralloc, 180 direct frames, 80 overlay updates, 79 release FDs + 1 retired");
}

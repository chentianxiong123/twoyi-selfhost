// Linux transport test only: eventfds stand in for waits, not Android sync files.
#define _GNU_SOURCE
#include "client_target.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static void server(int socket) {
    for (unsigned n = 0; n < 3; ++n) {
        Packet request;
        int fd[MAX_FDS];
        assert(receive_packet(socket, &request, fd) == 2);
        assert(request.type == PRESENT && request.sequence == n);
        // Both originals were closed by the producer before it called present.
        eventfd_t value;
        assert(!eventfd_read(fd[0], &value) && value == 19);
        assert(!eventfd_read(fd[1], &value) && value == 23);
        close(fd[0]); close(fd[1]);
        Packet reply = {.type = COMPLETE, .sequence = n, .info.slot = request.info.slot,
                        .fences = PRESENT_FD | RELEASE_FD};
        if (n == 2) ++reply.sequence; // stale or reordered completion
        int out[] = {eventfd(29, EFD_CLOEXEC), eventfd(31, EFD_CLOEXEC)};
        assert(send_packet(socket, &reply, out, 2));
        close(out[0]); close(out[1]);
    }
}

static void check_batch(void) {
    RegisteredBuffer pool[POOL_SIZE] = {0};
    int base = memfd_create("base", MFD_CLOEXEC), layer = memfd_create("layer", MFD_CLOEXEC);
    assert(!fstat(base, &pool[0].identity) && !fstat(layer, &pool[2].identity));
    pool[0].info = (BufferInfo){0, WIDTH, HEIGHT, 768, 1};
    pool[2].info = (BufferInfo){2, OVERLAY_W, OVERLAY_H, 256, 1};
    Packet p = {.type = PRESENT, .action = UPDATE, .info = pool[0].info, .overlay = pool[2].info,
                .crop = {32, 16, 224, 112}, .dest = {100, 180, 340, 280}};
    int rights[] = {base, layer};
    assert(match_frame(&p, rights, 2, 0, pool, -1));
    assert(!match_frame(&p, rights, 1, 0, pool, -1));
    assert(!match_frame(&p, rights, 2, 0, pool, 2)); // still scanned out
    rights[1] = base;
    assert(!match_frame(&p, rights, 2, 0, pool, -1)); // right metadata, wrong inode
    rights[1] = layer;
    p.crop.right = OVERLAY_W + 1;
    assert(!match_frame(&p, rights, 2, 0, pool, -1));
    p.action = KEEP;
    assert(match_frame(&p, rights, 1, 0, pool, 2));
    assert(!match_frame(&p, rights, 2, 0, pool, 2));
    p.action = REMOVE;
    assert(!match_frame(&p, rights, 1, 0, pool, -1));
    assert(match_frame(&p, rights, 1, 0, pool, 2));
    close(base); close(layer);
    puts("PASS independent overlay, inode mismatch, active slot, crop bounds, FD count, removal");
}

int main(void) {
    check_batch();
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) { close(pair[0]); server(pair[1]); _exit(0); }
    close(pair[1]);
    ClientComposer c = {.channel = pair[0], .backing = -1, .acquire = -1};
    int present, release;
    assert(present_display(&c, 0, &present, &release) == 7);
    for (unsigned n = 0; n < 3; ++n) {
        uint32_t types, requests;
        assert(!validate_display(&c, 0, &types, &requests));
        ClientHandle h = {12, 1, 5, eventfd(19, EFD_CLOEXEC), {n % 2, WIDTH, HEIGHT, 768, 1}};
        int acquire = eventfd(23, EFD_CLOEXEC);
        assert(!set_client_target(&c, 0, &h, acquire, 0, (Region){0}));
        close(h.fd); close(acquire);
        int result = present_display(&c, 0, &present, &release);
        if (n == 2) { assert(result && c.sequence == 2 && c.releases == 2); break; }
        assert(!result && (fcntl(present, F_GETFD) & FD_CLOEXEC));
        eventfd_t value;
        assert(!eventfd_read(present, &value) && value == 29);
        close(present);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    puts("PASS caller FD lifetime, distinct present/release, no validate, stale completion");
}

// Linux transport test only: eventfds stand in for waits, not Android sync files.
#define _GNU_SOURCE
#include "client_target.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static void server(int socket) {
    for (unsigned n = 0; n < 3; ++n) {
        Packet request;
        int fd[2];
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

int main(void) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) { close(pair[0]); server(pair[1]); _exit(0); }
    close(pair[1]);
    ClientComposer c = {.channel = pair[0], .backing = -1, .acquire = -1};
    int present;
    assert(present_display(&c, 0, &present) == 7);
    for (unsigned n = 0; n < 3; ++n) {
        uint32_t types, requests;
        assert(!validate_display(&c, 0, &types, &requests));
        ClientHandle h = {12, 1, 5, eventfd(19, EFD_CLOEXEC), {n % 2, WIDTH, HEIGHT, 768, 1}};
        int acquire = eventfd(23, EFD_CLOEXEC);
        assert(!set_client_target(&c, 0, &h, acquire, 0, (Region){0}));
        close(h.fd); close(acquire);
        int result = present_display(&c, 0, &present);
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

#define _GNU_SOURCE
#include "client_target.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

enum { BAD_DISPLAY = 2, BAD_PARAMETER = 4, NO_RESOURCES = 6, NOT_VALIDATED = 7, UNSUPPORTED = 8 };

bool wait_and_close(int fd) {
    if (fd < 0) return true;
    struct pollfd pollfd = {.fd = fd, .events = POLLIN};
    int rc = TEMP_FAILURE_RETRY(poll(&pollfd, 1, 2000));
    close(fd);
    return rc == 1 && pollfd.revents == POLLIN;
}

int32_t validate_display(ClientComposer *c, uint64_t display, uint32_t *types, uint32_t *requests) {
    if (display) return BAD_DISPLAY;
    if (!types || !requests) return BAD_PARAMETER;
    *types = *requests = 0;
    c->validated = true;
    return 0;
}

static void clear_target(ClientComposer *c) {
    if (c->backing >= 0) close(c->backing);
    if (c->acquire >= 0) close(c->acquire);
    c->backing = c->acquire = -1;
}

int32_t set_client_target(ClientComposer *c, uint64_t display, const ClientHandle *h,
                          int acquire, int32_t dataspace, Region damage) {
    if (display) return BAD_DISPLAY;
    if (!h) { clear_target(c); return 0; }
    if (dataspace || damage.count) return UNSUPPORTED;
    if (h->version != 12 || h->num_fds != 1 || h->num_ints != 5 || h->fd < 0 ||
        h->info.slot >= SLOT_COUNT || h->info.width != WIDTH || h->info.height != HEIGHT ||
        h->info.stride < WIDTH || h->info.format != FORMAT_RGBA8888 || acquire < -1)
        return BAD_PARAMETER;
    // HWC2 callers may close their descriptors immediately after setClientTarget.
    int backing = fcntl(h->fd, F_DUPFD_CLOEXEC, 0);
    if (backing < 0) return NO_RESOURCES;
    int fence = acquire < 0 ? -1 : fcntl(acquire, F_DUPFD_CLOEXEC, 0);
    if (acquire >= 0 && fence < 0) { close(backing); return NO_RESOURCES; }
    clear_target(c);
    c->backing = backing;
    c->acquire = fence;
    c->target = h->info;
    return 0;
}

int32_t present_display(ClientComposer *c, uint64_t display, int *out_fence) {
    if (display) return BAD_DISPLAY;
    if (!c->validated) return NOT_VALIDATED;
    if (!out_fence || c->backing < 0) return BAD_PARAMETER;
    c->validated = false;
    Packet request = {.type = PRESENT, .sequence = c->sequence, .info = c->target};
    int fds[2] = {c->backing, c->acquire};
    bool sent = send_packet(c->channel, &request, fds, c->acquire < 0 ? 1 : 2);
    clear_target(c);
    if (!sent) return NO_RESOURCES;
    Packet reply;
    int count = receive_packet(c->channel, &reply, fds);
    if (count < 0) return NO_RESOURCES;
    if (reply.type != COMPLETE || reply.sequence != c->sequence || reply.info.slot != c->target.slot ||
        reply.fences > (PRESENT_FD | RELEASE_FD) || count != __builtin_popcount(reply.fences)) {
        for (int i = 0; i < count; ++i) close(fds[i]);
        return NO_RESOURCES;
    }
    // With two strictly alternating slots, the previous target is the next
    // writable one. Its release fence is distinct from this frame's present fd.
    if (reply.fences & RELEASE_FD) {
        if (!wait_and_close(fds[count-1])) {
            if (reply.fences & PRESENT_FD) close(fds[0]);
            return NO_RESOURCES;
        }
        ++c->releases;
    }
    *out_fence = (reply.fences & PRESENT_FD) ? fds[0] : -1;
    ++c->sequence;
    return 0;
}

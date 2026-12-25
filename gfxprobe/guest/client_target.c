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

static int retain(const ClientHandle *h, int acquire, unsigned start, unsigned width,
                  unsigned height, int *fd, int *sync) {
    if (h->version != 12 || h->num_fds != 1 || h->num_ints != 5 || h->fd < 0 ||
        h->info.slot - start >= SLOT_COUNT || h->info.width != width || h->info.height != height ||
        h->info.stride < width || h->info.format != FORMAT_RGBA8888 || acquire < -1)
        return BAD_PARAMETER;
    // HWC2 callers may close their descriptors immediately after setClientTarget.
    int backing = fcntl(h->fd, F_DUPFD_CLOEXEC, 0);
    if (backing < 0) return NO_RESOURCES;
    int fence = acquire < 0 ? -1 : fcntl(acquire, F_DUPFD_CLOEXEC, 0);
    if (acquire >= 0 && fence < 0) { close(backing); return NO_RESOURCES; }
    *fd = backing;
    *sync = fence;
    return 0;
}

int32_t stage_overlay(ClientComposer *c, const ClientHandle *h, int acquire, Rect crop, Rect dest) {
    if (!h || c->action != KEEP || !fits(crop, OVERLAY_W, OVERLAY_H) || !fits(dest, WIDTH, HEIGHT) ||
        (c->visible && h->info.slot == c->overlay.slot)) return BAD_PARAMETER;
    int rc = retain(h, acquire, SLOT_COUNT, OVERLAY_W, OVERLAY_H, &c->overlay_fd, &c->overlay_acquire);
    if (rc) return rc;
    c->overlay = h->info;
    c->crop = crop;
    c->dest = dest;
    c->action = UPDATE;
    c->validated = false;
    return 0;
}

int32_t remove_overlay(ClientComposer *c) {
    if (!c->visible || c->action != KEEP) return BAD_PARAMETER;
    c->action = REMOVE;
    c->validated = false;
    return 0;
}

int32_t set_client_target(ClientComposer *c, uint64_t display, const ClientHandle *h,
                          int acquire, int32_t dataspace, Region damage) {
    if (display) return BAD_DISPLAY;
    if (!h) { clear_target(c); return 0; }
    if (dataspace || damage.count) return UNSUPPORTED;
    int backing, fence;
    int rc = retain(h, acquire, 0, WIDTH, HEIGHT, &backing, &fence);
    if (rc) return rc;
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
    Packet request = {.type = PRESENT, .sequence = c->sequence, .info = c->target,
                      .action = c->action, .overlay = c->overlay, .crop = c->crop, .dest = c->dest};
    int fds[MAX_FDS] = {c->backing};
    unsigned n = 1;
    if (c->action == UPDATE) fds[n++] = c->overlay_fd;
    if (c->acquire >= 0) { request.fences |= 1; fds[n++] = c->acquire; }
    if (c->action == UPDATE && c->overlay_acquire >= 0) {
        request.fences |= 2;
        fds[n++] = c->overlay_acquire;
    }
    bool sent = send_packet(c->channel, &request, fds, n);
    if (c->action == UPDATE) {
        close(c->overlay_fd);
        if (c->overlay_acquire >= 0) close(c->overlay_acquire);
    }
    c->action = KEEP;
    clear_target(c);
    if (!sent) return NO_RESOURCES;
    Packet reply;
    int count = receive_packet(c->channel, &reply, fds);
    if (count < 0) return NO_RESOURCES;
    unsigned allowed = PRESENT_FD | RELEASE_FD;
    if (request.action != KEEP && c->visible) allowed |= OVERLAY_RELEASE_FD;
    if (reply.type != COMPLETE || reply.sequence != c->sequence || reply.info.slot != c->target.slot ||
        reply.action != request.action || reply.overlay.slot != request.overlay.slot ||
        (reply.fences & ~allowed) || count != __builtin_popcount(reply.fences)) {
        for (int i = 0; i < count; ++i) close(fds[i]);
        return NO_RESOURCES;
    }
    // A retained overlay must never receive a release just because the base changed.
    int present = (reply.fences & PRESENT_FD) ? fds[0] : -1;
    int next = present >= 0;
    bool ok = true;
    if (reply.fences & RELEASE_FD) {
        ok = wait_and_close(fds[next++]);
        if (ok) ++c->releases;
    }
    if (reply.fences & OVERLAY_RELEASE_FD) {
        if (wait_and_close(fds[next])) ++c->overlay_releases;
        else ok = false;
    }
    if (!ok) { if (present >= 0) close(present); return NO_RESOURCES; }
    if (request.action != KEEP) c->visible = request.action == UPDATE;
    *out_fence = present;
    ++c->sequence;
    return 0;
}

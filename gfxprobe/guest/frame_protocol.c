#define _GNU_SOURCE
#include "frame_protocol.h"
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

bool send_rights(int socket, const void *data, size_t length, const int *fds, unsigned count) {
    if (!data || !length || count > MAX_FDS || (count && !fds)) return false;
    struct iovec vec = {(void *)data, length};
    struct msghdr msg = {.msg_iov = &vec, .msg_iovlen = 1};
    _Alignas(struct cmsghdr) char control[CMSG_SPACE(MAX_FDS * sizeof(int))] = {0};
    if (count) {
        msg.msg_control = control;
        msg.msg_controllen = CMSG_SPACE(count * sizeof(int));
        struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(count * sizeof(int));
        memcpy(CMSG_DATA(cm), fds, count * sizeof(int));
    }
    return TEMP_FAILURE_RETRY(sendmsg(socket, &msg, MSG_NOSIGNAL)) == (ssize_t)length;
}

bool send_packet(int socket, const Packet *p, const int *fds, unsigned count) {
    return send_rights(socket, p, sizeof(*p), fds, count);
}

int receive_message(int socket, void *data, size_t capacity, size_t *length, int *fds, unsigned limit) {
    struct pollfd pfd = {.fd = socket, .events = POLLIN};
    int rc = TEMP_FAILURE_RETRY(poll(&pfd, 1, 5000));
    if (rc == 0) errno = ETIMEDOUT;
    if (rc <= 0) return -1;
    struct iovec vec = {data, capacity};
    _Alignas(struct cmsghdr) char control[CMSG_SPACE(16 * sizeof(int))];
    struct msghdr msg = {.msg_iov = &vec, .msg_iovlen = 1,
                          .msg_control = control, .msg_controllen = sizeof(control)};
    ssize_t n = TEMP_FAILURE_RETRY(recvmsg(socket, &msg, MSG_CMSG_CLOEXEC));
    if (n < 0) return -1;
    *length = (size_t)n;
    bool valid = n > 0 &&
                 !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC));
    unsigned count = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) {
            valid = false;
            continue;
        }
        int *received = (int *)CMSG_DATA(c);
        size_t nfds = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < nfds; ++i) {
            if (count < limit) fds[count++] = received[i];
            else { close(received[i]); valid = false; }
        }
    }
    if (valid) return (int)count;
    while (count) close(fds[--count]);
    errno = n ? EPROTO : EPIPE;
    return -1;
}

int receive_rights(int socket, void *data, size_t capacity, size_t required, int *fds, unsigned limit) {
    size_t length;
    int count = receive_message(socket, data, capacity, &length, fds, limit);
    if (count < 0 || !required || length == required) return count;
    while (count) close(fds[--count]);
    errno = EPROTO;
    return -1;
}

int receive_packet(int socket, Packet *p, int fds[MAX_FDS]) {
    return receive_rights(socket, p, sizeof(*p), sizeof(*p), fds, MAX_FDS);
}

bool fits(Rect r, int width, int height) {
    return r.left >= 0 && r.top >= 0 && r.right <= width && r.bottom <= height &&
           r.left < r.right && r.top < r.bottom;
}

bool matches_buffer(const RegisteredBuffer *slot, const BufferInfo *info, int fd) {
    struct stat st;
    return !memcmp(info, &slot->info, sizeof(*info)) && !fstat(fd, &st) &&
           st.st_dev == slot->identity.st_dev && st.st_ino == slot->identity.st_ino;
}

bool match_frame(const Packet *p, const int *fds, int count, unsigned sequence,
                 const RegisteredBuffer pool[POOL_SIZE], int current_overlay) {
    if (p->type != PRESENT || p->sequence != sequence || p->action > MOVE ||
        p->fences > (p->action == UPDATE ? 3u : 1u) ||
        count != 1 + (p->action == UPDATE) + __builtin_popcount(p->fences) ||
        !matches_buffer(&pool[sequence % SLOT_COUNT], &p->info, fds[0])) return false;
    if (p->action == KEEP) return true;
    if (p->action == REMOVE)
        return current_overlay >= 0 && p->overlay.slot == (unsigned)current_overlay;
    if (p->action == MOVE)
        return current_overlay >= 0 && p->overlay.slot == (unsigned)current_overlay &&
               fits(p->crop, OVERLAY_W, OVERLAY_H) && fits(p->dest, WIDTH, HEIGHT);
    unsigned id = p->overlay.slot;
    return id >= SLOT_COUNT && id < POOL_SIZE && (int)id != current_overlay &&
           fits(p->crop, OVERLAY_W, OVERLAY_H) && fits(p->dest, WIDTH, HEIGHT) &&
           matches_buffer(&pool[id], &p->overlay, fds[1]);
}

bool wait_and_close(int fd) {
    if (fd < 0) return true;
    struct pollfd pollfd = {.fd = fd, .events = POLLIN};
    int rc = TEMP_FAILURE_RETRY(poll(&pollfd, 1, 2000));
    close(fd);
    return rc == 1 && pollfd.revents == POLLIN;
}

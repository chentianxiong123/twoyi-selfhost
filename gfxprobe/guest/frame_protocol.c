#define _GNU_SOURCE
#include "frame_protocol.h"
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

bool send_packet(int socket, const Packet *p, const int *fds, unsigned count) {
    if (count > 2) return false;
    struct iovec vec = {(void *)p, sizeof(*p)};
    struct msghdr msg = {.msg_iov = &vec, .msg_iovlen = 1};
    _Alignas(struct cmsghdr) char control[CMSG_SPACE(2 * sizeof(int))] = {0};
    if (count) {
        msg.msg_control = control;
        msg.msg_controllen = CMSG_SPACE(count * sizeof(int));
        struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(count * sizeof(int));
        memcpy(CMSG_DATA(cm), fds, count * sizeof(int));
    }
    return TEMP_FAILURE_RETRY(sendmsg(socket, &msg, MSG_NOSIGNAL)) == sizeof(*p);
}

int receive_rights(int socket, void *data, size_t capacity, size_t required, int *fds, unsigned limit) {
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
    bool valid = n > 0 && (!required || (size_t)n == required) &&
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

int receive_packet(int socket, Packet *p, int fds[2]) {
    return receive_rights(socket, p, sizeof(*p), sizeof(*p), fds, 2);
}

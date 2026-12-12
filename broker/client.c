#define _GNU_SOURCE
#include "client.h"
#include "protocol.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int send_packet(int fd, uint16_t type, uint64_t id, int32_t status,
                       const void *payload, uint32_t len) {
    if (len > sizeof(struct gb_txn_prefix) + GB_MAX_PAYLOAD) { errno = EMSGSIZE; return -1; }
    struct gb_header h = {GB_MAGIC, GB_VERSION, type, len, status, id};
    struct iovec iov[2] = {{&h, sizeof(h)}, {(void *)payload, len}};
    struct msghdr msg = {.msg_iov = iov, .msg_iovlen = len ? 2u : 1u};
    ssize_t n;
    do { n = sendmsg(fd, &msg, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
    if (n < 0) return -1;
    if ((size_t)n != sizeof(h) + len) { errno = EIO; return -1; }
    return 0;
}

static int receive(int fd, struct gb_header *h, void *payload, uint32_t cap) {
    union { struct cmsghdr align; char bytes[CMSG_SPACE(sizeof(int))]; } control;
    unsigned char header_bytes[sizeof(*h)];
    struct iovec iov[2] = {{header_bytes, sizeof(header_bytes)}, {payload, cap}};
    struct msghdr msg = {.msg_iov = iov, .msg_iovlen = 2,
                         .msg_control = control.bytes, .msg_controllen = sizeof(control.bytes)};
    ssize_t n;
    do { n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC); } while (n < 0 && errno == EINTR);
    if (n <= 0) { if (n == 0) errno = ECONNRESET; return -1; }
    if ((msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || (size_t)n < sizeof(*h)) { errno = EPROTO; return -1; }
    memcpy(h, header_bytes, sizeof(*h));
    if (h->magic != GB_MAGIC || h->version != GB_VERSION ||
        h->payload_len > cap || (size_t)n != sizeof(*h) + h->payload_len) { errno = EPROTO; return -1; }
    if (msg.msg_controllen) {
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        for (; c; c = CMSG_NXTHDR(&msg, c)) {
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
                int *fds = (int *)CMSG_DATA(c);
                size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                for (size_t i = 0; i < count; ++i) close(fds[i]);
            }
        }
        errno = EPROTO;
        return -1;
    }
    return 0;
}

int gb_connect(const char *path) {
    if (!path || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) { errno = ENAMETOOLONG; return -1; }
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    memcpy(addr.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { int e = errno; close(fd); errno = e; return -1; }
    return fd;
}

static int receive_expected(int fd, uint16_t type, uint64_t id, void *payload, uint32_t cap, uint32_t *len) {
    struct gb_header h;
    if (receive(fd, &h, payload, cap) < 0) return -1;
    if (h.request_id != id) { errno = EPROTO; return -1; }
    if (h.type == GB_ERROR) { errno = h.status ? h.status : EIO; return -1; }
    if (h.type != type || h.status != 0) { errno = EPROTO; return -1; }
    if (len) *len = h.payload_len;
    return 0;
}

static uint64_t next_id(void) {
    static uint64_t id = 1;
    return id++;
}

int gb_register(int fd, const char *name) {
    size_t len = name ? strlen(name) : 0;
    if (!len || len > GB_MAX_NAME) { errno = EINVAL; return -1; }
    uint64_t id = next_id();
    if (send_packet(fd, GB_REGISTER, id, 0, name, (uint32_t)len) < 0) return -1;
    return receive_expected(fd, GB_REGISTERED, id, NULL, 0, NULL);
}

int gb_lookup(int fd, const char *name, int32_t *handle) {
    size_t len = name ? strlen(name) : 0;
    if (!len || len > GB_MAX_NAME || !handle) { errno = EINVAL; return -1; }
    uint64_t id = next_id();
    struct gb_header h;
    if (send_packet(fd, GB_LOOKUP, id, 0, name, (uint32_t)len) < 0 ||
        receive(fd, &h, handle, sizeof(*handle)) < 0) return -1;
    if (h.request_id != id) { errno = EPROTO; return -1; }
    if (h.type == GB_ERROR) { errno = h.status ? h.status : EIO; return -1; }
    if (h.type != GB_HANDLE || h.payload_len != sizeof(*handle) || h.status) { errno = EPROTO; return -1; }
    return 0;
}

int gb_call(int fd, int32_t handle, const void *data, uint32_t len,
            void *reply, uint32_t cap, uint32_t *reply_len) {
    if ((!data && len) || len > GB_MAX_PAYLOAD || (!reply && cap)) { errno = EINVAL; return -1; }
    unsigned char *packet = malloc(sizeof(struct gb_call_prefix) + len);
    if (!packet) return -1;
    struct gb_call_prefix prefix = {handle, len};
    memcpy(packet, &prefix, sizeof(prefix));
    if (len) memcpy(packet + sizeof(prefix), data, len);
    uint64_t id = next_id();
    int sent = send_packet(fd, GB_CALL, id, 0, packet, (uint32_t)(sizeof(prefix) + len));
    free(packet);
    if (sent < 0) return -1;
    return receive_expected(fd, GB_CALL_RESULT, id, reply, cap, reply_len);
}

int gb_serve_once(int fd, int (*handler)(const void *, uint32_t, void *, uint32_t, uint32_t *),
                  void *reply, uint32_t cap) {
    unsigned char *packet = malloc(sizeof(struct gb_txn_prefix) + GB_MAX_PAYLOAD);
    unsigned char *out = malloc(cap ? cap : 1);
    if (!packet || !out) { free(packet); free(out); return -1; }
    struct gb_header h;
    if (receive(fd, &h, packet, sizeof(struct gb_txn_prefix) + GB_MAX_PAYLOAD) < 0) goto fail;
    if (h.type != GB_TXN || h.payload_len < sizeof(struct gb_txn_prefix)) { errno = EPROTO; goto fail; }
    struct gb_txn_prefix prefix;
    memcpy(&prefix, packet, sizeof(prefix));
    if (prefix.data_len > GB_MAX_PAYLOAD || h.payload_len != sizeof(prefix) + prefix.data_len) { errno = EPROTO; goto fail; }
    uint32_t out_len = 0;
    int status = handler(packet + sizeof(prefix), prefix.data_len, out, cap, &out_len);
    if (status < 0) { status = errno ? errno : EIO; out_len = 0; }
    if (out_len > cap) { status = EMSGSIZE; out_len = 0; }
    struct gb_header response = {GB_MAGIC, GB_VERSION, GB_REPLY, out_len, status, h.request_id};
    struct iovec iov[2] = {{&response, sizeof(response)}, {out, out_len}};
    struct msghdr msg = {.msg_iov = iov, .msg_iovlen = out_len ? 2u : 1u};
    ssize_t n;
    do { n = sendmsg(fd, &msg, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
    if (n < 0 || (size_t)n != sizeof(response) + out_len) { if (n >= 0) errno = EIO; goto fail; }
    if (reply && out_len <= cap) memcpy(reply, out, out_len);
    free(packet); free(out); return 0;
fail:
    free(packet); free(out); return -1;
}

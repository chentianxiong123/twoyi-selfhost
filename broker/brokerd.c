#define _GNU_SOURCE
#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define MAX_PEERS 128
#define MAX_PENDING 512
#define PACKET_CAP (sizeof(struct gb_header) + sizeof(struct gb_call_prefix) + GB_MAX_PAYLOAD)

struct peer { int active, fd; pid_t pid; uid_t uid; int32_t handle; char name[GB_MAX_NAME + 1]; };
struct pending_call { int active, caller_fd, service_fd; uint64_t call_id, caller_request_id; };

static struct peer peers[MAX_PEERS];
static struct pending_call calls[MAX_PENDING];
static uint64_t next_call_id = 1;
static int listener = -1;
static char socket_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
static volatile sig_atomic_t stopping;

static void on_signal(int sig) { (void)sig; stopping = 1; }

static int send_packet(int fd, uint16_t type, uint64_t id, int32_t status,
                       const void *payload, uint32_t len) {
    if (len > sizeof(struct gb_call_prefix) + GB_MAX_PAYLOAD) { errno = EMSGSIZE; return -1; }
    struct gb_header h = {GB_MAGIC, GB_VERSION, type, len, status, id};
    struct iovec iov[2] = {{&h, sizeof(h)}, {(void *)payload, len}};
    struct msghdr msg = {.msg_iov = iov, .msg_iovlen = len ? 2u : 1u};
    ssize_t n;
    do { n = sendmsg(fd, &msg, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
    if (n < 0) return -1;
    if ((size_t)n != sizeof(h) + len) { errno = EIO; return -1; }
    return 0;
}

static int recv_packet(int fd, struct gb_header *h, unsigned char *payload, uint32_t cap) {
    unsigned char hb[sizeof(*h)];
    struct iovec iov[2] = {{hb, sizeof(hb)}, {payload, cap}};
    struct msghdr msg = {.msg_iov = iov, .msg_iovlen = 2};
    ssize_t n;
    do { n = recvmsg(fd, &msg, 0); } while (n < 0 && errno == EINTR);
    if (n <= 0) { if (n == 0) errno = ECONNRESET; return -1; }
    if ((msg.msg_flags & MSG_TRUNC) || (size_t)n < sizeof(*h)) { errno = EPROTO; return -1; }
    memcpy(h, hb, sizeof(*h));
    if (h->magic != GB_MAGIC || h->version != GB_VERSION || h->payload_len > cap ||
        (size_t)n != sizeof(*h) + h->payload_len) { errno = EPROTO; return -1; }
    return 0;
}

static int send_error(int fd, uint64_t id, int error) {
    return send_packet(fd, GB_ERROR, id, error ? error : EIO, NULL, 0);
}

static int peer_index(int fd) {
    for (int i = 0; i < MAX_PEERS; ++i) if (peers[i].active && peers[i].fd == fd) return i;
    return -1;
}

static void drop_call(int i) { calls[i].active = 0; }

static void close_peer(int fd) {
    int pi = peer_index(fd);
    if (pi < 0) return;
    struct peer old = peers[pi];
    fprintf(stderr, "disconnect pid=%ld uid=%ld handle=%d name=%s\n", (long)old.pid,
            (long)old.uid, old.handle, old.name[0] ? old.name : "-");
    close(fd);
    peers[pi].active = 0;
    for (int i = 0; i < MAX_PENDING; ++i) {
        if (!calls[i].active) continue;
        if (calls[i].caller_fd == fd) drop_call(i);
        else if (calls[i].service_fd == fd) {
            (void)send_error(calls[i].caller_fd, calls[i].caller_request_id, EPIPE);
            drop_call(i);
        }
    }
}

static int valid_service_name(const unsigned char *s, uint32_t n) {
    if (!n || n > GB_MAX_NAME) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        unsigned char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return 0;
    }
    return 1;
}

static int find_service_name(const unsigned char *name, uint32_t len) {
    for (int i = 0; i < MAX_PEERS; ++i)
        if (peers[i].active && peers[i].handle && strlen(peers[i].name) == len &&
            memcmp(peers[i].name, name, len) == 0) return i;
    return -1;
}

static int find_service_handle(int32_t handle) {
    for (int i = 0; i < MAX_PEERS; ++i)
        if (peers[i].active && peers[i].handle == handle && handle) return i;
    return -1;
}

static int handle_packet(int fd, const struct gb_header *h, const unsigned char *p) {
    int pi = peer_index(fd);
    if (pi < 0) return -1;
    struct peer *peer = &peers[pi];
    switch (h->type) {
    case GB_REGISTER: {
        if (peer->handle || !valid_service_name(p, h->payload_len)) return send_error(fd, h->request_id, EINVAL);
        if (find_service_name(p, h->payload_len) >= 0) return send_error(fd, h->request_id, EEXIST);
        memcpy(peer->name, p, h->payload_len);
        peer->name[h->payload_len] = 0;
        peer->handle = pi + 1;
        fprintf(stderr, "register service=%s handle=%d pid=%ld uid=%ld\n", peer->name,
                peer->handle, (long)peer->pid, (long)peer->uid);
        return send_packet(fd, GB_REGISTERED, h->request_id, 0, NULL, 0);
    }
    case GB_LOOKUP: {
        if (!valid_service_name(p, h->payload_len)) return send_error(fd, h->request_id, EINVAL);
        int si = find_service_name(p, h->payload_len);
        if (si < 0) return send_error(fd, h->request_id, ENOENT);
        int32_t handle = peers[si].handle;
        return send_packet(fd, GB_HANDLE, h->request_id, 0, &handle, sizeof(handle));
    }
    case GB_CALL: {
        if (h->payload_len < sizeof(struct gb_call_prefix)) return send_error(fd, h->request_id, EINVAL);
        struct gb_call_prefix prefix;
        memcpy(&prefix, p, sizeof(prefix));
        if (prefix.data_len > GB_MAX_PAYLOAD || h->payload_len != sizeof(prefix) + prefix.data_len)
            return send_error(fd, h->request_id, EMSGSIZE);
        int si = find_service_handle(prefix.handle);
        if (si < 0) return send_error(fd, h->request_id, ENOENT);
        int ci = -1;
        for (int i = 0; i < MAX_PENDING; ++i) if (!calls[i].active) { ci = i; break; }
        if (ci < 0) return send_error(fd, h->request_id, EBUSY);
        uint64_t call_id = next_call_id++;
        struct gb_txn_prefix txn = {peer->pid, (uint32_t)peer->uid, prefix.data_len};
        unsigned char *body = malloc(sizeof(txn) + prefix.data_len);
        if (!body) return send_error(fd, h->request_id, ENOMEM);
        memcpy(body, &txn, sizeof(txn));
        if (prefix.data_len) memcpy(body + sizeof(txn), p + sizeof(prefix), prefix.data_len);
        int sent = send_packet(peers[si].fd, GB_TXN, call_id, 0, body,
                               (uint32_t)(sizeof(txn) + prefix.data_len));
        free(body);
        if (sent < 0) return send_error(fd, h->request_id, EPIPE);
        calls[ci] = (struct pending_call){1, fd, peers[si].fd, call_id, h->request_id};
        fprintf(stderr, "call id=%llu from=%ld to=%s bytes=%u\n", (unsigned long long)call_id,
                (long)peer->pid, peers[si].name, prefix.data_len);
        return 0;
    }
    case GB_REPLY: {
        int ci = -1;
        for (int i = 0; i < MAX_PENDING; ++i)
            if (calls[i].active && calls[i].call_id == h->request_id && calls[i].service_fd == fd) { ci = i; break; }
        if (ci < 0) return send_error(fd, h->request_id, ENOENT);
        int sent;
        if (h->status) sent = send_error(calls[ci].caller_fd, calls[ci].caller_request_id, h->status);
        else sent = send_packet(calls[ci].caller_fd, GB_CALL_RESULT, calls[ci].caller_request_id, 0, p, h->payload_len);
        drop_call(ci);
        return sent;
    }
    default:
        return send_error(fd, h->request_id, EOPNOTSUPP);
    }
}

static void accept_peers(void) {
    for (;;) {
        int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) { if (errno == EINTR) continue; if (errno == EAGAIN || errno == EWOULDBLOCK) return; perror("accept4"); return; }
        int slot = -1;
        for (int i = 0; i < MAX_PEERS; ++i) if (!peers[i].active) { slot = i; break; }
        if (slot < 0) { close(fd); continue; }
        struct ucred cred; socklen_t len = sizeof(cred);
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) < 0) { close(fd); continue; }
        peers[slot] = (struct peer){.active = 1, .fd = fd, .pid = cred.pid, .uid = cred.uid};
        fprintf(stderr, "connect pid=%ld uid=%ld\n", (long)cred.pid, (long)cred.uid);
    }
}

static int run_loop(void) {
    while (!stopping) {
        struct pollfd pfds[MAX_PEERS + 1];
        int fds[MAX_PEERS + 1];
        nfds_t n = 1;
        pfds[0] = (struct pollfd){listener, POLLIN, 0}; fds[0] = listener;
        for (int i = 0; i < MAX_PEERS; ++i) if (peers[i].active) {
            pfds[n] = (struct pollfd){peers[i].fd, POLLIN | POLLHUP | POLLERR, 0};
            fds[n++] = peers[i].fd;
        }
        int rc = poll(pfds, n, -1);
        if (rc < 0) { if (errno == EINTR) continue; perror("poll"); return 1; }
        if (pfds[0].revents & POLLIN) accept_peers();
        for (nfds_t i = 1; i < n; ++i) {
            if (peer_index(fds[i]) < 0) continue;
            /* A peer may send its final reply and close in one poll wakeup.
             * Consume POLLIN before acting on HUP, otherwise a valid Binder-like
             * reply is discarded and pending callers get a false EPIPE. */
            if (!(pfds[i].revents & POLLIN)) {
                if (pfds[i].revents & (POLLHUP | POLLERR | POLLNVAL)) close_peer(fds[i]);
                continue;
            }
            unsigned char *payload = malloc(sizeof(struct gb_call_prefix) + GB_MAX_PAYLOAD);
            if (!payload) { close_peer(fds[i]); continue; }
            struct gb_header h;
            if (recv_packet(fds[i], &h, payload, sizeof(struct gb_call_prefix) + GB_MAX_PAYLOAD) < 0 ||
                handle_packet(fds[i], &h, payload) < 0) close_peer(fds[i]);
            free(payload);
            if (peer_index(fds[i]) >= 0 && (pfds[i].revents & (POLLHUP | POLLERR | POLLNVAL)))
                close_peer(fds[i]);
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2 || strlen(argv[1]) >= sizeof(socket_path)) {
        fprintf(stderr, "usage: %s /path/to/broker.sock\n", argv[0]); return 2;
    }
    memcpy(socket_path, argv[1], strlen(argv[1]) + 1);
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal); signal(SIGPIPE, SIG_IGN);
    listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listener < 0) { perror("socket"); return 1; }
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    memcpy(addr.sun_path, socket_path, strlen(socket_path) + 1);
    (void)unlink(socket_path);
    mode_t old = umask(0077);
    int bound = bind(listener, (struct sockaddr *)&addr, sizeof(addr));
    umask(old);
    if (bound < 0 || listen(listener, 64) < 0) { perror("bind/listen"); return 1; }
    fprintf(stderr, "broker ready socket=%s\n", socket_path);
    int rc = run_loop();
    for (int i = 0; i < MAX_PEERS; ++i) if (peers[i].active) close_peer(peers[i].fd);
    if (listener >= 0) close(listener);
    (void)unlink(socket_path);
    return rc;
}

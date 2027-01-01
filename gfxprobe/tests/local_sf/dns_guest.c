#define _GNU_SOURCE
#include "dns_guest.h"
#include "dns_protocol.h"
#include <stdbool.h>
#include <string.h>
#include <arpa/inet.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

_Static_assert(sizeof(GuestDnsRequest) == 360, "resolver request ABI");
_Static_assert(sizeof(GuestDnsResponse) == 988, "resolver response ABI");

static int64_t now_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return -1;
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool ready(int fd, short events, int64_t deadline) {
    for (;;) {
        int64_t left = deadline - now_ms();
        if (left <= 0) { errno = ETIMEDOUT; return false; }
        struct pollfd p = {fd, events, 0};
        int result = poll(&p, 1, (int)left);
        if (result < 0 && errno == EINTR) continue;
        if (result > 0 && (p.revents & events)) return true;
        errno = result == 0 ? ETIMEDOUT : ECONNRESET;
        return false;
    }
}

static bool transfer(int fd, void *buffer, size_t length, bool writing, int64_t deadline) {
    unsigned char *p = buffer;
    while (length) {
        if (!ready(fd, writing ? POLLOUT : POLLIN, deadline)) return false;
        ssize_t n = writing ? send(fd, p, length, MSG_NOSIGNAL) : recv(fd, p, length, 0);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) { if (!n) errno = ECONNRESET; return false; }
        p += n; length -= (size_t)n;
    }
    return true;
}

static int local_error(int e) {
    switch (e) {
    case 0: return 0;
#ifdef EAI_ADDRFAMILY
    case 1: return EAI_ADDRFAMILY;
#endif
    case 2: return EAI_AGAIN;
    case 3: return EAI_BADFLAGS;
    case 4: return EAI_FAIL;
    case 5: return EAI_FAMILY;
    case 6: return EAI_MEMORY;
#ifdef EAI_NODATA
    case 7: return EAI_NODATA;
#else
    case 7: return EAI_NONAME;
#endif
    case 8: return EAI_NONAME;
    case 9: return EAI_SERVICE;
    case 10: return EAI_SOCKTYPE;
    case 11: return EAI_SYSTEM;
#ifdef EAI_BADHINTS
    case 12: return EAI_BADHINTS;
#endif
#ifdef EAI_PROTOCOL
    case 13: return EAI_PROTOCOL;
#endif
    case 14: return EAI_OVERFLOW;
    default: return EAI_FAIL;
    }
}

void container_freeaddrinfo(struct addrinfo *item) {
    while (item) {
        struct addrinfo *next = item->ai_next;
        free(item->ai_canonname);
        free(item);
        item = next;
    }
}

int container_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints,
        struct addrinfo **out) {
    if (!out) return EAI_FAIL;
    *out = NULL;
    if (!node && !service) return EAI_NONAME;
    GuestDnsRequest request = {.magic = htole32(CONTAINER_DNS_MAGIC),
        .version = htole16(1), .size = htole16(sizeof(request))};
    size_t n = node ? strnlen(node, sizeof(request.node)) : 0;
    size_t s = service ? strnlen(service, sizeof(request.service)) : 0;
    if ((node && (!n || n == sizeof(request.node))) ||
            (service && (!s || s == sizeof(request.service)))) return EAI_NONAME;
    if (node) { memcpy(request.node, node, n + 1); request.node_len = htole32(n + 1); }
    if (service) { memcpy(request.service, service, s + 1); request.service_len = htole32(s + 1); }
    int flags = hints ? hints->ai_flags : 0;
    int supported = AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_NUMERICSERV | AI_ADDRCONFIG;
    if (flags & ~supported) return EAI_BADFLAGS;
    unsigned wire_flags = ((flags & AI_PASSIVE) ? 1 : 0) | ((flags & AI_CANONNAME) ? 2 : 0) |
        ((flags & AI_NUMERICHOST) ? 4 : 0) | ((flags & AI_NUMERICSERV) ? 8 : 0) |
        ((flags & AI_ADDRCONFIG) ? 0x400 : 0);
    int family = hints ? hints->ai_family : AF_UNSPEC;
    int type = hints ? hints->ai_socktype : 0;
    int protocol = hints ? hints->ai_protocol : 0;
    if (family != AF_UNSPEC && family != AF_INET && family != AF_INET6) return EAI_FAMILY;
    if (type && type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW) return EAI_SOCKTYPE;
    request.family = htole32(family == AF_INET ? 2 : family == AF_INET6 ? 10 : 0);
    request.socktype = htole32(type == SOCK_STREAM ? 1 : type == SOCK_DGRAM ? 2 : type == SOCK_RAW ? 3 : 0);
    request.protocol = htole32(protocol);
    request.flags = htole32(wire_flags);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return EAI_SYSTEM;
    int64_t deadline = now_ms() + CONTAINER_DNS_IO_MS;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    memcpy(address.sun_path + 1, CONTAINER_DNS_SOCKET, sizeof(CONTAINER_DNS_SOCKET));
    int error = EAI_SYSTEM;
    if (connect(fd, (void *)&address, offsetof(struct sockaddr_un, sun_path) + sizeof(CONTAINER_DNS_SOCKET))) {
        if (errno != EINPROGRESS || !ready(fd, POLLOUT, deadline)) goto done;
        int pending = 0; socklen_t length = sizeof(pending);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &pending, &length)) goto done;
        if (pending) { errno = pending; goto done; }
    }
    // The host must be another process of this application, never another UID.
    struct ucred peer; socklen_t peer_size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &peer_size) ||
            peer_size != sizeof(peer) || peer.uid != getuid()) { errno = EACCES; goto done; }
    GuestDnsResponse response;
    if (!transfer(fd, &request, sizeof(request), true, deadline)) goto done;
    // Resolution runs in host libc and may legitimately take longer than the
    // short connect/request budget. Keep one deadline for the entire reply.
    deadline = now_ms() + CONTAINER_DNS_REPLY_MS;
    if (!transfer(fd, &response, sizeof(response), false, deadline)) goto done;
    error = EAI_FAIL;
    unsigned count = le32toh(response.count), canon = le32toh(response.canon_len);
    int status = (int)le32toh(response.error), system_error = (int)le32toh(response.system_error);
    if (le32toh(response.magic) != CONTAINER_DNS_MAGIC || le16toh(response.version) != 1 ||
            le16toh(response.size) != sizeof(response) || response.reserved ||
            count > GUEST_DNS_ENTRIES || canon > sizeof(response.canon) ||
            (canon && (response.canon[canon-1] || memchr(response.canon, 0, canon-1))) ||
            status < 0 || status > 14) goto done;
    if (status) {
        if (count || canon || (status != 11 && system_error) ||
                (status == 11 && (system_error <= 0 || system_error >= 4096))) goto done;
        error = local_error(status);
        if (status == 11) errno = system_error;
        goto done;
    }
    if (!count || system_error) goto done;
    struct addrinfo **tail = out;
    for (unsigned i = 0; i < count; ++i) {
        const GuestDnsEntry *entry = &response.entries[i];
        int af = le32toh(entry->family), st = le32toh(entry->socktype), pr = le32toh(entry->protocol);
        if ((af != 2 && af != 10) || entry->reserved || (uint32_t)le32toh(entry->flags) != wire_flags ||
                st < 0 || st > 3 || pr < 0 ||
                (st == 1 && pr && pr != IPPROTO_TCP) || (st == 2 && pr && pr != IPPROTO_UDP) ||
                (family != AF_UNSPEC && af != (family == AF_INET ? 2 : 10)) ||
                (type && st != (type == SOCK_STREAM ? 1 : type == SOCK_DGRAM ? 2 : 3)) ||
                (protocol && pr != protocol)) goto invalid;
        struct Node { struct addrinfo info; struct sockaddr_storage address; };
        struct Node *item = calloc(1, sizeof(*item));
        if (!item) { error = EAI_MEMORY; goto invalid; }
        item->info.ai_flags = flags;
        item->info.ai_family = af == 2 ? AF_INET : AF_INET6;
        item->info.ai_socktype = st == 1 ? SOCK_STREAM : st == 2 ? SOCK_DGRAM : st == 3 ? SOCK_RAW : 0;
        item->info.ai_protocol = pr;
        item->info.ai_addr = (struct sockaddr *)&item->address;
        if (af == 2) {
            struct sockaddr_in *v = (void *)&item->address;
            v->sin_family = AF_INET;
            memcpy(&v->sin_port, entry->port, 2); memcpy(&v->sin_addr, entry->address, 4);
            item->info.ai_addrlen = sizeof(*v);
        } else {
            struct sockaddr_in6 *v = (void *)&item->address;
            v->sin6_family = AF_INET6;
            memcpy(&v->sin6_port, entry->port, 2); memcpy(&v->sin6_addr, entry->address, 16);
            v->sin6_flowinfo = le32toh(entry->flowinfo); v->sin6_scope_id = le32toh(entry->scope_id);
            item->info.ai_addrlen = sizeof(*v);
        }
        *tail = &item->info; tail = &item->info.ai_next;
        if (!i && canon) {
            item->info.ai_canonname = strdup(response.canon);
            if (!item->info.ai_canonname) { error = EAI_MEMORY; goto invalid; }
        }
    }
    error = 0;
    goto done;
invalid:
    container_freeaddrinfo(*out); *out = NULL;
done:;
    int saved = errno;
    close(fd); errno = saved;
    return error;
}

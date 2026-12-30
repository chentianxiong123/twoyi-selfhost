// Translate authenticated socket credentials before the compatibility driver
// records sender_euid. Oneway Binder deliberately has sender_pid == 0, so the
// receiver cannot recover this identity from a PID after delivery.
#include "binder_identity.h"
#include <errno.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
const GuestIdentities *identities;

bool endpoint(int fd, const char *leaf) {
    if (!identities) return false;
    sockaddr_un address = {};
    socklen_t size = sizeof(address);
    if (syscall(SYS_getsockname, fd, &address, &size) || address.sun_family != AF_UNIX ||
            size <= offsetof(sockaddr_un, sun_path) || !address.sun_path[0]) return false;
    // The fake root may leave the physical /data prefix in getsockname().
    size_t length = strnlen(address.sun_path, sizeof(address.sun_path));
    size_t suffix = strlen(leaf);
    return length < sizeof(address.sun_path) && length >= suffix &&
           !strcmp(address.sun_path + length - suffix, leaf);
}

bool translate(int fd, msghdr *message, size_t received, bool opening) {
    const size_t length = opening ? 48 : 32;
    if (!message || message->msg_iovlen != 1 || message->msg_iov[0].iov_len != length ||
            received != length || (message->msg_flags & (MSG_TRUNC | MSG_CTRUNC))) return false;
    auto bytes = static_cast<unsigned char *>(message->msg_iov[0].iov_base);
    uint32_t words[12];
    memcpy(words, bytes, length);
    if (opening && (words[0] != 48 || words[1] < 1 || words[1] > 3)) return false;
    ucred peer = {};
    socklen_t size = sizeof(peer);
    const size_t uidWord = opening ? 4 : 6;
    int credentials = syscall(SYS_getsockopt, fd, SOL_SOCKET, SO_PEERCRED, &peer, &size);
    if (credentials ||
            size != sizeof(peer) || peer.pid <= 0 || peer.uid != getuid() ||
            words[opening ? 3 : 5] != uint32_t(peer.pid) || words[uidWord] != peer.uid) {
        fprintf(stderr, "GuestBinder: rejected header fd=%d open=%d result=%d errno=%d size=%u peer=%d/%u self=%d/%u header=%u/%u/%u/%u/%u/%u%c",
                fd, opening, credentials, errno, size, peer.pid, peer.uid, getpid(), getuid(),
                words[0], words[1], words[2], words[3], words[4], words[5], 10);
        return false;
    }
    int uid = binder_guest_uid(peer.pid, peer.uid);
    memcpy(bytes + uidWord * sizeof(uint32_t), &uid, sizeof(uid));
    static unsigned reports;
    if (uid != int(peer.uid) && __atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) < 12)
        fprintf(stderr, "GuestBinder: authenticated pid=%d Linux uid=%u guest uid=%d %s%c",
                peer.pid, peer.uid, uid, opening ? "open" : "ioctl", 10);
    return true;
}

void discardRights(msghdr *message) {
    for (cmsghdr *c = CMSG_FIRSTHDR(message); c; c = CMSG_NXTHDR(message, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len < CMSG_LEN(0)) continue;
        size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        const int *fds = reinterpret_cast<const int *>(CMSG_DATA(c));
        for (size_t i = 0; i < count; ++i) close(fds[i]);
    }
}
}

extern "C" void container_binder_set_identity(int (*)(int, int)) __attribute__((weak));

bool binder_identity_init() {
    const char *value = getenv("AC_IDENTITY_FD");
    if (!value) return true; // Graphics-only sessions keep their original UID.
    int fd = atoi(value);
    void *area = mmap(nullptr, sizeof(GuestIdentities), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    unsetenv("AC_IDENTITY_FD");
    if (area == MAP_FAILED) return false;
    identities = static_cast<const GuestIdentities *>(area);
    if (identities->magic != GUEST_IDENTITY_MAGIC) return false;
    if (container_binder_set_identity) container_binder_set_identity(binder_guest_uid);
    return true;
}

int binder_guest_uid(pid_t pid, int fallback) {
    return guest_identity_uid(identities, pid, fallback);
}

// Exported only by our registry executable. Client libraries and host APK keep
// libc's real credentials; no image binary or framework permission check changes.
extern "C" ssize_t recvmsg(int fd, msghdr *message, int flags) {
    ssize_t result = syscall(SYS_recvmsg, fd, message, flags);
    uint32_t prefix[2] = {};
    if (result == 48 && message->msg_iovlen == 1 && message->msg_iov[0].iov_len == 48)
        memcpy(prefix, message->msg_iov[0].iov_base, sizeof(prefix));
    if (prefix[0] == 48 && prefix[1] >= 1 && prefix[1] <= 3 &&
            (endpoint(fd, "/vbinder/bcs") || endpoint(fd, "/vbinder/bis")) &&
            !translate(fd, message, size_t(result), true)) {
        discardRights(message);
        errno = EPROTO;
        return -1;
    }
    return result;
}

#ifdef __BIONIC__
using ReceiveTimeout = const timespec;
#else
using ReceiveTimeout = timespec;
#endif
extern "C" int recvmmsg(int fd, mmsghdr *messages, unsigned count, int flags, ReceiveTimeout *timeout) {
    int result = syscall(SYS_recvmmsg, fd, messages, count, flags, timeout);
    if (result > 0 && (endpoint(fd, "/vbinder/bcs") || endpoint(fd, "/vbinder/bis")) &&
            !translate(fd, &messages[0].msg_hdr, messages[0].msg_len, false)) {
        for (int i = 0; i < result; ++i) discardRights(&messages[i].msg_hdr);
        errno = EPROTO;
        return -1;
    }
    return result;
}

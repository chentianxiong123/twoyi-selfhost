#include "host_unix_stream.h"
#include <errno.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

namespace containercodec {
static bool hostReadExact(int fd, void* buf, size_t len) {
    unsigned char* p = static_cast<unsigned char*>(buf);
    while (len) {
        ssize_t n = recv(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n; len -= static_cast<size_t>(n);
    }
    return true;
}
static bool hostWriteExact(int fd, const void* buf, size_t len) {
    const unsigned char* p = static_cast<const unsigned char*>(buf);
    while (len) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n; len -= static_cast<size_t>(n);
    }
    return true;
}
HostUnixStream::HostUnixStream(int fd, size_t bufSize)
    : gfxstream::IOStream(bufSize), fd_(fd) {}
HostUnixStream::~HostUnixStream() { free(owned_); }
void* HostUnixStream::allocBuffer(size_t minSize) {
    free(owned_);
    owned_ = static_cast<unsigned char*>(malloc(minSize ? minSize : 1));
    if (!owned_) failed_ = true;
    return owned_;
}
int HostUnixStream::commitBuffer(size_t size) {
    bool ok = hostWriteExact(fd_, owned_, size);
    if (!ok) failed_ = true;
    free(owned_);
    owned_ = nullptr;
    return ok ? 0 : -1;
}
int HostUnixStream::writeFully(const void* buf, size_t len) {
    if (hostWriteExact(fd_, buf, len)) return 0;
    failed_ = true;
    return -1;
}
const unsigned char* HostUnixStream::readFully(void* buf, size_t len) {
    return hostReadExact(fd_, buf, len) ? static_cast<const unsigned char*>(buf) : nullptr;
}
const unsigned char* HostUnixStream::readRaw(void* buf, size_t* inout_len) {
    if (!inout_len) return nullptr;
    if (*inout_len == 0) return static_cast<const unsigned char*>(buf);
    ssize_t n;
    do { n = recv(fd_, buf, *inout_len, 0); } while (n < 0 && errno == EINTR);
    if (n <= 0) { *inout_len = 0; return nullptr; }
    *inout_len = static_cast<size_t>(n);
    return static_cast<const unsigned char*>(buf);
}
}  // namespace containercodec

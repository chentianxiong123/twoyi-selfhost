#include "guest_unix_stream.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace containercodec {

bool readExact(int fd, void* buf, size_t len) {
    unsigned char* p = static_cast<unsigned char*>(buf);
    while (len) {
        ssize_t n = recv(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

bool writeExact(int fd, const void* buf, size_t len) {
    const unsigned char* p = static_cast<const unsigned char*>(buf);
    while (len) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

GuestUnixStream::GuestUnixStream(int fd, size_t bufSize, size_t writeFragment)
    : gfxstream::guest::IOStream(bufSize), fd_(fd), write_fragment_(writeFragment) {}

GuestUnixStream::~GuestUnixStream() {
    free(owned_);
}

void* GuestUnixStream::allocBuffer(size_t minSize) {
    free(owned_);
    owned_ = static_cast<unsigned char*>(malloc(minSize ? minSize : 1));
    return owned_;
}

int GuestUnixStream::commitBuffer(size_t size) {
    bool ok = writeFully(owned_, size) == 0;
    free(owned_);
    owned_ = nullptr;
    return ok ? 0 : -1;
}

const unsigned char* GuestUnixStream::readFully(void* buf, size_t len) {
    return readExact(fd_, buf, len) ? static_cast<const unsigned char*>(buf) : nullptr;
}

const unsigned char* GuestUnixStream::commitBufferAndReadFully(size_t size, void* buf, size_t len) {
    if (commitBuffer(size) < 0) return nullptr;
    return readFully(buf, len);
}

const unsigned char* GuestUnixStream::read(void* buf, size_t* inout_len) {
    if (!inout_len) return nullptr;
    if (*inout_len == 0) return static_cast<const unsigned char*>(buf);
    ssize_t n;
    do { n = recv(fd_, buf, *inout_len, 0); } while (n < 0 && errno == EINTR);
    if (n <= 0) {
        *inout_len = 0;
        return nullptr;
    }
    *inout_len = static_cast<size_t>(n);
    return static_cast<const unsigned char*>(buf);
}

int GuestUnixStream::writeFully(const void* buf, size_t len) {
    const auto* bytes = static_cast<const unsigned char*>(buf);
    while (len) {
        size_t count = write_fragment_ && write_fragment_ < len ? write_fragment_ : len;
        if (!writeExact(fd_, bytes, count)) return -1;
        len -= count;
        bytes += count;
    }
    return 0;
}

}  // namespace containercodec

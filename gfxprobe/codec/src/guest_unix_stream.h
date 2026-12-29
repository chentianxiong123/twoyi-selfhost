#pragma once
#include <stddef.h>
#include "gfxstream/guest/IOStream.h"

namespace containercodec {

// Guest-side gfxstream IOStream over an already-connected AF_UNIX SOCK_STREAM.
// It owns no socket lifecycle; fd must stay valid for the stream lifetime.
class GuestUnixStream : public gfxstream::guest::IOStream {
public:
    GuestUnixStream(int fd, size_t bufSize = 64 * 1024, size_t writeFragment = 0);
    ~GuestUnixStream() override;

    void* allocBuffer(size_t minSize) override;
    int commitBuffer(size_t size) override;
    const unsigned char* readFully(void* buf, size_t len) override;
    const unsigned char* commitBufferAndReadFully(size_t size, void* buf, size_t len) override;
    const unsigned char* read(void* buf, size_t* inout_len) override;
    int writeFully(const void* buf, size_t len) override;
    int writeFullyAsync(const void* buf, size_t len) override { return writeFully(buf, len); }

private:
    int fd_;
    unsigned char* owned_ = nullptr;
    size_t write_fragment_;
};

// Read exactly len bytes from fd; returns false on EOF/error.
bool readExact(int fd, void* buf, size_t len);
// Write exactly len bytes to fd; returns false on error.
bool writeExact(int fd, const void* buf, size_t len);

}  // namespace containercodec

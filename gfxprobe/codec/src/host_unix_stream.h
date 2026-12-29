#pragma once
#include <stddef.h>
#include "gfxstream/host/iostream.h"

namespace containercodec {

// Host-side IOStream for decoder replies over an AF_UNIX SOCK_STREAM.
class HostUnixStream : public gfxstream::IOStream {
public:
    HostUnixStream(int fd, size_t bufSize = 64 * 1024);
    ~HostUnixStream();

    void* allocBuffer(size_t minSize) override;
    int commitBuffer(size_t size) override;
    int writeFully(const void* buf, size_t len) override;
    const unsigned char* readFully(void* buf, size_t len) override;
    bool failed() const { return failed_; }

    void* getDmaForReading(uint64_t) override { return nullptr; }
    void unlockDma(uint64_t) override {}

protected:
    const unsigned char* readRaw(void* buf, size_t* inout_len) override;
    void onSave(gfxstream::Stream*) override {}
    unsigned char* onLoad(gfxstream::Stream*) override { return nullptr; }

private:
    int fd_;
    unsigned char* owned_ = nullptr;
    bool failed_ = false;
};

}  // namespace containercodec

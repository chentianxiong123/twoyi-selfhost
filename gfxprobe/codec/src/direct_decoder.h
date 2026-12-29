// Minimal host-side decoder adapter: generated gles2_dec + direct native
// EGL/GLES function table + pointer-data/offset handlers. No host glestranslator,
// snapshot, virtio/goldfish, or AOSP renderer dependency.
#pragma once

#include <EGL/egl.h>
#include <GLES3/gl32.h>

#include "gles2_dec.h"
#include "gfxstream/host/GLDecoderContextData.h"
#include "gfxstream/host/ChecksumCalculator.h"
#include "gfxstream/host/iostream.h"

namespace containercodec {

class DirectGles2Decoder : public gfxstream::gles2_decoder_context_t {
public:
    DirectGles2Decoder();
    bool initialize();
    // Exactly one complete packet; refuses unavailable native functions and
    // unimplemented extensions/foreign handles before calling generated code.
    size_t decodePacket(void* packet, size_t size, gfxstream::IOStream* stream,
                        ChecksumCalculator* checksum);
    const char* protocolFault() const { return protocol_fault_; }
    void setProtocolFault(const char* why) { protocol_fault_ = why; }

    GLDecoderContextData* contextData() { return &context_data_; }
    void setPendingError(GLenum e) { if (!pending_error_) pending_error_ = e; }
    GLenum takePendingError();

private:
    GLDecoderContextData context_data_;
    GLenum pending_error_ = GL_NO_ERROR;
    const char* protocol_fault_ = nullptr;
};

// Resolve a native EGL/GLES entry point for the current host process.
void* resolveNativeGlesProc(const char* name);

}  // namespace containercodec

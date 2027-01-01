// Minimal host-side decoder adapter: generated gles2_dec + direct native
// EGL/GLES function table + pointer-data/offset handlers. No host glestranslator,
// snapshot, virtio/goldfish, or AOSP renderer dependency.
#pragma once

#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include "image_lifetime.h"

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
    void setDefaultFramebuffer(GLuint framebuffer);
    GLuint defaultFramebuffer() const { return default_framebuffer_; }
    GLuint guestFramebuffer() const { return guest_framebuffer_; }
    void bindFramebuffer(GLenum target, GLuint framebuffer);
    void getInteger(GLenum key, GLint *value);
    static DirectGles2Decoder *active();
    void setImageShareGroup(std::shared_ptr<ImageShareGroup> share) {
        image_lifetimes_=std::make_unique<ImageLifetimes>(std::move(share));
    }
    ImageLifetimes *imageLifetimes() { return image_lifetimes_.get(); }
    void clearImageShareGroup() { image_lifetimes_.reset(); }
    void deleteImages(GLenum kind, GLsizei n, const GLuint *names);
    void attachImage(GLenum target, GLenum attachment, GLenum kind, GLenum texture_target,
                     GLuint name, GLint level);
    void deleteFramebuffers(GLsizei n, const GLuint *names);

private:
    GLDecoderContextData context_data_;
    GLenum pending_error_ = GL_NO_ERROR;
    const char* protocol_fault_ = nullptr;
    GLuint default_framebuffer_ = 0, guest_framebuffer_ = 0;
    decltype(glBindFramebuffer) native_bind_framebuffer_ = nullptr;
    decltype(glGetIntegerv) native_get_integer_ = nullptr;
    decltype(glDeleteTextures) native_delete_textures_ = nullptr;
    decltype(glDeleteRenderbuffers) native_delete_renderbuffers_ = nullptr;
    decltype(glDeleteFramebuffers) native_delete_framebuffers_ = nullptr;
    decltype(glFramebufferTexture2D) native_framebuffer_texture_ = nullptr;
    decltype(glFramebufferRenderbuffer) native_framebuffer_renderbuffer_ = nullptr;
    std::unique_ptr<ImageLifetimes> image_lifetimes_;
};

// Resolve a native EGL/GLES entry point for the current host process.
void* resolveNativeGlesProc(const char* name);

}  // namespace containercodec

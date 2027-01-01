#include "direct_decoder.h"

#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

namespace gfxstream {
void install_direct_decoder_wrappers(gles2_decoder_context_t* c);
}

#include "direct_decoder_wrappers.inc"

namespace containercodec {
using gfxstream::IOStream;

void* resolveNativeGlesProc(const char* name) {
    if (!name) return nullptr;
    // Prefer the process' loaded GLES/EGL provider; eglGetProcAddress covers
    // extension entry points. Android's libGLESv2 is already linked by the host APK.
    void* p = dlsym(RTLD_DEFAULT, name);
    if (!p) p = reinterpret_cast<void*>(eglGetProcAddress(name));
    if (p) return p;
    static void* gles = dlopen(
#ifdef __ANDROID__
        "libGLESv2.so"
#else
        "libGLESv2.so.2"
#endif
        , RTLD_LAZY | RTLD_GLOBAL);
    return gles ? dlsym(gles, name) : nullptr;
}

static void gles2_APIENTRY onInvalid(void* self, const char*) {
    static_cast<DirectGles2Decoder*>(self)->setPendingError(GL_INVALID_VALUE);
    static_cast<DirectGles2Decoder*>(self)->setProtocolFault("invalid codec packet");
}
static void gles2_APIENTRY onUnsupported(void* self, const char*) {
    static_cast<DirectGles2Decoder*>(self)->setPendingError(GL_INVALID_OPERATION);
    static_cast<DirectGles2Decoder*>(self)->setProtocolFault("unsupported codec opcode");
}
static void gles2_APIENTRY onOom(void* self, const char*) {
    static_cast<DirectGles2Decoder*>(self)->setPendingError(GL_OUT_OF_MEMORY);
    static_cast<DirectGles2Decoder*>(self)->setProtocolFault("decoder allocation failed");
}

static GLenum gles2_APIENTRY directGetErrorDec(void* self) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    GLenum pending = d->takePendingError();
    if (pending) return pending;
    return d->glGetError ? d->glGetError() : GL_NO_ERROR;
}
static thread_local DirectGles2Decoder *active_decoder=nullptr;
DirectGles2Decoder *DirectGles2Decoder::active() { return active_decoder; }
static void gles2_APIENTRY directBindFramebuffer(GLenum target, GLuint name) {
    if (active_decoder) active_decoder->bindFramebuffer(target,name);
}
static void gles2_APIENTRY directGetInteger(GLenum key, GLint* value) {
    if (active_decoder) active_decoder->getInteger(key,value);
}
static void gles2_APIENTRY directDeleteTextures(GLsizei n, const GLuint *names) {
    if (active_decoder) active_decoder->deleteImages(GL_TEXTURE,n,names);
}
static void gles2_APIENTRY directDeleteRenderbuffers(GLsizei n, const GLuint *names) {
    if (active_decoder) active_decoder->deleteImages(GL_RENDERBUFFER,n,names);
}
static void gles2_APIENTRY directDeleteFramebuffers(GLsizei n, const GLuint *names) {
    if (active_decoder) active_decoder->deleteFramebuffers(n,names);
}
static void gles2_APIENTRY directFramebufferTexture(GLenum target, GLenum attachment,
        GLenum textarget, GLuint name, GLint level) {
    if (active_decoder) active_decoder->attachImage(target,attachment,GL_TEXTURE,textarget,name,level);
}
static void gles2_APIENTRY directFramebufferRenderbuffer(GLenum target, GLenum attachment,
        GLenum rbtarget, GLuint name) {
    if (active_decoder) active_decoder->attachImage(target,attachment,GL_RENDERBUFFER,rbtarget,name,0);
}
void DirectGles2Decoder::deleteImages(GLenum kind, GLsizei n, const GLuint *names) {
    if (kind==GL_TEXTURE) native_delete_textures_(n,names);
    else native_delete_renderbuffers_(n,names);
    if (image_lifetimes_ && n>0 && names) image_lifetimes_->erase(kind,n,names,guest_framebuffer_);
}
void DirectGles2Decoder::deleteFramebuffers(GLsizei n, const GLuint *names) {
    native_delete_framebuffers_(n,names);
    if (image_lifetimes_ && n>0 && names) image_lifetimes_->eraseFramebuffers(n,names);
}
void DirectGles2Decoder::attachImage(GLenum target, GLenum attachment, GLenum kind,
        GLenum texture_target, GLuint name, GLint level) {
    if (kind==GL_TEXTURE) native_framebuffer_texture_(target,attachment,texture_target,name,level);
    else native_framebuffer_renderbuffer_(target,attachment,texture_target,name);
    if (!image_lifetimes_ || !guest_framebuffer_ || target!=GL_FRAMEBUFFER ||
            (attachment!=GL_COLOR_ATTACHMENT0 && attachment!=GL_DEPTH_ATTACHMENT &&
             attachment!=GL_STENCIL_ATTACHMENT)) return;
    // Query the actual result: an invalid attachment must retain the previous
    // sibling. Do not consume the application's GL error to decide success.
    GLint actual_kind=0,actual_name=0;
    glGetFramebufferAttachmentParameteriv(target,attachment,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&actual_kind);
    if (actual_kind)
        glGetFramebufferAttachmentParameteriv(target,attachment,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&actual_name);
    if ((!name && !actual_kind) || (actual_kind==static_cast<GLint>(kind) && actual_name==static_cast<GLint>(name)))
        image_lifetimes_->attach(guest_framebuffer_,attachment,kind,name);
}
void DirectGles2Decoder::getInteger(GLenum key, GLint *value) {
    if (key==GL_FRAMEBUFFER_BINDING) *value=guest_framebuffer_;
    else native_get_integer_(key,value);
}
void DirectGles2Decoder::setDefaultFramebuffer(GLuint framebuffer) {
    default_framebuffer_=framebuffer;
    if (!guest_framebuffer_ && native_bind_framebuffer_) native_bind_framebuffer_(GL_FRAMEBUFFER,framebuffer);
}
void DirectGles2Decoder::bindFramebuffer(GLenum target, GLuint framebuffer) {
    native_bind_framebuffer_(target,framebuffer ? framebuffer : default_framebuffer_);
    if (target==GL_FRAMEBUFFER) guest_framebuffer_=framebuffer;
}

static void gles2_APIENTRY directShaderString(void* self, GLuint shader,
                                               const GLchar* string, GLsizei len) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (len < 0 || (len > 0 && !string)) {
        d->setPendingError(GL_INVALID_VALUE);
        return;
    }
    size_t n = string ? strnlen(string, static_cast<size_t>(len)) : 0;
    std::string bounded(string ? string : "", n);
    const GLchar* cstr = bounded.c_str();
    GLint blen = static_cast<GLint>(bounded.size());
    if (d->glShaderSource) d->glShaderSource(shader, 1, &cstr, &blen);
}

static void gles2_APIENTRY directVertexAttribPointerData(
        void* self, GLuint indx, GLint size, GLenum type, GLboolean normalized,
        GLsizei stride, void* data, GLuint datalen) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    (void)stride;  // glUtilsPackPointerData packed the array densely.
    if (indx >= 16 || (datalen && !data)) {
        d->setPendingError(GL_INVALID_VALUE);
        return;
    }
    GLint bound = 0;
    d->glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &bound);
    if (bound) { d->setPendingError(GL_INVALID_OPERATION); return; }
    if (datalen) d->contextData()->storePointerData(indx, data, datalen);
    if (d->glVertexAttribPointer) {
        d->glVertexAttribPointer(indx, size, type, normalized, 0,
                                 d->contextData()->pointerData(indx));
    }
}

static void gles2_APIENTRY directVertexAttribPointerOffset(
        void* self, GLuint indx, GLint size, GLenum type, GLboolean normalized,
        GLsizei stride, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    GLint bound = 0;
    d->glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &bound);
    if (!bound) { d->setPendingError(GL_INVALID_OPERATION); return; }
    if (d->glVertexAttribPointer) {
        d->glVertexAttribPointer(indx, size, type, normalized, stride,
                                 reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}

static void gles2_APIENTRY directVertexAttribIPointerData(
        void* self, GLuint indx, GLint size, GLenum type, GLsizei stride,
        void* data, GLuint datalen) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    (void)stride;
    d->contextData()->storePointerData(indx, data, datalen);
    if (d->glVertexAttribIPointer) {
        d->glVertexAttribIPointer(indx, size, type, 0,
                                  d->contextData()->pointerData(indx));
    }
}

static void gles2_APIENTRY directVertexAttribIPointerOffset(
        void* self, GLuint indx, GLint size, GLenum type, GLsizei stride, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glVertexAttribIPointer) {
        d->glVertexAttribIPointer(indx, size, type, stride,
                                  reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}

static size_t indexBytes(GLenum type) {
    switch (type) {
        case GL_UNSIGNED_BYTE: return 1;
        case GL_UNSIGNED_SHORT: return 2;
        case GL_UNSIGNED_INT: return 4;
        default: return 0;
    }
}

static void gles2_APIENTRY directDrawElementsData(
        void* self, GLenum mode, GLsizei count, GLenum type, void* data, GLuint datalen) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    GLint bound = 0;
    d->glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &bound);
    if (bound) { d->setPendingError(GL_INVALID_OPERATION); return; }
    size_t bpv = indexBytes(type);
    if (count > 0 && bpv > 0 &&
        (static_cast<uint64_t>(count) * bpv > datalen || !data)) {
        d->setPendingError(GL_INVALID_VALUE);
        return;
    }
    if (d->glDrawElements) d->glDrawElements(mode, count, type, data);
}

static void gles2_APIENTRY directDrawElementsOffset(
        void* self, GLenum mode, GLsizei count, GLenum type, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    GLint bound = 0;
    d->glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &bound);
    if (!bound) { d->setPendingError(GL_INVALID_OPERATION); return; }
    if (d->glDrawElements) {
        d->glDrawElements(mode, count, type,
                          reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}

static int gles2_APIENTRY directFinishRoundTrip(void* self) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glFinish) d->glFinish();
    return 0;
}

static void gles2_APIENTRY directGetCompressedTextureFormats(void* self, int count, GLint* formats) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    int n = 0;
    if (d->glGetIntegerv) d->glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
    if (n < 0 || count < 0 || n > count || (n > 0 && !formats)) {
        d->setPendingError(GL_INVALID_VALUE);
        return;
    }
    if (n > 0 && d->glGetIntegerv) d->glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, formats);
}

static void gles2_APIENTRY directReadPixelsOffset(void* self, GLint x, GLint y,
        GLsizei w, GLsizei h, GLenum fmt, GLenum type, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glReadPixels) {
        d->glReadPixels(x, y, w, h, fmt, type,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(offset)));
    }
}
static void gles2_APIENTRY directTexImage2DOffset(void* self, GLenum target, GLint level,
        GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format,
        GLenum type, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glTexImage2D) {
        d->glTexImage2D(target, level, internalformat, width, height, border, format, type,
                        reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}
static void gles2_APIENTRY directTexSubImage2DOffset(void* self, GLenum target, GLint level,
        GLint xoff, GLint yoff, GLsizei width, GLsizei height, GLenum format, GLenum type,
        GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glTexSubImage2D) {
        d->glTexSubImage2D(target, level, xoff, yoff, width, height, format, type,
                           reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}
static void gles2_APIENTRY directCompressedTexImage2DOffset(void* self, GLenum target,
        GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border,
        GLsizei imageSize, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glCompressedTexImage2D) {
        d->glCompressedTexImage2D(target, level, internalformat, width, height, border,
                                  imageSize,
                                  reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}
static void gles2_APIENTRY directCompressedTexSubImage2DOffset(void* self, GLenum target,
        GLint level, GLint xoff, GLint yoff, GLsizei width, GLsizei height, GLenum format,
        GLsizei imageSize, GLuint offset) {
    auto* d = static_cast<DirectGles2Decoder*>(self);
    if (d->glCompressedTexSubImage2D) {
        d->glCompressedTexSubImage2D(target, level, xoff, yoff, width, height, format,
                                     imageSize,
                                     reinterpret_cast<const void*>(static_cast<uintptr_t>(offset)));
    }
}

DirectGles2Decoder::DirectGles2Decoder() {
    onInvalidParam = &onInvalid;
    onUnsupportedOpcode = &onUnsupported;
    onOutOfMemory = &onOom;
}

bool DirectGles2Decoder::initialize() {
    gles2_server_context_t::initDispatchByName(
        [](const char* name, void*) { return resolveNativeGlesProc(name); }, this);
    gfxstream::install_direct_decoder_wrappers(this);

    // Generated decoder dispatches these helper opcodes directly; bind them to
    // the minimal pointer/offset semantics required by GL2Encoder.
    glGetError_dec = &directGetErrorDec;
    native_bind_framebuffer_=glBindFramebuffer;
    native_get_integer_=glGetIntegerv;
    native_delete_textures_=glDeleteTextures;
    native_delete_renderbuffers_=glDeleteRenderbuffers;
    native_delete_framebuffers_=glDeleteFramebuffers;
    native_framebuffer_texture_=glFramebufferTexture2D;
    native_framebuffer_renderbuffer_=glFramebufferRenderbuffer;
    glBindFramebuffer=&directBindFramebuffer;
    glGetIntegerv=&directGetInteger;
    glDeleteTextures=native_delete_textures_ ? &directDeleteTextures : nullptr;
    glDeleteRenderbuffers=native_delete_renderbuffers_ ? &directDeleteRenderbuffers : nullptr;
    glDeleteFramebuffers=native_delete_framebuffers_ ? &directDeleteFramebuffers : nullptr;
    glFramebufferTexture2D=native_framebuffer_texture_ ? &directFramebufferTexture : nullptr;
    glFramebufferRenderbuffer=native_framebuffer_renderbuffer_ ? &directFramebufferRenderbuffer : nullptr;
    glShaderString = &directShaderString;
    glVertexAttribPointerData = &directVertexAttribPointerData;
    glVertexAttribPointerOffset = &directVertexAttribPointerOffset;
    glVertexAttribIPointerDataAEMU = &directVertexAttribIPointerData;
    glVertexAttribIPointerOffsetAEMU = &directVertexAttribIPointerOffset;
    glDrawElementsData = &directDrawElementsData;
    glDrawElementsOffset = &directDrawElementsOffset;
    glDrawElementsDataNullAEMU = &directDrawElementsData;
    glDrawElementsOffsetNullAEMU = &directDrawElementsOffset;
    glFinishRoundTrip = &directFinishRoundTrip;
    glGetCompressedTextureFormats = &directGetCompressedTextureFormats;
    glReadPixelsOffsetAEMU = &directReadPixelsOffset;
    glTexImage2DOffsetAEMU = &directTexImage2DOffset;
    glTexSubImage2DOffsetAEMU = &directTexSubImage2DOffset;
    glCompressedTexImage2DOffsetAEMU = &directCompressedTexImage2DOffset;
    glCompressedTexSubImage2DOffsetAEMU = &directCompressedTexSubImage2DOffset;

    // Core ES2 entry points needed by the codec path must be present.
    return glCreateShader && glCreateProgram && glShaderSource && glCompileShader &&
           glLinkProgram && glUseProgram && glGenBuffers && glBindBuffer &&
           glBufferData && glBufferSubData && glVertexAttribPointer &&
           glDrawArrays && glDrawElements && glTexImage2D && glTexSubImage2D &&
           glGenFramebuffers && native_bind_framebuffer_ && glFramebufferTexture2D &&
           glGenRenderbuffers && glBindRenderbuffer && glRenderbufferStorage &&
           glFramebufferRenderbuffer && glGetFramebufferAttachmentParameteriv && glCheckFramebufferStatus &&
           glReadPixels && glFinish && native_get_integer_ && glGetError;
}

GLenum DirectGles2Decoder::takePendingError() {
    GLenum e = pending_error_;
    pending_error_ = GL_NO_ERROR;
    return e;
}

size_t DirectGles2Decoder::decodePacket(void* packet, size_t size,
        gfxstream::IOStream* stream, ChecksumCalculator* checksum) {
    protocol_fault_ = nullptr;
    if (!packet || size < 8 || size > 64u * 1024u * 1024u) {
        protocol_fault_ = "invalid packet size";
        return 0;
    }
    uint32_t opcode, length;
    memcpy(&opcode, packet, sizeof(opcode));
    memcpy(&length, static_cast<uint8_t*>(packet) + 4, sizeof(length));
    if (length != size || !gfxstream::supports_direct_packet(this, opcode)) {
        protocol_fault_ = "packet length or opcode not supported";
        return 0;
    }
    auto *previous=active_decoder;
    active_decoder=this;
    size_t consumed = gfxstream::gles2_decoder_context_t::decode(packet, size, stream, checksum);
    active_decoder=previous;
    // Deleting the bound guest FBO implicitly restores the guest default.
    if (guest_framebuffer_ && default_framebuffer_) {
        GLint bound=0; native_get_integer_(GL_FRAMEBUFFER_BINDING,&bound);
        if (!bound) { guest_framebuffer_=0; native_bind_framebuffer_(GL_FRAMEBUFFER,default_framebuffer_); }
    }
    return protocol_fault_ ? 0 : consumed;
}

}  // namespace containercodec

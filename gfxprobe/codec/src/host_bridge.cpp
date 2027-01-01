#include "host_bridge.h"
#include "direct_decoder.h"
#include "host_unix_stream.h"
#include "decoder_transport.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace containercodec {
namespace {

struct HostEgl {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;

    bool init(char* err, size_t err_size) {
        PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatform =
            reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
                eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (getPlatform) {
            display = getPlatform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        }
        if (display == EGL_NO_DISPLAY) display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        EGLint major = 0, minor = 0;
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor)) {
            snprintf(err, err_size, "eglInitialize failed: 0x%x", eglGetError());
            return false;
        }
        const EGLint configAttrs[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_STENCIL_SIZE, 8,
            EGL_NONE
        };
        EGLConfig config = nullptr;
        EGLint numConfigs = 0;
        if (!eglChooseConfig(display, configAttrs, &config, 1, &numConfigs) || !numConfigs) {
            snprintf(err, err_size, "eglChooseConfig failed: 0x%x", eglGetError());
            return false;
        }
        const EGLint pbAttrs[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
        surface = eglCreatePbufferSurface(display, config, pbAttrs);
        const EGLint ctxAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttrs);
        if (!surface || !context ||
            !eglMakeCurrent(display, surface, surface, context)) {
            snprintf(err, err_size, "EGL context setup failed: 0x%x", eglGetError());
            return false;
        }
        return true;
    }

    ~HostEgl() {
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
            if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
            eglReleaseThread();
            eglTerminate(display);
        }
    }
};

}  // namespace
}  // namespace containercodec

extern "C" int host_roundtrip_server(int fd, char* err, size_t err_size) {
    using namespace containercodec;
    HostEgl egl;
    if (!egl.init(err, err_size)) return 0;

    RoundtripCaps caps{};
    GLint values[5]{};
    const GLenum queries[] = {GL_MAX_VERTEX_ATTRIBS, GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,
                             GL_MAX_TEXTURE_SIZE, GL_MAX_CUBE_MAP_TEXTURE_SIZE, GL_MAX_RENDERBUFFER_SIZE};
    for (int i = 0; i < 5; ++i) glGetIntegerv(queries[i], &values[i]);
    caps = {uint32_t(values[0]), uint32_t(values[1]), uint32_t(values[2]), uint32_t(values[3]), uint32_t(values[4])};
    fprintf(stderr, "HOST_GL vendor=%s renderer=%s version=%s max_tex=%u\n",
            glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION), caps.max_texture);
    HostUnixStream hello(fd);
    if (hello.writeFully(&caps, sizeof(caps)) < 0) {
        snprintf(err, err_size, "caps handshake write failed");
        return 0;
    }
    DirectGles2Decoder decoder;
    if (!decoder.initialize()) {
        snprintf(err, err_size, "DirectGles2Decoder::initialize failed (missing native GLES entry point)");
        return 0;
    }
    decoder.setImageShareGroup(std::make_shared<ImageShareGroup>());
    // Exercise a nonzero native default FBO, as used by an AHB window.
    GLuint window_fbo=0,window_color=0;
    glGenFramebuffers(1,&window_fbo); glBindFramebuffer(GL_FRAMEBUFFER,window_fbo);
    glGenTextures(1,&window_color); glBindTexture(GL_TEXTURE_2D,window_color);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,16,16,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,window_color,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 0;
    decoder.setDefaultFramebuffer(window_fbo);
    DecodeStats stats;
    bool ok = serveDecoder(fd, decoder, &stats, err, err_size);
    uint8_t pixel[4]{};
    glBindFramebuffer(GL_FRAMEBUFFER,window_fbo);
    glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    if (pixel[0]!=0 || pixel[1]!=0 || pixel[2]!=255 || pixel[3]!=255) {
        snprintf(err,err_size,"guest framebuffer zero did not draw to the host window FBO");
        ok=false;
    }
    glDeleteFramebuffers(1,&window_fbo); glDeleteTextures(1,&window_color);
    fprintf(stderr, "HOST_DECODE packets=%llu max_packet=%u\n",
            static_cast<unsigned long long>(stats.packets), stats.max_packet);
    return ok ? 1 : 0;
}

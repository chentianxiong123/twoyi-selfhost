#include "overlay_gpu.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <stdlib.h>

struct OverlayGpu {
    EGLDisplay dpy;
    EGLContext context;
    EGLSurface surface;
    GLuint framebuffers[SLOT_COUNT], colors[SLOT_COUNT];
    PFNEGLCREATESYNCKHRPROC create_sync;
    PFNEGLDESTROYSYNCKHRPROC destroy_sync;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC duplicate;
};

void close_gpu(OverlayGpu *g) {
    if (!g) return;
    if (g->context && eglGetCurrentContext() == g->context) {
        glDeleteFramebuffers(SLOT_COUNT, g->framebuffers);
        glDeleteRenderbuffers(SLOT_COUNT, g->colors);
        eglMakeCurrent(g->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    if (g->surface) eglDestroySurface(g->dpy, g->surface);
    if (g->context) eglDestroyContext(g->dpy, g->context);
    // The display is shared with Android's UI renderer; never terminate it.
    eglReleaseThread();
    free(g);
}

#define PROC(type, name) ((type)eglGetProcAddress(#name))
#define REQUIRE(test) do { if (!(test)) { \
    __android_log_print(ANDROID_LOG_ERROR, "GUESTFRAME", "GPU init line=%d egl=%#x", \
                        __LINE__, eglGetError()); \
    close_gpu(g); return NULL; } } while (0)

OverlayGpu *open_gpu(AHardwareBuffer *const buffers[SLOT_COUNT]) {
    OverlayGpu *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    REQUIRE(g->dpy && eglInitialize(g->dpy, NULL, NULL));
    EGLConfig config;
    EGLint count;
    const EGLint cfg[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                          EGL_OPENGL_ES2_BIT, EGL_NONE};
    REQUIRE(eglChooseConfig(g->dpy, cfg, &config, 1, &count) && count == 1);
    const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    g->context = eglCreateContext(g->dpy, config, EGL_NO_CONTEXT, context);
    g->surface = eglCreatePbufferSurface(g->dpy, config, size);
    REQUIRE(g->context && g->surface && eglMakeCurrent(g->dpy, g->surface, g->surface, g->context));
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client =
        PROC(PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC, eglGetNativeClientBufferANDROID);
    PFNEGLCREATEIMAGEKHRPROC create = PROC(PFNEGLCREATEIMAGEKHRPROC, eglCreateImageKHR);
    PFNEGLDESTROYIMAGEKHRPROC destroy = PROC(PFNEGLDESTROYIMAGEKHRPROC, eglDestroyImageKHR);
    PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC storage =
        PROC(PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC, glEGLImageTargetRenderbufferStorageOES);
    g->create_sync = PROC(PFNEGLCREATESYNCKHRPROC, eglCreateSyncKHR);
    g->destroy_sync = PROC(PFNEGLDESTROYSYNCKHRPROC, eglDestroySyncKHR);
    g->duplicate = PROC(PFNEGLDUPNATIVEFENCEFDANDROIDPROC, eglDupNativeFenceFDANDROID);
    REQUIRE(client && create && destroy && storage && g->create_sync && g->destroy_sync && g->duplicate);
    glGenFramebuffers(SLOT_COUNT, g->framebuffers);
    glGenRenderbuffers(SLOT_COUNT, g->colors);
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        EGLImageKHR image = create(g->dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                   client(buffers[i]), NULL);
        REQUIRE(image);
        glBindRenderbuffer(GL_RENDERBUFFER, g->colors[i]);
        storage(GL_RENDERBUFFER, image);
        destroy(g->dpy, image); // the renderbuffer retains its own reference
        glBindFramebuffer(GL_FRAMEBUFFER, g->framebuffers[i]);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g->colors[i]);
        REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && !glGetError());
    }
    glEnable(GL_SCISSOR_TEST);
    __android_log_print(ANDROID_LOG_INFO, "GUESTFRAME", "GPU renderer=%s targets=%d",
                        glGetString(GL_RENDERER), SLOT_COUNT);
    return g;
}

int draw_gpu(OverlayGpu *g, unsigned slot, const FillBatch *batch) {
    if (slot >= SLOT_COUNT || !batch->count || batch->count > MAX_FILLS) return -1;
    for (unsigned i = 0; i < batch->count; ++i)
        if (!fits(batch->fills[i].rect, OVERLAY_W, OVERLAY_H)) return -1;
    glBindFramebuffer(GL_FRAMEBUFFER, g->framebuffers[slot]);
    for (unsigned i = 0; i < batch->count; ++i) {
        Rect r = batch->fills[i].rect;
        uint32_t c = batch->fills[i].rgba;
        glScissor(r.left, r.top, r.right - r.left, r.bottom - r.top);
        glClearColor((c & 255) / 255.f, ((c >> 8) & 255) / 255.f,
                     ((c >> 16) & 255) / 255.f, (c >> 24) / 255.f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    if (glGetError()) return -1;
    EGLSyncKHR fence = g->create_sync(g->dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
    if (!fence) return -1;
    glFlush();
    int fd = g->duplicate(g->dpy, fence);
    g->destroy_sync(g->dpy, fence);
    return fd;
}

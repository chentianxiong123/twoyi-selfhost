#include "overlay_gpu.h"
#include "render_executor.h"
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
    AHardwareBuffer *buffers[POOL_SIZE]; // borrowed for the lifetime of this session
    PFNEGLCREATESYNCKHRPROC create_sync;
    PFNEGLDESTROYSYNCKHRPROC destroy_sync;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC duplicate;
};

void close_gpu(OverlayGpu *g) {
    if (!g) return;
    if (g->context && eglGetCurrentContext() == g->context) {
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

OverlayGpu *open_gpu(AHardwareBuffer *const buffers[POOL_SIZE]) {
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
    g->create_sync = PROC(PFNEGLCREATESYNCKHRPROC, eglCreateSyncKHR);
    g->destroy_sync = PROC(PFNEGLDESTROYSYNCKHRPROC, eglDestroySyncKHR);
    g->duplicate = PROC(PFNEGLDUPNATIVEFENCEFDANDROIDPROC, eglDupNativeFenceFDANDROID);
    REQUIRE(g->create_sync && g->destroy_sync && g->duplicate);
    for (unsigned i = 0; i < POOL_SIZE; ++i) g->buffers[i] = buffers[i];
    render_reset();
    __android_log_print(ANDROID_LOG_INFO, "GUESTFRAME", "GPU renderer=%s targets=%d",
                        glGetString(GL_RENDERER), POOL_SIZE);
    return g;
}

static bool bind_target(void *data, unsigned texture) {
    return render_bind_ahb(data, texture);
}

int draw_gpu(OverlayGpu *g, unsigned slot, int channel, unsigned *draws) {
    if (slot >= POOL_SIZE) return -1;
    int count = render_target(channel, slot, bind_target, g->buffers[slot]);
    if (count < 1) return -1;
    *draws += count;
    EGLSyncKHR fence = g->create_sync(g->dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
    if (!fence) return -1;
    glFlush();
    int fd = g->duplicate(g->dpy, fence);
    g->destroy_sync(g->dpy, fence);
    return fd;
}

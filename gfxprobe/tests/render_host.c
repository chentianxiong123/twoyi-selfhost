// Execute the guest RenderEngine's GLES calls in one real host context.
#include "../jni/render_executor.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <errno.h>
#include <pthread.h>
#include "frame_protocol.h"
#include "phone/direct.h"
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "ACRender", __VA_ARGS__)
#else
#define LOG(...) fprintf(stderr, __VA_ARGS__)
#endif

// SF and every app connection own a different worker and context. GLES object
// names and the executor's client arrays must never cross these connections.
static _Thread_local EGLDisplay display;
static _Thread_local EGLConfig config;
static _Thread_local EGLContext context;
static _Thread_local EGLSurface surface;
static bool init(void) {
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint n, attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE,
        EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_NONE};
    return eglInitialize(display, NULL, NULL) && eglChooseConfig(display, attrs, &config, 1, &n) && n;
}

static bool create_context(void) {
    const EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    render_reset();
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, attrs);
    surface = eglCreatePbufferSurface(display, config, size);
    if (!context || !surface || !eglMakeCurrent(display, surface, surface, context)) return false;
    LOG("Render host: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    return true;
}

static bool call(RenderMessage *m) {
    uint32_t *a = m->a;
    GLint i[16] = {0};
    if (m->op <= FINISH_CONTEXT && m->size) return false;
    if (m->op != INIT && !display) return false;
    if (m->op > FINISH_CONTEXT && !context) return false;
    switch (m->op) {
        case INIT: a[0] = init(); break;
        case CONFIG: a[0] = eglGetConfigAttrib(display, config, a[0], i); a[1] = i[0]; break;
        case CONTEXT: a[0] = !context && create_context(); break;
        case FINISH_CONTEXT:
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(display, context); eglDestroySurface(display, surface);
            context = EGL_NO_CONTEXT; surface = EGL_NO_SURFACE; break;
        default: return render_gles(m);
    }
    return true;
}

#ifndef __ANDROID__
int main(int argc, char **argv) {
    if (argc != 2) return 1;
    int fd = atoi(argv[1]);
    RenderMessage m;
    const ssize_t header = offsetof(RenderMessage, data);
    for (;;) {
        ssize_t bytes = recv(fd, &m, sizeof(m), MSG_TRUNC);
        if (!bytes) return 0;
        if (bytes < header || m.size > RENDER_BYTES || bytes != header + m.size || !call(&m)) {
            fprintf(stderr, "Render host rejected op=%u\n", bytes >= header ? m.op : 0);
            return 1;
        }
        if (send(fd, &m, header + m.size, MSG_NOSIGNAL) != header + m.size) return 1;
    }
}
#else
#ifdef AC_LOCAL_SF
#include "local_sf/endpoint.h"
bool local_render(DirectDisplay *direct, RenderMessage *m) {
    if (m->op == BIND_TARGET || m->op == SEAL_TARGET)
        return context && direct_command(direct, m);
    return m->op != READ_PIXELS && m->op != POST_TARGET && call(m);
}
void local_render_close(void) {
    if (display) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface) eglDestroySurface(display, surface);
        if (context) eglDestroyContext(display, context);
        eglReleaseThread();
    }
    context = EGL_NO_CONTEXT; surface = EGL_NO_SURFACE; display = EGL_NO_DISPLAY;
}
#else
// Only the explicit phone-render test build includes this endpoint. ADB
// transports a byte stream; unlike the local socket it does not preserve packets.
static bool transfer(int fd, void *data, size_t size, bool sending) {
    uint8_t *p = data;
    while (size) {
        ssize_t n = sending ? send(fd, p, size, MSG_NOSIGNAL) : recv(fd, p, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n; size -= n;
    }
    return true;
}

static bool preview(ANativeWindow *window, const uint32_t *pixels) {
    ANativeWindow_Buffer out;
    if (ANativeWindow_setBuffersGeometry(window, WIDTH, HEIGHT, WINDOW_FORMAT_RGBA_8888) ||
        ANativeWindow_lock(window, &out, NULL)) return false;
    bool ok = out.width == WIDTH && out.height == HEIGHT && out.stride >= WIDTH &&
              out.format == WINDOW_FORMAT_RGBA_8888;
    if (ok) for (int y = 0; y < HEIGHT; ++y)
        memcpy((uint32_t *)out.bits + y*out.stride, pixels + y*WIDTH, WIDTH*4);
    return !ANativeWindow_unlockAndPost(window) && ok;
}

JNIEXPORT jboolean JNICALL Java_com_twoyi_gfxprobe_MainActivity_renderScene(
        JNIEnv *env, jobject self, jobject surface_obj, jint fd) {
    (void)self;
    static pthread_mutex_t session = PTHREAD_MUTEX_INITIALIZER;
    if (pthread_mutex_trylock(&session)) return JNI_FALSE;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface_obj);
    uint32_t *pixels = NULL;
    DirectDisplay *direct = NULL;
    RenderMessage m = {0};
    unsigned lines = 0, commands = 0;
    bool posted = false;
    const size_t header = offsetof(RenderMessage, data);
    struct timeval limit = {.tv_sec = 12};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    while (window && commands < 32768 && transfer(fd, &m, header, false)) {
        ++commands;
        if (m.size > RENDER_BYTES || !transfer(fd, m.data, m.size, false)) break;
        if (m.op == BIND_TARGET || m.op == SEAL_TARGET || m.op == POST_TARGET) {
            if (!context || pixels) break;
            if (!direct && m.op == BIND_TARGET) direct = direct_open(window);
            if (!direct_command(direct, &m)) break;
            if (m.op == POST_TARGET) posted = true;
        } else if ((direct && m.op == READ_PIXELS) || !call(&m)) break;
        if (m.op == READ_PIXELS && m.a[1] == WIDTH) {
            if (!pixels) pixels = malloc(WIDTH*HEIGHT*4);
            if (!pixels || m.a[0] != lines || m.a[2] > HEIGHT-lines) break;
            memcpy(pixels + lines*WIDTH, m.data, m.size);
            lines += m.a[2];
            if (lines == HEIGHT) {
                posted = preview(window, pixels);
                // Withhold the last readback reply if the phone could not post.
                if (!posted) break;
            }
        }
        if (!transfer(fd, &m, header + m.size, true)) break;
    }
    LOG("commands=%u last=%u lines=%u posted=%d gl=%#x", commands, m.op, lines, posted,
        context ? glGetError() : 0);
    direct_close(direct);
    free(pixels);
    if (window) ANativeWindow_release(window);
    if (display) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface) eglDestroySurface(display, surface);
        if (context) eglDestroyContext(display, context);
        eglReleaseThread();
    }
    context = EGL_NO_CONTEXT; surface = EGL_NO_SURFACE; display = EGL_NO_DISPLAY;
    pthread_mutex_unlock(&session);
    return posted;
}
#endif

#endif

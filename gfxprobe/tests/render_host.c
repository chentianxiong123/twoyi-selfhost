// Execute the guest RenderEngine's GLES calls in one real host context.
#include "render_wire.h"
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
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "ACRender", __VA_ARGS__)
#else
#define LOG(...) fprintf(stderr, __VA_ARGS__)
#endif

static EGLDisplay display;
static EGLConfig config;
static EGLContext context;
static EGLSurface surface;
static float attributes[8][256][4];
static unsigned counts[8], enabled;

static bool vertices_available(unsigned count) {
    for (unsigned i = 0; i < 8; ++i)
        if ((enabled & (1u << i)) && counts[i] < count) return false;
    return true;
}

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
    enabled = 0;
    memset(counts, 0, sizeof(counts));
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, attrs);
    surface = eglCreatePbufferSurface(display, config, size);
    if (!context || !surface || !eglMakeCurrent(display, surface, surface, context)) return false;
    LOG("Render host: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    return true;
}

// Use the host EGL image implementation for samplerExternalOES. Keep the
// external texture binding intact while creating its source on GL_TEXTURE_2D.
static bool import_external(unsigned w, unsigned h, const void *pixels) {
    PFNEGLCREATEIMAGEKHRPROC create = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC destroy = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!create || !destroy || !bind) return false;
#ifdef __ANDROID__
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    AHardwareBuffer_Desc desc = {.width=w, .height=h, .layers=1, .format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN};
    AHardwareBuffer *ahb;
    if (!client || AHardwareBuffer_allocate(&desc, &ahb)) return false;
    AHardwareBuffer_describe(ahb, &desc);
    void *dst;
    EGLImageKHR img = EGL_NO_IMAGE_KHR;
    if (!AHardwareBuffer_lock(ahb, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, NULL, &dst)) {
        for (unsigned y = 0; y < h; ++y)
            memcpy((uint8_t *)dst + y*desc.stride*4, (const uint8_t *)pixels + y*w*4, w*4);
        if (!AHardwareBuffer_unlock(ahb, NULL))
            img = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client(ahb), NULL);
    }
    if (img) { bind(GL_TEXTURE_EXTERNAL_OES, img); destroy(display, img); }
    AHardwareBuffer_release(ahb);
#else
    GLuint source;
    GLint previous;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    glGenTextures(1, &source);
    glBindTexture(GL_TEXTURE_2D, source);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    const EGLint attrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    EGLImageKHR img = create(display, context, EGL_GL_TEXTURE_2D_KHR,
                             (EGLClientBuffer)(uintptr_t)source, attrs);
    glBindTexture(GL_TEXTURE_2D, previous);
    if (img) { bind(GL_TEXTURE_EXTERNAL_OES, img); destroy(display, img); }
    glDeleteTextures(1, &source);
#endif
    return img && glGetError() == GL_NO_ERROR;
}

static float as_float(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static bool call(RenderMessage *m) {
    uint32_t *a = m->a, n = m->size;
    char *s = (char *)m->data;
    GLint i[16] = {0};
    m->size = 0;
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
        case GL_STRING: {
            const char *text = (const char *)glGetString(a[0]);
            if (text) {
                if (strlen(text) >= RENDER_BYTES) return false;
                m->size = strlen(text) + 1; memcpy(s, text, m->size);
            }
            break;
        }
        case GET_INTEGER:
            switch (a[0]) {
                case GL_MAX_TEXTURE_SIZE: case GL_MAX_VIEWPORT_DIMS: case GL_MAX_RENDERBUFFER_SIZE:
                case GL_FRAMEBUFFER_BINDING: case GL_TEXTURE_BINDING_2D: case GL_MAX_TEXTURE_IMAGE_UNITS:
                case GL_MAX_VERTEX_ATTRIBS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: break;
                default: fprintf(stderr, "Unsupported integer 0x%x\n", a[0]); return false;
            }
            glGetIntegerv(a[0], i); a[0] = i[0]; a[1] = i[1]; break;
        case ERROR: a[0] = glGetError(); break;
        case GEN_TEXTURE: glGenTextures(1, a); break;
        case GEN_FBO: glGenFramebuffers(1, a); break;
        case DEL_TEXTURE: glDeleteTextures(1, a); break;
        case DEL_FBO: glDeleteFramebuffers(1, a); break;
        case BIND_TEXTURE: glBindTexture(a[0], a[1]); break;
        case BIND_FBO: glBindFramebuffer(a[0], a[1]); break;
        case TEX_PARAM: glTexParameteri(a[0], a[1], a[2]); break;
        case TEX_ALLOC:
            if (a[0] > 4096 || a[1] > 4096) return false;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, a[0], a[1], 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL); break;
        case FBO_TEX: glFramebufferTexture2D(a[0], a[1], a[2], a[3], a[4]); break;
        case FBO_CHECK: a[0] = glCheckFramebufferStatus(a[0]); break;
        case CLEAR_COLOR: glClearColor(as_float(a[0]), as_float(a[1]), as_float(a[2]), as_float(a[3])); break;
        case CLEAR: glClear(a[0]); break;
        case VIEWPORT: glViewport(a[0], a[1], a[2], a[3]); break;
        case ENABLE: glEnable(a[0]); break;
        case DISABLE: glDisable(a[0]); break;
        case BLEND: glBlendFunc(a[0], a[1]); break;
        case BLEND_SEPARATE: glBlendFuncSeparate(a[0], a[1], a[2], a[3]); break;
        case SCISSOR: glScissor(a[0], a[1], a[2], a[3]); break;
        case ACTIVE_TEXTURE: glActiveTexture(a[0]); break;
        case FINISH: glFinish(); break;
        case FLUSH: glFlush(); break;
        case CREATE_PROGRAM: a[0] = glCreateProgram(); break;
        case CREATE_SHADER: a[0] = glCreateShader(a[0]); break;
        case SOURCE: {
            const char *src = s;
            GLint len = n; glShaderSource(a[0], 1, &src, &len); break;
        }
        case COMPILE: glCompileShader(a[0]); break;
        case ATTACH: glAttachShader(a[0], a[1]); break;
        case DETACH: glDetachShader(a[0], a[1]); break;
        case LINK: glLinkProgram(a[0]); break;
        case USE: glUseProgram(a[0]); break;
        case DELETE_PROGRAM: glDeleteProgram(a[0]); break;
        case DELETE_SHADER: glDeleteShader(a[0]); break;
        case SHADER_INT: glGetShaderiv(a[0], a[1], i); a[0] = i[0]; break;
        case PROGRAM_INT: glGetProgramiv(a[0], a[1], i); a[0] = i[0]; break;
        case SHADER_LOG: glGetShaderInfoLog(a[0], RENDER_BYTES, i, s); m->size = i[0]; break;
        case PROGRAM_LOG: glGetProgramInfoLog(a[0], RENDER_BYTES, i, s); m->size = i[0]; break;
        case BIND_ATTRIB: case ATTRIB: case UNIFORM:
            if (!n || s[n-1]) return false;
            if (m->op == BIND_ATTRIB) glBindAttribLocation(a[0], a[1], s);
            else a[0] = m->op == ATTRIB ? glGetAttribLocation(a[0], s) : glGetUniformLocation(a[0], s);
            break;
        case UNIFORM_1I: glUniform1i(a[0], a[1]); break;
        case UNIFORM_1F: glUniform1f(a[0], as_float(a[1])); break;
        case UNIFORM_4F: glUniform4f(a[0], as_float(a[1]), as_float(a[2]), as_float(a[3]), as_float(a[4])); break;
        case MATRIX_4: {
            float matrix[16]; if (n != sizeof(matrix)) return false;
            memcpy(matrix, s, n); glUniformMatrix4fv(a[0], 1, a[1], matrix); break;
        }
        case ENABLE_ATTRIB: case DISABLE_ATTRIB:
            if (a[0] >= 8) return false;
            if (m->op == ENABLE_ATTRIB) {
                enabled |= 1u << a[0]; glEnableVertexAttribArray(a[0]);
            } else {
                enabled &= ~(1u << a[0]); glDisableVertexAttribArray(a[0]);
            }
            break;
        case VERTEX:
            if (a[0] >= 8 || a[1] < 1 || a[1] > 4 || n > sizeof(attributes[0])) return false;
            unsigned stride = a[1] * sizeof(float);
            if (n % stride || n / stride > 256) return false;
            counts[a[0]] = n / stride;
            memcpy(attributes[a[0]], s, n);
            glVertexAttribPointer(a[0], a[1], GL_FLOAT, GL_FALSE, 0, attributes[a[0]]); break;
        case DRAW_ARRAYS:
            if (a[1] > 256 || !vertices_available(a[1])) return false;
            glDrawArrays(a[0], 0, a[1]); break;
        case DRAW_ELEMENTS:
            if (a[1] > 1024 || n != a[1] * 2) return false;
            for (unsigned k = 0; k < n; k += 2) if (m->data[k+1] || !vertices_available(m->data[k]+1)) return false;
            glDrawElements(a[0], a[1], GL_UNSIGNED_SHORT, s); break;
        case PIXEL_STORE:
            if ((a[0] != GL_PACK_ALIGNMENT && a[0] != GL_UNPACK_ALIGNMENT) || a[1] != 4) return false;
            glPixelStorei(a[0], a[1]); break;
        case IMPORT_EXTERNAL:
            if (!a[0] || !a[1] || a[0] > 64 || a[1] > 64 || n != a[0]*a[1]*4) return false;
            return import_external(a[0], a[1], s);
        case READ_PIXELS:
            if (!a[1] || a[1] > 4096 || !a[2] || a[2] > RENDER_BYTES/(4*a[1])) return false;
            m->size = a[1]*a[2]*4;
            glReadPixels(0, a[0], a[1], a[2], GL_RGBA, GL_UNSIGNED_BYTE, s);
            if (glGetError() != GL_NO_ERROR) return false;
            break;
        default: return false;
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
    uint32_t *pixels = malloc(WIDTH*HEIGHT*4);
    RenderMessage m = {0};
    unsigned lines = 0, commands = 0;
    bool posted = false;
    const size_t header = offsetof(RenderMessage, data);
    struct timeval limit = {.tv_sec = 12};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    while (window && pixels && commands < 8192 && transfer(fd, &m, header, false)) {
        ++commands;
        if (m.size > RENDER_BYTES || !transfer(fd, m.data, m.size, false) || !call(&m)) break;
        if (m.op == READ_PIXELS && m.a[1] == WIDTH) {
            if (m.a[0] != lines || m.a[2] > HEIGHT-lines) break;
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

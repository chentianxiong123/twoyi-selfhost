// Android vendor EGL driver for the single-context GLES RenderEngine slice.
// Seal a direct display target or read back the host FBO into guest gralloc
// before returning from finish or detaching the output texture.
#define _GNU_SOURCE
#define EGL_EGLEXT_PROTOTYPES 1
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#ifndef AC_DIRECT_GLES
#include <nativebase/nativebase.h>
#include "window_handle.h"
#endif
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/mman.h>
#include <unistd.h>
#include "frame_protocol.h"
#include "render_wire.h"

static _Thread_local RenderMessage reply;

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static int channel = -1;
static void fail(const char *what) {
    fprintf(stderr, "Render driver: %s\n", what); abort();
}
static uint32_t rpc_fd(RenderMessage *request, int fd) {
    const ssize_t header = offsetof(RenderMessage, data);
    ssize_t size = header + request->size;
    pthread_mutex_lock(&mutex);
    if (!send_rights(channel, request, size, &fd, fd >= 0)) fail("send");
    ssize_t got = TEMP_FAILURE_RETRY(recv(channel, &reply, sizeof(reply), MSG_TRUNC));
    pthread_mutex_unlock(&mutex);
    if (got < header || reply.op != request->op || reply.size > RENDER_BYTES || got != header + reply.size)
        fail("invalid reply");
    return reply.a[0];
}
static uint32_t rpc(RenderMessage *request) { return rpc_fd(request, -1); }
#define CALL(code, ...) rpc(&(RenderMessage){.op = code, .a = {__VA_ARGS__}})
static uint32_t payload(unsigned op, unsigned a, unsigned b, const void *data, size_t bytes) {
    RenderMessage m = {.op = op, .a = {a, b}};
    if (bytes > RENDER_BYTES) fail("oversized command");
    m.size = bytes; memcpy(m.data, data, bytes); return rpc(&m);
}
static uint32_t bits(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
#ifdef AC_DIRECT_GLES
// The standalone guest borrows imported gralloc handles for one draw at a time.
void ac_render_channel(int fd) { channel = fd; }
#else
static _Thread_local EGLint error = EGL_SUCCESS;
static bool direct_targets;
static char display, config, ctx, pbuffer;
static _Thread_local EGLContext current;
static EGLBoolean bad(EGLint why) { error = why; return EGL_FALSE; }
EGLint eglGetError(void) { EGLint e = error; error = EGL_SUCCESS; return e; }
EGLDisplay eglGetDisplay(EGLNativeDisplayType id) { return id == EGL_DEFAULT_DISPLAY ? &display : NULL; }
EGLBoolean eglInitialize(EGLDisplay d, EGLint *major, EGLint *minor) {
    const char *fd = getenv("AC_RENDER_FD");
    if (d != &display) return bad(EGL_BAD_DISPLAY);
    if (channel < 0) {
        if (fd) channel = atoi(fd);
        else {
            // Zygote children connect after specialization. Never inherit SF's
            // socket, command stream, mutex or GLES namespace across a fork.
            struct sockaddr_un addr = {.sun_family=AF_UNIX, .sun_path="/dev/socket/app_gpu"};
            int app = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
            if (app < 0) return bad(EGL_NOT_INITIALIZED);
            if (connect(app, (struct sockaddr *)&addr, sizeof(addr))) {
                close(app); return bad(EGL_NOT_INITIALIZED);
            }
            channel = app;
            fprintf(stderr, "Render driver: app channel pid=%d\n", getpid());
        }
    }
    direct_targets = getenv("AC_RENDER_DIRECT") != NULL;
    if (!CALL(INIT, 0)) return bad(EGL_NOT_INITIALIZED);
    if (major) *major = 1;
    if (minor) *minor = 4;
    return EGL_TRUE;
}
EGLBoolean eglTerminate(EGLDisplay d) { return d == &display; }
const char *eglQueryString(EGLDisplay d, EGLint name) {
    if (!d && name == EGL_EXTENSIONS) return "";
    switch (name) {
        case EGL_VENDOR: return "AndroidContainer";
        case EGL_VERSION: return "1.4 AndroidContainer";
        case EGL_CLIENT_APIS: return "OpenGL_ES";
        case EGL_EXTENSIONS: return "EGL_KHR_fence_sync EGL_KHR_image_base EGL_ANDROID_image_native_buffer EGL_ANDROID_framebuffer_target";
        default: bad(EGL_BAD_PARAMETER); return NULL;
    }
}
EGLBoolean eglGetConfigs(EGLDisplay d, EGLConfig *out, EGLint cap, EGLint *count) {
    if (d != &display || !count || cap < 0) return bad(EGL_BAD_PARAMETER);
    *count = !out || cap ? 1 : 0;
    if (out && cap) out[0] = &config;
    return EGL_TRUE;
}
EGLBoolean eglGetConfigAttrib(EGLDisplay d, EGLConfig c, EGLint key, EGLint *v) {
    if (d != &display || c != &config || !v) return bad(EGL_BAD_CONFIG);
    switch (key) {
        case EGL_NATIVE_VISUAL_ID: *v = FORMAT_RGBA8888; break;
        case EGL_FRAMEBUFFER_TARGET_ANDROID: *v = EGL_TRUE; break;
        case EGL_RECORDABLE_ANDROID: *v = EGL_FALSE; break;
        case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: *v = EGL_OPENGL_ES2_BIT; break;
        case EGL_SURFACE_TYPE: *v = EGL_PBUFFER_BIT; break;
        default: if (!CALL(CONFIG, key)) return bad(EGL_BAD_ATTRIBUTE); *v = reply.a[1];
    }
    return EGL_TRUE;
}
EGLBoolean eglChooseConfig(EGLDisplay d, const EGLint *attrs, EGLConfig *out, EGLint cap, EGLint *count) {
    if (!eglGetConfigs(d, out, cap, count)) return EGL_FALSE;
    for (const EGLint *p = attrs; p && *p != EGL_NONE; p += 2) {
        EGLint v;
        if (p[1] == EGL_DONT_CARE) continue;
        if (!eglGetConfigAttrib(d, &config, *p, &v)) return EGL_FALSE;
        switch (*p) {
            case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: case EGL_SURFACE_TYPE:
                if ((v & p[1]) != p[1]) *count = 0;
                break;
            case EGL_RED_SIZE: case EGL_BLUE_SIZE: case EGL_GREEN_SIZE: case EGL_ALPHA_SIZE:
            case EGL_DEPTH_SIZE: case EGL_STENCIL_SIZE: case EGL_BUFFER_SIZE:
                if (v < p[1]) *count = 0;
                break;
            default: if (v != p[1]) *count = 0;
        }
    }
    return EGL_TRUE;
}
EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *attrs) {
    if (d != &display || c != &config || share) { bad(EGL_BAD_MATCH); return NULL; }
    for (const EGLint *p = attrs; p && *p != EGL_NONE; p += 2)
        if (*p == EGL_CONTEXT_CLIENT_VERSION && p[1] != 2) { bad(EGL_BAD_MATCH); return NULL; }
    if (!CALL(CONTEXT, 0)) { bad(EGL_BAD_ALLOC); return NULL; }
    return &ctx;
}
EGLBoolean eglQueryContext(EGLDisplay d, EGLContext c, EGLint key, EGLint *v) {
    if (d != &display || c != &ctx || !v) return bad(EGL_BAD_CONTEXT);
    if (key == EGL_CONTEXT_CLIENT_VERSION) *v = 2;
    else if (key == EGL_CONTEXT_CLIENT_TYPE) *v = EGL_OPENGL_ES_API;
    else if (key == EGL_CONFIG_ID) return eglGetConfigAttrib(d, &config, key, v);
    else return bad(EGL_BAD_ATTRIBUTE);
    return EGL_TRUE;
}
EGLBoolean eglDestroyContext(EGLDisplay d, EGLContext c) {
    if (d != &display || c != &ctx) return bad(EGL_BAD_CONTEXT);
    CALL(FINISH_CONTEXT, 0); current = NULL; return EGL_TRUE;
}
EGLSurface eglCreatePbufferSurface(EGLDisplay d, EGLConfig c, const EGLint *attrs) {
    if (d != &display || c != &config) { bad(EGL_BAD_CONFIG); return NULL; }
    for (const EGLint *p = attrs; p && *p != EGL_NONE; p += 2)
        if ((*p == EGL_WIDTH || *p == EGL_HEIGHT) && p[1] != 1) { bad(EGL_BAD_MATCH); return NULL; }
    return &pbuffer;
}
EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface s) { return d == &display && s == &pbuffer; }
EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext c) {
    if (d != &display || draw != read || (c ? c != &ctx || draw != &pbuffer : draw != NULL))
        return bad(EGL_BAD_MATCH);
    current = c; return EGL_TRUE;
}
EGLContext eglGetCurrentContext(void) { return current; }
EGLSurface eglGetCurrentSurface(EGLint which) { (void)which; return current ? &pbuffer : NULL; }
EGLDisplay eglGetCurrentDisplay(void) { return current ? &display : NULL; }
EGLBoolean eglReleaseThread(void) { current = NULL; return EGL_TRUE; }
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name) {
#define EXT(fn) if (!strcmp(name, #fn)) return (__eglMustCastToProperFunctionPointerType)fn
    EXT(eglCreateSyncKHR); EXT(eglDestroySyncKHR); EXT(eglClientWaitSyncKHR); EXT(eglGetSyncAttribKHR);
    EXT(eglCreateImageKHR); EXT(eglDestroyImageKHR); EXT(glEGLImageTargetTexture2DOES);
    return NULL;
}

#endif
static GLuint texture, framebuffer, output_tex, output_fbo;
static bool dirty;
#ifdef AC_DIRECT_GLES
static unsigned output_slot = UINT32_MAX;
static void writeback(void) {
    if (!dirty) return;
    if (!output_fbo || output_fbo != framebuffer || output_slot >= POOL_SIZE) fail("unbound target");
    CALL(SEAL_TARGET, output_slot, output_fbo, output_tex);
    dirty = false;
    output_slot = UINT32_MAX;
}
#else
typedef struct { ClientHandle pixels; int lease; } GuestImage;
static ClientHandle output = {.fd = -1};
static void writeback(void) {
    if (!dirty || output.fd < 0 || !output_fbo || output_fbo != framebuffer) return;
    BufferInfo b = output.info;
    if (direct_targets && b.slot < SLOT_COUNT) {
        CALL(SEAL_TARGET, b.slot, output_fbo, output_tex);
        dirty = false;
        return;
    }
    if (direct_targets && window_slot(b.slot)) {
        CALL(SEAL_WINDOW_TARGET, b.slot, output_fbo, output_tex);
        dirty = false;
        return;
    }
    size_t bytes = b.stride * b.height * 4;
    uint32_t *dst = mmap(NULL, bytes, PROT_WRITE, MAP_SHARED, output.fd, 0);
    if (dst == MAP_FAILED) fail("map target");
    for (unsigned y = 0; y < b.height;) {
        unsigned lines = RENDER_BYTES / (4 * b.width);
        if (lines > b.height - y) lines = b.height - y;
        CALL(READ_PIXELS, y, b.width, lines);
        if (reply.size != lines * b.width * 4) fail("short readback");
        for (unsigned k = 0; k < lines; ++k)
            memcpy(dst + (y+k)*b.stride, reply.data + k*b.width*4, b.width*4);
        y += lines;
    }
    fprintf(stderr, "Render driver: wrote %ux%u slot %u, center=%08x\n", b.width, b.height,
            b.slot, dst[b.height/2*b.stride + b.width/2]);
    munmap(dst, bytes); dirty = false;
}
EGLImageKHR eglCreateImageKHR(EGLDisplay d, EGLContext c, EGLenum type, EGLClientBuffer buffer,
                              const EGLint *attrs) {
    (void)attrs;
    ANativeWindowBuffer *b = buffer;
    ClientHandle h;
    if (d != &display || c || type != EGL_NATIVE_BUFFER_ANDROID || !b ||
        b->common.magic != ANDROID_NATIVE_BUFFER_MAGIC || !unpack_graphic_handle(b->handle,&h)) {
        bad(EGL_BAD_PARAMETER); return NULL;
    }
    struct stat st;
    bool scratch = h.info.slot == UINT32_MAX && h.info.width && h.info.width <= 64 && h.info.height && h.info.height <= 64;
    bool panel = h.info.slot == PANEL_SLOT && panel_size(h.info.width,h.info.height) && h.info.stride == h.info.width;
    bool window = window_slot(h.info.slot) && panel_size(h.info.width,h.info.height);
    if ((!scratch && !panel && !window && (h.info.width != WIDTH || h.info.height != HEIGHT)) || h.info.stride < h.info.width ||
        h.info.stride > 16384 || ((panel || window_slot(h.info.slot)) ? !window_format(h.info.format) :
        h.info.format != FORMAT_RGBA8888) || fstat(h.fd, &st) ||
        st.st_size < (off_t)h.info.stride * h.info.height * 4) { bad(EGL_BAD_MATCH); return NULL; }
    GuestImage *image = malloc(sizeof(*image));
    if (!image || (h.fd = dup(h.fd)) < 0) { free(image); bad(EGL_BAD_ALLOC); return NULL; }
    image->pixels = h;
    image->lease = -1;
    if (window_slot(h.info.slot) && (image->lease = dup(b->handle->data[1])) < 0) {
        close(h.fd); free(image); bad(EGL_BAD_ALLOC); return NULL;
    }
    return image;
}
EGLBoolean eglDestroyImageKHR(EGLDisplay d, EGLImageKHR image) {
    if (d != &display || !image) return bad(EGL_BAD_PARAMETER);
    GuestImage *h = image;
    if (h->lease >= 0) close(h->lease);
    close(h->pixels.fd); free(h); return EGL_TRUE;
}
#endif
void glEGLImageTargetTexture2DOES(GLenum target, GLeglImageOES image) {
#ifndef AC_DIRECT_GLES
    if (target == GL_TEXTURE_EXTERNAL_OES && image) {
        ClientHandle *h = image;
        BufferInfo b = h->info;
        if (b.slot == PANEL_SLOT && direct_targets) {
            RenderMessage m = {.op=IMPORT_PANEL, .a={b.width,b.height,b.format}};
            rpc_fd(&m,h->fd);
            return;
        }
        if (window_slot(b.slot)) {
            if (!direct_targets || !panel_size(b.width,b.height)) fail("window layout");
            RenderMessage m = {.op=IMPORT_WINDOW, .a={b.slot,b.width,b.height,b.stride,b.format}};
            rpc_fd(&m,h->fd);
            return;
        }
        if (b.width > 64 || b.height > 64 || b.stride != b.width) fail("external layout");
        size_t bytes = b.width * b.height * 4;
        void *src = mmap(NULL, bytes, PROT_READ, MAP_SHARED, h->fd, 0);
        if (src == MAP_FAILED) fail("map input");
        payload(IMPORT_EXTERNAL, b.width, b.height, src, bytes);
        munmap(src, bytes);
        return;
    }
#endif
    if (target != GL_TEXTURE_2D || !texture || !image) fail("unsupported image binding");
    writeback();
    output_tex = texture;
#ifdef AC_DIRECT_GLES
    output_slot = ((ClientHandle *)image)->info.slot;
    if (output_slot >= POOL_SIZE) fail("invalid slot");
    CALL(BIND_TARGET, output_slot, texture);
#else
    if (output.fd >= 0) close(output.fd);
    output = *(ClientHandle *)image;
    output.fd = dup(output.fd); if (output.fd < 0) fail("retain image");
    if (direct_targets && output.info.slot < SLOT_COUNT)
        CALL(BIND_TARGET, output.info.slot, texture);
    else if (direct_targets && window_slot(output.info.slot)) {
        BufferInfo b = output.info;
        RenderMessage m = {.op=BIND_WINDOW_TARGET, .a={b.slot,b.width,b.height,b.stride,b.format,texture}};
        rpc_fd(&m,output.fd);
    }
    else CALL(TEX_ALLOC, output.info.width, output.info.height);
#endif
}
const GLubyte *glGetString(GLenum key) {
    static GLubyte *strings[3];
    if (key == GL_EXTENSIONS) return (const GLubyte *)"GL_OES_EGL_image GL_OES_EGL_image_external";
    if (key == GL_VERSION) return (const GLubyte *)"OpenGL ES 2.0 AndroidContainer";
    int idx = key == GL_VENDOR ? 0 : key == GL_RENDERER ? 1 : 2;
    if (!strings[idx]) {
        CALL(GL_STRING, key);
        if (!reply.size || reply.data[reply.size-1]) return NULL;
        strings[idx] = (GLubyte *)strdup((char *)reply.data);
    }
    return strings[idx];
}
void glGetIntegerv(GLenum k, GLint *v) { *v = CALL(GET_INTEGER, k); if (k == GL_MAX_VIEWPORT_DIMS) v[1] = reply.a[1]; }
GLenum glGetError(void) { return CALL(ERROR, 0); }
void glGenTextures(GLsizei n, GLuint *v) { while (n-- > 0) *v++ = CALL(GEN_TEXTURE, 0); }
void glGenFramebuffers(GLsizei n, GLuint *v) { while (n-- > 0) *v++ = CALL(GEN_FBO, 0); }
void glDeleteTextures(GLsizei n, const GLuint *v) { while (n-- > 0) { CALL(DEL_TEXTURE, *v); v++; } }
void glDeleteFramebuffers(GLsizei n, const GLuint *v) { while (n-- > 0) { CALL(DEL_FBO, *v); v++; } }
void glBindTexture(GLenum t, GLuint v) { if (t == GL_TEXTURE_2D) texture = v; CALL(BIND_TEXTURE, t,v); }
void glBindFramebuffer(GLenum t, GLuint v) { writeback(); framebuffer = v; CALL(BIND_FBO,t,v); }
void glTexParameteri(GLenum t, GLenum k, GLint v) { CALL(TEX_PARAM,t,k,v); }
#ifndef AC_DIRECT_GLES
// RenderEngine uploads a small alpha lookup texture and replaces its output
// image with a 1x1 RGB texture after use. Only default unpack alignment is
// supported. Do not transmit padding bytes from the caller's storage.
void glTexImage2D(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h,
                  GLint border, GLenum format, GLenum type, const void *pixels) {
    unsigned bpp = format == GL_ALPHA ? 1 : format == GL_RGB ? 3 : format == GL_RGBA ? 4 : 0;
    if (target != GL_TEXTURE_2D || level || border || (GLenum)internal != format || !bpp ||
        type != GL_UNSIGNED_BYTE || !pixels || w <= 0 || h <= 0 || w > 4096 || h > 4096)
        fail("unsupported texture upload");
    unsigned row = w*bpp, stride = (row+3u) & ~3u;
    if ((unsigned)h > RENDER_BYTES/stride) fail("oversized texture upload");
    if (texture && texture == output_tex) {
        writeback();
        if (output.fd >= 0) close(output.fd);
        output.fd = -1;
        output_tex = output_fbo = 0;
    }
    RenderMessage msg = {.op = TEX_IMAGE, .a = {w, h, format}, .size = stride*h};
    for (int y = 0; y < h; ++y)
        memcpy(msg.data + y*stride, (const uint8_t *)pixels + y*stride, row);
    rpc(&msg);
}
#endif
void glFramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint v, GLint level) {
    writeback(); output_fbo = v && v == output_tex ? framebuffer : 0; CALL(FBO_TEX,t,a,tt,v,level);
}
GLenum glCheckFramebufferStatus(GLenum t) { return CALL(FBO_CHECK,t); }
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { CALL(CLEAR_COLOR,bits(r),bits(g),bits(b),bits(a)); }
void glClear(GLbitfield m) { CALL(CLEAR,m); dirty = true; }
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { CALL(VIEWPORT,x,y,w,h); }
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { CALL(SCISSOR,x,y,w,h); }
void glEnable(GLenum k) { CALL(ENABLE,k); }
void glDisable(GLenum k) { CALL(DISABLE,k); }
void glBlendFunc(GLenum a, GLenum b) { CALL(BLEND,a,b); }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { CALL(BLEND_SEPARATE,a,b,c,d); }
void glActiveTexture(GLenum t) { CALL(ACTIVE_TEXTURE,t); }
void glPixelStorei(GLenum k, GLint v) { CALL(PIXEL_STORE,k,v); }
void glFinish(void) { CALL(FINISH,0); writeback(); }
void glFlush(void) {
#ifdef AC_DIRECT_GLES
    writeback(); // Seal before returning the channel to the local fence exporter.
    CALL(FLUSH,0);
#else
    CALL(FLUSH,0); writeback();
#endif
}
GLuint glCreateProgram(void) { return CALL(CREATE_PROGRAM,0); }
GLuint glCreateShader(GLenum t) { return CALL(CREATE_SHADER,t); }
void glShaderSource(GLuint shader, GLsizei count, const GLchar *const *src, const GLint *len) {
    RenderMessage msg = {.op = SOURCE, .a = {shader}};
    for (int i = 0; i < count; ++i) {
        size_t n = !len || len[i] < 0 ? strlen(src[i]) : (size_t)len[i];
        if (n > RENDER_BYTES - msg.size) fail("oversized shader");
        memcpy(msg.data + msg.size, src[i], n); msg.size += n;
    }
    rpc(&msg);
}
void glCompileShader(GLuint s) { CALL(COMPILE,s); }
void glAttachShader(GLuint p, GLuint s) { CALL(ATTACH,p,s); }
void glDetachShader(GLuint p, GLuint s) { CALL(DETACH,p,s); }
void glLinkProgram(GLuint p) { CALL(LINK,p); }
void glUseProgram(GLuint p) { CALL(USE,p); }
void glDeleteShader(GLuint s) { CALL(DELETE_SHADER,s); }
void glDeleteProgram(GLuint p) { CALL(DELETE_PROGRAM,p); }
void glGetShaderiv(GLuint s, GLenum k, GLint *v) { *v = CALL(SHADER_INT,s,k); }
void glGetProgramiv(GLuint p, GLenum k, GLint *v) { *v = CALL(PROGRAM_INT,p,k); }
static void log_text(GLsizei cap, GLsizei *n, GLchar *text) {
    unsigned size = cap > 0 && reply.size < (unsigned)cap ? reply.size : cap > 0 ? (unsigned)cap-1 : 0;
    if (cap > 0) { memcpy(text, reply.data, size); text[size] = 0; }
    if (n) *n = size;
}
void glGetShaderInfoLog(GLuint s, GLsizei cap, GLsizei *n, GLchar *text) { CALL(SHADER_LOG,s); log_text(cap,n,text); }
void glGetProgramInfoLog(GLuint p, GLsizei cap, GLsizei *n, GLchar *text) { CALL(PROGRAM_LOG,p); log_text(cap,n,text); }
void glBindAttribLocation(GLuint p, GLuint i, const GLchar *s) { payload(BIND_ATTRIB,p,i,s,strlen(s)+1); }
GLint glGetAttribLocation(GLuint p, const GLchar *s) { return payload(ATTRIB,p,0,s,strlen(s)+1); }
GLint glGetUniformLocation(GLuint p, const GLchar *s) { return payload(UNIFORM,p,0,s,strlen(s)+1); }
void glUniform1i(GLint l, GLint a) { CALL(UNIFORM_1I,l,a); }
void glUniform1f(GLint l, GLfloat a) { CALL(UNIFORM_1F,l,bits(a)); }
void glUniform4f(GLint l, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { CALL(UNIFORM_4F,l,bits(x),bits(y),bits(z),bits(w)); }
void glUniform4fv(GLint l, GLsizei n, const GLfloat *v) {
    if (n != 1) fail("uniform array");
    glUniform4f(l,v[0],v[1],v[2],v[3]);
}
void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean transpose, const GLfloat *v) {
    if (n != 1) fail("matrix array");
    payload(MATRIX_4,l,transpose,v,16*sizeof(float));
}

// RenderEngine uses client-side interleaved float arrays. The pointer is only
// valid at draw time; compact each enabled attribute before crossing processes.
static struct { const uint8_t *ptr; unsigned size, stride; bool enabled; } inputs[8];
void glEnableVertexAttribArray(GLuint i) {
    if (i >= 8) fail("attribute index");
    inputs[i].enabled = true; CALL(ENABLE_ATTRIB,i);
}
void glDisableVertexAttribArray(GLuint i) {
    if (i >= 8) fail("attribute index");
    inputs[i].enabled = false; CALL(DISABLE_ATTRIB,i);
}
void glVertexAttribPointer(GLuint i, GLint n, GLenum type, GLboolean norm, GLsizei stride, const void *ptr) {
    if (i >= 8 || n < 1 || n > 4 || type != GL_FLOAT || norm || stride < 0) fail("vertex format");
    inputs[i].ptr = ptr; inputs[i].size = n;
    inputs[i].stride = stride ? (unsigned)stride : n * sizeof(float);
}
static void vertices(unsigned first, unsigned count) {
    if (count > 256) fail("vertex count");
    for (unsigned i = 0; i < 8; ++i) {
        if (!inputs[i].enabled) continue;
        if (!inputs[i].ptr) fail("missing client array");
        float packed[256*4];
        unsigned n = inputs[i].size;
        for (unsigned k = 0; k < count; ++k)
            memcpy(packed + k*n, inputs[i].ptr + (size_t)(first+k)*inputs[i].stride, n*sizeof(float));
        payload(VERTEX,i,n,packed,n*count*sizeof(float));
    }
}
void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (first < 0) fail("vertex offset");
    vertices(first,count); CALL(DRAW_ARRAYS,mode,count); dirty = true;
}
void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *ptr) {
    if (type != GL_UNSIGNED_SHORT || count < 0 || count > 1024 || !ptr) fail("index format");
    const uint16_t *indices = ptr;
    unsigned max = 0;
    for (int i = 0; i < count; ++i) if (indices[i] > max) max = indices[i];
    vertices(0,max+1); payload(DRAW_ELEMENTS,mode,count,ptr,count*2); dirty = true;
}

#ifndef AC_DIRECT_GLES
// The readback transport is synchronous. Complete the host commands and copy
// the rendered pixels before publishing a signaled KHR fence, never a sync fd.
EGLSyncKHR eglCreateSyncKHR(EGLDisplay d, EGLenum type, const EGLint *attrs) {
    if (d != &display || !current || type != EGL_SYNC_FENCE_KHR || (attrs && *attrs != EGL_NONE)) {
        bad(EGL_BAD_MATCH); return EGL_NO_SYNC_KHR;
    }
    glFinish();
    EGLSyncKHR sync = malloc(1);
    if (!sync) bad(EGL_BAD_ALLOC);
    return sync;
}
EGLBoolean eglDestroySyncKHR(EGLDisplay d, EGLSyncKHR sync) {
    if (d != &display || !sync) return bad(EGL_BAD_PARAMETER);
    free(sync); return EGL_TRUE;
}
EGLint eglClientWaitSyncKHR(EGLDisplay d, EGLSyncKHR sync, EGLint flags, EGLTimeKHR timeout) {
    (void)timeout;
    if (d != &display || !sync || (flags & ~EGL_SYNC_FLUSH_COMMANDS_BIT_KHR)) return bad(EGL_BAD_PARAMETER);
    return EGL_CONDITION_SATISFIED_KHR;
}
EGLBoolean eglGetSyncAttribKHR(EGLDisplay d, EGLSyncKHR sync, EGLint key, EGLint *v) {
    if (d != &display || !sync || !v) return bad(EGL_BAD_PARAMETER);
    switch (key) {
        case EGL_SYNC_TYPE_KHR: *v = EGL_SYNC_FENCE_KHR; break;
        case EGL_SYNC_STATUS_KHR: *v = EGL_SIGNALED_KHR; break;
        case EGL_SYNC_CONDITION_KHR: *v = EGL_SYNC_PRIOR_COMMANDS_COMPLETE_KHR; break;
        default: return bad(EGL_BAD_ATTRIBUTE);
    }
    return EGL_TRUE;
}
#endif

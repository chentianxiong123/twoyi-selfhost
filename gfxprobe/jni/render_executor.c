// GLES command executor shared by the APK's AHB path and the SF test endpoints.
#define _GNU_SOURCE
#include "render_executor.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/hardware_buffer.h>
#endif

static _Thread_local float attributes[8][256][4];
static _Thread_local unsigned counts[8], enabled;

static bool vertices_available(unsigned count) {
    for (unsigned i = 0; i < 8; ++i)
        if ((enabled & (1u << i)) && counts[i] < count) return false;
    return true;
}

void render_reset(void) {
    enabled = 0;
    memset(counts, 0, sizeof(counts));
}

// Use the host EGL image implementation for samplerExternalOES. Keep the
// external texture binding intact while creating its source on GL_TEXTURE_2D.
bool render_import_external(unsigned w, unsigned h, const void *pixels, bool opaque) {
    EGLDisplay display = eglGetCurrentDisplay();
    PFNEGLCREATEIMAGEKHRPROC create = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC destroy = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!create || !destroy || !bind) return false;
#ifdef __ANDROID__
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    AHardwareBuffer_Desc desc = {.width=w, .height=h, .layers=1,
        .format=opaque ? AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM : AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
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
    if (opaque) return false;
    EGLContext context = eglGetCurrentContext();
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
bool render_gles(RenderMessage *m) {
    uint32_t *a = m->a, n = m->size;
    char *s = (char *)m->data;
    GLint i[16] = {0};
    m->size = 0;
    switch (m->op) {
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
        case TEX_IMAGE: {
            unsigned bpp = a[2] == GL_ALPHA ? 1 : a[2] == GL_RGB ? 3 : a[2] == GL_RGBA ? 4 : 0;
            if (!bpp || !a[0] || !a[1] || a[0] > 4096 || a[1] > 4096 ||
                n != ((a[0]*bpp+3u) & ~3u)*a[1]) return false;
            glTexImage2D(GL_TEXTURE_2D, 0, a[2], a[0], a[1], 0, a[2], GL_UNSIGNED_BYTE, s);
            return glGetError() == GL_NO_ERROR;
        }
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
            return render_import_external(a[0], a[1], s, false);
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

#ifdef __ANDROID__
static bool bind_image(AHardwareBuffer *buffer, GLenum target) {
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFNEGLCREATEIMAGEKHRPROC create = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC destroy = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!client || !create || !destroy || !bind) return false;
    EGLDisplay display = eglGetCurrentDisplay();
    EGLImageKHR image = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client(buffer), NULL);
    if (!image) return false;
    bind(target, image);
    destroy(display, image);
    return glGetError() == GL_NO_ERROR;
}

bool render_bind_ahb(AHardwareBuffer *buffer, unsigned texture) {
    GLint bound;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    return texture && texture == (GLuint)bound && bind_image(buffer, GL_TEXTURE_2D);
}

bool render_sample_ahb(AHardwareBuffer *buffer) {
    GLint bound = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_EXTERNAL_OES, &bound);
    return bound && bind_image(buffer, GL_TEXTURE_EXTERNAL_OES);
}
#endif

bool render_attachment(unsigned fbo, unsigned texture) {
    GLint bound, attachment, type;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    if (!fbo || !texture || (GLuint)bound != fbo ||
        glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &attachment);
    return type == GL_TEXTURE && (GLuint)attachment == texture && glGetError() == GL_NO_ERROR;
}

// DRAW authorizes exactly one backing. The guest selects its own texture and
// FBO, but may not draw until that FBO references the approved image. Once
// sealed only a flush may return control to the native fence exporter.
int render_target(int fd, unsigned slot, BindTarget bind, void *data) {
    const ssize_t header = offsetof(RenderMessage, data);
    RenderMessage m;
    unsigned draws = 0, texture = 0, fbo = 0;
    enum { START, IMPORTED, ATTACHED, READY, SEALED } state = START;
    for (unsigned i = 0; i < 256; ++i) {
        struct pollfd pollfd = {.fd = fd, .events = POLLIN};
        if (TEMP_FAILURE_RETRY(poll(&pollfd, 1, 2000)) != 1) return -1;
        ssize_t bytes = TEMP_FAILURE_RETRY(recv(fd, &m, sizeof(m), MSG_TRUNC));
        if (bytes < header || m.size > RENDER_BYTES || bytes != header + m.size) return -1;
        bool execute = true;
        uint32_t *a = m.a;
        switch (m.op) {
            case GEN_TEXTURE: case GEN_FBO:
                if (state != START || m.size) return -1;
                break;
            case BIND_TEXTURE:
                if (state != START || m.size || a[0] != GL_TEXTURE_2D || !a[1]) return -1;
                texture = a[1]; break;
            case BIND_TARGET:
                if (state != START || m.size || a[0] != slot || !texture || a[1] != texture ||
                    !bind(data, texture)) return -1;
                execute = false; state = IMPORTED; break;
            case BIND_FBO:
                if (state != IMPORTED || m.size || a[0] != GL_FRAMEBUFFER || !a[1]) return -1;
                fbo = a[1]; break;
            case FBO_TEX:
                if (state != IMPORTED || m.size || !fbo || a[0] != GL_FRAMEBUFFER ||
                    a[1] != GL_COLOR_ATTACHMENT0 || a[2] != GL_TEXTURE_2D || a[3] != texture || a[4])
                    return -1;
                state = ATTACHED; break;
            case FBO_CHECK:
                if (state != ATTACHED || m.size || a[0] != GL_FRAMEBUFFER ||
                    !render_attachment(fbo, texture)) return -1;
                a[0] = GL_FRAMEBUFFER_COMPLETE; execute = false; state = READY; break;
            case SEAL_TARGET:
                if (state != READY || !draws || m.size || a[0] != slot || a[1] != fbo ||
                    a[2] != texture || !render_attachment(fbo, texture)) return -1;
                execute = false; state = SEALED; break;
            case FLUSH:
                if (state != SEALED || m.size) return -1;
                break;
            case CLEAR_COLOR: case CLEAR: case VIEWPORT: case ERROR:
            case CREATE_PROGRAM: case CREATE_SHADER: case SOURCE: case COMPILE:
            case ATTACH: case LINK: case USE: case DELETE_PROGRAM: case DELETE_SHADER:
            case SHADER_INT: case PROGRAM_INT: case BIND_ATTRIB: case ATTRIB: case UNIFORM:
            case UNIFORM_1F: case UNIFORM_4F: case ENABLE_ATTRIB: case DISABLE_ATTRIB:
            case VERTEX: case DRAW_ARRAYS: case DRAW_ELEMENTS:
                if (state != READY) return -1;
                break;
            default: return -1;
        }
        if (execute && !render_gles(&m)) return -1;
        if (m.op == DRAW_ARRAYS || m.op == DRAW_ELEMENTS) ++draws;
        if (TEMP_FAILURE_RETRY(send(fd, &m, header + m.size, MSG_NOSIGNAL)) != header + m.size)
            return -1;
        if (m.op == FLUSH) return !glGetError() ? (int)draws : -1;
    }
    return -1;
}

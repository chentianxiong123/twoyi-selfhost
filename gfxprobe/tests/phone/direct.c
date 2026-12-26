// Android-side display for the guest SF test. The render channel can bind and
// finish a target, but only an independently verified HWC present may post it.
#define _GNU_SOURCE
#include "direct.h"
#include "frame_protocol.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/surface_control.h>
#include <errno.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct DirectDisplay {
    AHardwareBuffer *buffers[SLOT_COUNT];
    ASurfaceControl *layer;
    ARect dest;
    int drawing, sealed, visible;
    GLuint texture;
    unsigned sequence;
    atomic_int refs;
    sem_t done;
    int present, release;
    int64_t latch;
};

void direct_close(DirectDisplay *d) {
    if (!d || atomic_fetch_sub(&d->refs, 1) != 1) return;
    if (d->present >= 0) close(d->present);
    if (d->release >= 0) close(d->release);
    if (d->layer) ASurfaceControl_release(d->layer);
    for (unsigned i = 0; i < SLOT_COUNT; ++i)
        if (d->buffers[i]) AHardwareBuffer_release(d->buffers[i]);
    sem_destroy(&d->done);
    free(d);
}

DirectDisplay *direct_open(ANativeWindow *window) {
    DirectDisplay *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    if (sem_init(&d->done, 0, 0)) { free(d); return NULL; }
    atomic_init(&d->refs, 1);
    d->drawing = d->sealed = d->visible = d->present = d->release = -1;
    d->dest = (ARect){0, 0, ANativeWindow_getWidth(window), ANativeWindow_getHeight(window)};
    d->layer = ASurfaceControl_createFromWindow(window, "AndroidContainer.RenderEngine");
    if (!d->layer) { direct_close(d); return NULL; }
    AHardwareBuffer_Desc desc = {.width = WIDTH, .height = HEIGHT, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                 AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_CPU_READ_RARELY};
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        if (AHardwareBuffer_allocate(&desc, &d->buffers[i])) { direct_close(d); return NULL; }
    }
    return d;
}

static bool bind_target(DirectDisplay *d, unsigned slot, GLuint texture) {
    GLint bound;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    if (slot >= SLOT_COUNT || (int)slot == d->visible || d->drawing >= 0 || d->sealed >= 0 ||
        !texture || texture != (GLuint)bound) return false;
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFNEGLCREATEIMAGEKHRPROC create = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC destroy = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!client || !create || !destroy || !bind) return false;
    EGLDisplay display = eglGetCurrentDisplay();
    EGLImageKHR image = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client(d->buffers[slot]), NULL);
    if (!image) return false;
    bind(GL_TEXTURE_2D, image);
    destroy(display, image);
    if (glGetError()) return false;
    d->drawing = slot;
    d->texture = texture;
    return true;
}

static bool seal(DirectDisplay *d, unsigned slot, GLuint fbo, GLuint texture) {
    if (slot >= SLOT_COUNT || (int)slot != d->drawing || texture != d->texture || !fbo) return false;
    GLint bound, attachment;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &attachment);
    if ((GLuint)bound != fbo || (GLuint)attachment != texture) return false;
    glFinish(); // Synchronous KHR fence contract with the test SF driver.
    if (glGetError()) return false;
    d->sealed = slot;
    d->drawing = -1;
    return true;
}

// Test-only CPU read of the same AHB, never used to construct the displayed
// image. Only the 64-bit result travels back to the HWC verifier.
static bool checksum(AHardwareBuffer *buffer, uint64_t *value) {
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(buffer, &desc);
    void *address = NULL;
    if (desc.stride < WIDTH || AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,
                                                   -1, NULL, &address)) return false;
    const uint32_t *pixels = address;
    uint64_t hash = 14695981039346656037ull;
    for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < WIDTH; ++x)
        hash = (hash ^ pixels[y*desc.stride+x]) * 1099511628211ull;
    *value = hash;
    return !AHardwareBuffer_unlock(buffer, NULL);
}

static void completed(void *data, ASurfaceTransactionStats *stats) {
    DirectDisplay *d = data;
    d->latch = ASurfaceTransactionStats_getLatchTime(stats);
    d->present = ASurfaceTransactionStats_getPresentFenceFd(stats);
    d->release = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, d->layer);
    sem_post(&d->done);
    direct_close(d);
}

static bool post(DirectDisplay *d, RenderMessage *m) {
    unsigned n = m->a[0], slot = m->a[1];
    uint64_t hash;
    if (n != d->sequence || slot >= SLOT_COUNT || (int)slot != d->sealed ||
        !checksum(d->buffers[slot], &hash)) return false;
    ASurfaceTransaction *tx = ASurfaceTransaction_create();
    if (!tx) return false;
    ASurfaceTransaction_setBuffer(tx, d->layer, d->buffers[slot], -1);
    if (!n) {
        ARect src = {0, 0, WIDTH, HEIGHT};
        ASurfaceTransaction_setGeometry(tx, d->layer, &src, &d->dest, 0);
        ASurfaceTransaction_setZOrder(tx, d->layer, 1);
        ASurfaceTransaction_setVisibility(tx, d->layer, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    }
    int64_t last = d->latch;
    atomic_fetch_add(&d->refs, 1);
    ASurfaceTransaction_setOnComplete(tx, d, completed);
    ASurfaceTransaction_apply(tx);
    ASurfaceTransaction_delete(tx);
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += 3;
    if (TEMP_FAILURE_RETRY(sem_timedwait_monotonic_np(&d->done, &deadline))) return false;
    bool presented = d->present >= 0 && wait_and_close(d->present);
    bool released = wait_and_close(d->release);
    d->present = d->release = -1;
    if (!presented || !released || d->latch <= last) return false;
    d->visible = slot;
    d->sealed = -1;
    ++d->sequence;
    memcpy(m->a+2, &hash, sizeof(hash));
    __android_log_print(ANDROID_LOG_INFO, "ACRender", "HWC frame=%u slot=%u latch=%lld hash=%llx",
                        n, slot, (long long)d->latch, (unsigned long long)hash);
    return true;
}

bool direct_command(DirectDisplay *d, RenderMessage *m) {
    if (!d || m->size) return false;
    switch (m->op) {
        case BIND_TARGET: return bind_target(d, m->a[0], m->a[1]);
        case SEAL_TARGET: return seal(d, m->a[0], m->a[1], m->a[2]);
        case POST_TARGET: return post(d, m);
        default: return false;
    }
}

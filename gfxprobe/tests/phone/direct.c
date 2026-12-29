// Android-side display for the guest SF test. The render channel can bind and
// finish a target, but only an independently verified HWC present may post it.
#define _GNU_SOURCE
#include "direct.h"
#include "../../jni/render_executor.h"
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
    bool cached[SLOT_COUNT];
    uint64_t hashes[SLOT_COUNT];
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
    if (window && !direct_set_window(d, window)) { direct_close(d); return NULL; }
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
    if (slot >= SLOT_COUNT || (int)slot == d->visible || d->drawing >= 0 || d->sealed >= 0) return false;
    if (!render_bind_ahb(d->buffers[slot], texture)) return false;
    d->cached[slot] = false;
    d->drawing = slot;
    d->texture = texture;
    return true;
}

static bool seal(DirectDisplay *d, unsigned slot, GLuint fbo, GLuint texture) {
    if (slot >= SLOT_COUNT || (int)slot != d->drawing || texture != d->texture || !fbo) return false;
    if (!render_attachment(fbo, texture)) return false;
    glFinish(); // Synchronous KHR fence contract with the test SF driver.
    if (glGetError()) return false;
    d->sealed = slot;
    d->drawing = -1;
    return true;
}

// Test-only CPU read of the same AHB, never used to construct the displayed
// image. Only the 64-bit result travels back to the HWC verifier.
bool direct_checksum_oriented(AHardwareBuffer *buffer, uint64_t *value, bool flip_y) {
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(buffer, &desc);
    void *address = NULL;
    if (desc.width != WIDTH || desc.height != HEIGHT || desc.stride < WIDTH ||
        AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,
                                                   -1, NULL, &address)) return false;
    const uint32_t *pixels = address;
    // The X byte is undefined in RGBX memory; external sampling supplies alpha 1.
    uint32_t alpha = desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM ? 0xff000000u : 0;
    uint64_t hash = 14695981039346656037ull;
    for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < WIDTH; ++x)
        hash = (hash ^ (pixels[(flip_y ? HEIGHT-1-y : y)*desc.stride+x] | alpha)) * 1099511628211ull;
    *value = hash;
    return !AHardwareBuffer_unlock(buffer, NULL);
}
bool direct_checksum(AHardwareBuffer *buffer, uint64_t *value) {
    return direct_checksum_oriented(buffer,value,false);
}

static void completed(void *data, ASurfaceTransactionStats *stats) {
    DirectDisplay *d = data;
    d->latch = ASurfaceTransactionStats_getLatchTime(stats);
    d->present = ASurfaceTransactionStats_getPresentFenceFd(stats);
    d->release = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, d->layer);
    sem_post(&d->done);
    direct_close(d);
}

// One transaction in flight. A timed-out transaction keeps its display reference;
// its caller must terminate the session, never substitute a new layer underneath it.
static bool commit(DirectDisplay *d, ASurfaceTransaction *tx, bool removing) {
    int64_t last = d->latch;
    atomic_fetch_add(&d->refs, 1);
    ASurfaceTransaction_setOnComplete(tx, d, completed);
    ASurfaceTransaction_apply(tx);
    ASurfaceTransaction_delete(tx);
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += 3;
    if (TEMP_FAILURE_RETRY(sem_timedwait_monotonic_np(&d->done, &deadline))) return false;
    bool presented = d->present >= 0 ? wait_and_close(d->present) : removing;
    bool released = wait_and_close(d->release);
    d->present = d->release = -1;
    return presented && released && (removing || d->latch > last);
}

static bool show(DirectDisplay *d, unsigned slot, bool configure) {
    ASurfaceTransaction *tx = ASurfaceTransaction_create();
    if (!tx) return false;
    ASurfaceTransaction_setBuffer(tx, d->layer, d->buffers[slot], -1);
    if (configure) {
        ARect src = {0, 0, WIDTH, HEIGHT};
        ASurfaceTransaction_setGeometry(tx, d->layer, &src, &d->dest, 0);
        ASurfaceTransaction_setZOrder(tx, d->layer, 1);
        ASurfaceTransaction_setVisibility(tx, d->layer, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    }
    return commit(d, tx, false);
}

// Only the render thread changes the layer. Retire the old consumer before
// permitting offscreen renders to reuse its front buffer. A reattach presents
// the last complete slot without consuming a guest HWC sequence number.
bool direct_set_window(DirectDisplay *d, ANativeWindow *window) {
    if (d->layer) {
        if (d->visible >= 0) {
            ASurfaceTransaction *tx = ASurfaceTransaction_create();
            if (!tx) return false;
            ASurfaceTransaction_reparent(tx, d->layer, NULL);
            if (!commit(d, tx, true)) return false;
        }
        ASurfaceControl_release(d->layer);
        d->layer = NULL;
    }
    if (!window) return true;
    d->dest = (ARect){0, 0, ANativeWindow_getWidth(window), ANativeWindow_getHeight(window)};
    d->layer = ASurfaceControl_createFromWindow(window, "AndroidContainer.RenderEngine");
    if (!d->layer) return false;
    if (d->visible < 0) return true;
    uint64_t hash;
    return direct_checksum(d->buffers[d->visible], &hash) && hash == d->hashes[d->visible] &&
           show(d, d->visible, true);
}

static bool post(DirectDisplay *d, RenderMessage *m, bool cached) {
    unsigned n = m->a[0], slot = m->a[1];
    uint64_t hash;
    if (n != d->sequence || slot >= SLOT_COUNT || d->drawing >= 0 || (int)slot == d->visible ||
            (cached ? (d->sealed >= 0 || !d->cached[slot]) : (int)slot != d->sealed)) {
        __android_log_print(ANDROID_LOG_ERROR, "ACRender",
                "post state frame=%u sequence=%u slot=%u drawing=%d sealed=%d visible=%d cached=%d",
                n,d->sequence,slot,d->drawing,d->sealed,d->visible,cached);
        return false;
    }
    if (!direct_checksum(d->buffers[slot], &hash) || (cached && hash != d->hashes[slot])) {
        __android_log_print(ANDROID_LOG_ERROR, "ACRender", "post checksum frame=%u slot=%u",n,slot);
        return false;
    }
    if (d->layer && !show(d, slot, !n)) {
        __android_log_print(ANDROID_LOG_ERROR, "ACRender", "post display frame=%u slot=%u errno=%d",n,slot,errno);
        return false;
    }
    d->cached[slot] = true;
    d->hashes[slot] = hash;
    d->visible = slot;
    d->sealed = -1;
    ++d->sequence;
    memcpy(m->a+2, &hash, sizeof(hash));
    __android_log_print(ANDROID_LOG_INFO, "ACRender", "%s frame=%u slot=%u latch=%lld hash=%llx",
                        d->layer ? "HWC" : "offscreen", n, slot, (long long)direct_latch(d), (unsigned long long)hash);
    return true;
}

int64_t direct_latch(const DirectDisplay *d) { return d->layer ? d->latch : 0; }

bool direct_command(DirectDisplay *d, RenderMessage *m) {
    if (!d || m->size) return false;
    switch (m->op) {
        case BIND_TARGET: return bind_target(d, m->a[0], m->a[1]);
        case SEAL_TARGET: return seal(d, m->a[0], m->a[1], m->a[2]);
        case POST_TARGET: return post(d, m, false);
        default: return false;
    }
}

// SF can render a capture and still reuse its previous client composition.
// Only target state determines reuse; unrelated sampled images are not proof
// of a new target. Only the HWC verifier can authorize this entry point.
bool direct_hwc_present(DirectDisplay *d, RenderMessage *m, bool *cached) {
    if (!d || !cached || m->op != POST_TARGET || m->size) return false;
    *cached = d->sealed < 0;
    return post(d,m,*cached);
}

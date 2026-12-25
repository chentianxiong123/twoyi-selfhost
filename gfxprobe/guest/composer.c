#define _GNU_SOURCE
#include "composer.h"
#include "client_target.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// One primary display, a client target or fullscreen device plane and one opaque
// device layer above it. Unsupported layers are negotiated back to the client.
enum { MAX_LAYERS = 32, PERIOD_NS = 16666667 };
typedef hwc2_device_t Dev;
typedef hwc2_layer_t Id;
typedef hwc2_display_t Display;
typedef struct {
    Id id;
    uint32_t z;
    int32_t type, transform, blend, dataspace;
    float alpha;
    Rect dest, crop;
    ClientHandle buffer;
    int acquire;
    bool pending, changed, foreign;
} Layer;

typedef struct {
    Dev api;
    ClientComposer wire;
    Layer layers[MAX_LAYERS];
    Id next_id, visible, release_id;
    Layer *selected, *direct;
    int release;
    bool validated, accepted, color_transform;
    unsigned retired_waits, direct_frames;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    bool started, stop, enabled, powered;
    hwc2_function_pointer_t callback[4];
    void *cookie[4];
} Composer;

#define C(d) ((Composer *)(d))
#define PRIMARY() do { if (display) return HWC2_ERROR_BAD_DISPLAY; } while (0)
#define REQUIRE_LAYER() PRIMARY(); Layer *l = lookup(C(d), id); if (!l) return HWC2_ERROR_BAD_LAYER
#define UNUSED __attribute__((unused))

static Layer *lookup(Composer *c, Id id) {
    if (id) for (unsigned i = 0; i < MAX_LAYERS; ++i)
        if (c->layers[i].id == id) return &c->layers[i];
    return NULL;
}

static void discard(Layer *l) {
    if (!l->pending) return;
    close(l->buffer.fd);
    if (l->acquire >= 0) close(l->acquire);
    l->pending = false;
}

static int32_t create_layer(Dev *d, Display display, Id *id) {
    PRIMARY();
    if (!id) return HWC2_ERROR_BAD_PARAMETER;
    Composer *c = C(d);
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        if (c->layers[i].id) continue;
        *id = ++c->next_id;
        c->layers[i] = (Layer){.id = *id, .alpha = 1, .blend = HWC2_BLEND_MODE_NONE,
                               .type = HWC2_COMPOSITION_CLIENT};
        c->validated = false;
        return 0;
    }
    return HWC2_ERROR_NO_RESOURCES;
}

static int32_t destroy_layer(Dev *d, Display display, Id id) {
    REQUIRE_LAYER();
    discard(l);
    l->id = 0;
    C(d)->validated = false;
    return 0;
}

static bool decode_handle(buffer_handle_t h, ClientHandle *out) {
    _Static_assert(sizeof(native_handle_t) == 12 && sizeof(ClientHandle) == 36, "handle ABI");
    if (!h || h->version != 12 || h->numFds != 1 || h->numInts != 5) return false;
    memcpy(out, h, sizeof(*out));
    return out->fd >= 0 && out->info.format == FORMAT_RGBA8888 &&
           out->info.stride >= out->info.width && out->info.stride <= 16384;
}

static int32_t set_buffer(Dev *d, Display display, Id id, buffer_handle_t h, int32_t fence) {
    REQUIRE_LAYER();
    if (l->type == HWC2_COMPOSITION_CLIENT || l->type == HWC2_COMPOSITION_SOLID_COLOR ||
        l->type == HWC2_COMPOSITION_SIDEBAND) return 0;
    ClientHandle b;
    if (fence < -1 || !h || h->version != sizeof(native_handle_t) || h->numFds < 0 ||
        h->numInts < 0) return HWC2_ERROR_BAD_PARAMETER;
    // A valid gralloc handle from a different allocator is not an overlay
    // slot. Negotiate CLIENT instead of rejecting the whole display command.
    if (h->numFds != 1 || h->numInts != 5) {
        discard(l);
        l->foreign = true;
        C(d)->validated = false;
        return 0;
    }
    if (!decode_handle(h, &b)) return HWC2_ERROR_BAD_PARAMETER;
    b.fd = fcntl(b.fd, F_DUPFD_CLOEXEC, 0);
    if (b.fd < 0) return HWC2_ERROR_NO_RESOURCES;
    int acquire = fence < 0 ? -1 : fcntl(fence, F_DUPFD_CLOEXEC, 0);
    if (fence >= 0 && acquire < 0) { close(b.fd); return HWC2_ERROR_NO_RESOURCES; }
    discard(l);
    l->foreign = false;
    l->buffer = b;
    l->acquire = acquire;
    l->pending = true;
    return 0;
}

static int32_t set_type(Dev *d, Display display, Id id, int32_t type) {
    REQUIRE_LAYER();
    if (type < HWC2_COMPOSITION_CLIENT || type > HWC2_COMPOSITION_CURSOR)
        return HWC2_ERROR_UNSUPPORTED;
    if (type != HWC2_COMPOSITION_DEVICE) discard(l);
    l->type = type;
    C(d)->validated = false;
    return 0;
}

#define PROPERTY(name, field, T) \
    static int32_t name(Dev *d, Display display, Id id, T value) { \
        REQUIRE_LAYER(); l->field = value; C(d)->validated = false; return 0; \
    }
PROPERTY(set_z, z, uint32_t)
PROPERTY(set_alpha, alpha, float)
PROPERTY(set_blend, blend, int32_t)
PROPERTY(set_dataspace, dataspace, int32_t)
PROPERTY(set_transform, transform, int32_t)

static int32_t set_frame(Dev *d, Display display, Id id, hwc_rect_t r) {
    REQUIRE_LAYER();
    l->dest = (Rect){r.left, r.top, r.right, r.bottom};
    C(d)->validated = false;
    return 0;
}

static int32_t set_crop(Dev *d, Display display, Id id, hwc_frect_t r) {
    REQUIRE_LAYER();
    // Fractional or out-of-range crops require client composition. Range check
    // before conversion also excludes NaNs and infinities.
    l->crop = (Rect){0};
    if (r.left >= 0 && r.top >= 0 && r.left < r.right && r.top < r.bottom &&
        r.right <= WIDTH && r.bottom <= HEIGHT) {
        Rect crop = {(int)r.left, (int)r.top, (int)r.right, (int)r.bottom};
        if (crop.left == r.left && crop.top == r.top && crop.right == r.right && crop.bottom == r.bottom)
            l->crop = crop;
    }
    C(d)->validated = false;
    return 0;
}

static bool opaque_device(Composer *c, Layer *l) {
    return l && !l->foreign && !c->color_transform && l->type == HWC2_COMPOSITION_DEVICE &&
           !l->transform && l->alpha == 1 && l->blend == HWC2_BLEND_MODE_NONE && !l->dataspace;
}

// An opaque, unscaled bottom layer can fill the host base plane itself. No
// client composition or FLIP_CLIENT_TARGET request is needed in this case.
static bool fullscreen(Composer *c, Layer *l) {
    if (!opaque_device(c, l) || !l->pending) return false;
    BufferInfo b = l->buffer.info;
    const Rect screen = {0, 0, WIDTH, HEIGHT};
    return b.width == WIDTH && b.height == HEIGHT && b.slot == c->wire.sequence % SLOT_COUNT &&
           !memcmp(&l->crop, &screen, sizeof(screen)) && !memcmp(&l->dest, &screen, sizeof(screen));
}

static bool eligible(Composer *c, Layer *l) {
    if (!opaque_device(c, l) ||
        !fits(l->crop, OVERLAY_W, OVERLAY_H) || !fits(l->dest, WIDTH, HEIGHT)) return false;
    if (!l->pending) return c->visible == l->id;
    BufferInfo b = l->buffer.info;
    return b.slot >= SLOT_COUNT && b.slot < POOL_SIZE && b.width == OVERLAY_W &&
           b.height == OVERLAY_H && (!c->visible || b.slot != c->wire.overlay.slot);
}

static int32_t validate(Dev *d, Display display, uint32_t *types, uint32_t *requests) {
    PRIMARY();
    if (!types || !requests) return HWC2_ERROR_BAD_PARAMETER;
    Composer *c = C(d);
    Layer *top = NULL, *bottom = NULL;
    unsigned active = 0;
    *types = *requests = 0;
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        Layer *l = &c->layers[i];
        if (!l->id) continue;
        ++active;
        if (!top || l->z > top->z || (l->z == top->z && l->id > top->id)) top = l;
        if (!bottom || l->z < bottom->z || (l->z == bottom->z && l->id < bottom->id)) bottom = l;
    }
    c->selected = eligible(c, top) ? top : NULL;
    // A client layer anywhere in the stack still needs a composed target.
    bool device_stack = active == 1 || (active == 2 && c->selected && bottom->z < top->z);
    c->direct = device_stack && fullscreen(c, bottom) ? bottom : NULL;
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        Layer *l = &c->layers[i];
        l->changed = l->id && l != c->selected && l != c->direct && l->type != HWC2_COMPOSITION_CLIENT;
        *types += l->changed;
    }
    c->validated = true;
    c->accepted = !*types;
    return *types ? HWC2_ERROR_HAS_CHANGES : 0;
}

static int32_t changes(Dev *d, Display display, uint32_t *count, Id *ids, int32_t *types) {
    PRIMARY();
    if (!C(d)->validated) return HWC2_ERROR_NOT_VALIDATED;
    if (!count) return HWC2_ERROR_BAD_PARAMETER;
    unsigned n = 0;
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        Layer *l = &C(d)->layers[i];
        if (!l->changed) continue;
        if (ids && types) {
            if (n == *count) break;
            ids[n] = l->id;
            types[n] = HWC2_COMPOSITION_CLIENT;
        }
        ++n;
    }
    *count = n;
    return 0;
}

static int32_t accept_changes(Dev *d, Display display) {
    PRIMARY();
    if (!C(d)->validated) return HWC2_ERROR_NOT_VALIDATED;
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        Layer *l = &C(d)->layers[i];
        if (l->changed) {
            discard(l);
            l->type = HWC2_COMPOSITION_CLIENT;
            l->changed = false;
        }
    }
    C(d)->accepted = true;
    return 0;
}

static int32_t requests(Dev *d, Display display, int32_t *mask, uint32_t *count,
                        Id *ids UNUSED, int32_t *values UNUSED) {
    PRIMARY();
    if (!C(d)->validated) return HWC2_ERROR_NOT_VALIDATED;
    if (!mask || !count) return HWC2_ERROR_BAD_PARAMETER;
    *count = 0;
    *mask = HWC2_DISPLAY_REQUEST_FLIP_CLIENT_TARGET;
    for (unsigned i = 0; i < MAX_LAYERS; ++i) {
        Layer *l = &C(d)->layers[i];
        if (l->id && l != C(d)->selected) *mask = 0;
    }
    return 0;
}

static int32_t target(Dev *d, Display display, buffer_handle_t handle, int32_t acquire,
                      int32_t dataspace, hwc_region_t damage UNUSED) {
    PRIMARY();
    ClientHandle b;
    if (handle && !decode_handle(handle, &b)) return HWC2_ERROR_BAD_PARAMETER;
    // The entire target is posted, including when only part of it changed.
    return set_client_target(&C(d)->wire, display, handle ? &b : NULL, acquire, dataspace, (Region){0});
}

static int32_t present(Dev *d, Display display, int32_t *fence) {
    PRIMARY();
    Composer *c = C(d);
    ClientComposer *w = &c->wire;
    Layer *l = c->selected;
    if (!c->validated || !c->accepted) return HWC2_ERROR_NOT_VALIDATED;
    if (!fence) return HWC2_ERROR_BAD_PARAMETER;
    if (c->direct) {
        Layer *base = c->direct;
        if (!fullscreen(c, base)) return HWC2_ERROR_NOT_VALIDATED;
        // Transport waits for the previous base release before returning, so
        // HWC2 need not return an additional fence for this already-safe layer.
        int rc = set_client_target(w, display, &base->buffer, base->acquire, 0, (Region){0});
        if (rc) return rc;
        discard(base);
    }
    if (w->backing < 0) return HWC2_ERROR_BAD_PARAMETER;
    if (l && !eligible(c, l)) return HWC2_ERROR_NOT_VALIDATED;
    if (l && l->pending) {
        int rc = stage_overlay(w, &l->buffer, l->acquire, l->crop, l->dest);
        if (rc) return rc;
        discard(l);
    } else if (l && (memcmp(&w->crop, &l->crop, sizeof(Rect)) ||
                     memcmp(&w->dest, &l->dest, sizeof(Rect)))) {
        w->action = MOVE;
        w->crop = l->crop;
        w->dest = l->dest;
    } else if (!l && c->visible) {
        int rc = remove_overlay(w);
        if (rc) return rc;
    }
    uint32_t types, req;
    validate_display(w, 0, &types, &req);
    int release = -1;
    int rc = present_display(w, display, fence, &release);
    if (rc) { c->validated = false; return rc; }
    if (c->direct) ++c->direct_frames;
    if (c->release >= 0) close(c->release);
    c->release_id = c->visible;
    c->release = release;
    c->visible = l ? l->id : 0;
    // A destroyed layer cannot be named in getReleaseFences. Retire its last
    // buffer internally, including when a new layer replaces it in one frame.
    if (release >= 0 && !lookup(c, c->release_id)) {
        c->release = -1;
        if (!wait_and_close(release)) {
            if (*fence >= 0) close(*fence);
            *fence = -1;
            return HWC2_ERROR_NO_RESOURCES;
        }
        ++c->retired_waits;
    }
    return 0;
}

static int32_t releases(Dev *d, Display display, uint32_t *count, Id *ids, int32_t *fds) {
    PRIMARY();
    if (!count) return HWC2_ERROR_BAD_PARAMETER;
    Composer *c = C(d);
    bool available = c->release >= 0 && lookup(c, c->release_id);
    if (!ids || !fds) { *count = available; return 0; }
    if (!available || !*count) { *count = 0; return 0; }
    fds[0] = fcntl(c->release, F_DUPFD_CLOEXEC, 0);
    if (fds[0] < 0) return HWC2_ERROR_NO_RESOURCES;
    ids[0] = c->release_id;
    *count = 1;
    return 0;
}

static int32_t attribute(Dev *d UNUSED, Display display, uint32_t config, int32_t key, int32_t *v) {
    PRIMARY();
    if (config) return HWC2_ERROR_BAD_CONFIG;
    if (!v) return HWC2_ERROR_BAD_PARAMETER;
    switch (key) {
        case HWC2_ATTRIBUTE_WIDTH: *v = WIDTH; break;
        case HWC2_ATTRIBUTE_HEIGHT: *v = HEIGHT; break;
        case HWC2_ATTRIBUTE_VSYNC_PERIOD: *v = PERIOD_NS; break;
        case HWC2_ATTRIBUTE_DPI_X: case HWC2_ATTRIBUTE_DPI_Y: *v = 160000; break;
        default: return HWC2_ERROR_BAD_PARAMETER;
    }
    return 0;
}

static int32_t support(Dev *d UNUSED, Display display, uint32_t width, uint32_t height,
                       int32_t format, int32_t space) {
    PRIMARY();
    return width == WIDTH && height == HEIGHT && format == FORMAT_RGBA8888 && !space ?
           0 : HWC2_ERROR_UNSUPPORTED;
}

static int32_t configs(Dev *d UNUSED, Display display, uint32_t *count, uint32_t *out) {
    PRIMARY();
    if (!count) return HWC2_ERROR_BAD_PARAMETER;
    if (!out) *count = 1;
    else if (*count) { *count = 1; *out = 0; }
    return 0;
}

static int32_t modes(Dev *d UNUSED, Display display, uint32_t *count, int32_t *out) {
    PRIMARY();
    if (!count) return HWC2_ERROR_BAD_PARAMETER;
    if (!out) *count = 1;
    else if (*count) { *count = 1; *out = 0; } // NATIVE
    return 0;
}

static int32_t active_config(Dev *d UNUSED, Display display, uint32_t *config) {
    PRIMARY();
    if (!config) return HWC2_ERROR_BAD_PARAMETER;
    *config = 0;
    return 0;
}

static int32_t set_config(Dev *d UNUSED, Display display, uint32_t config) {
    PRIMARY(); return config ? HWC2_ERROR_BAD_CONFIG : 0;
}
static int32_t set_mode(Dev *d UNUSED, Display display, int32_t mode) {
    PRIMARY(); return mode ? HWC2_ERROR_UNSUPPORTED : 0;
}
static int32_t color_transform(Dev *d, Display display, const float *m UNUSED, int32_t hint) {
    PRIMARY(); C(d)->color_transform = hint != 0; C(d)->validated = false; return 0;
}
static int32_t display_type(Dev *d UNUSED, Display display, int32_t *type) {
    PRIMARY(); if (!type) return HWC2_ERROR_BAD_PARAMETER;
    *type = HWC2_DISPLAY_TYPE_PHYSICAL; return 0;
}
static int32_t doze(Dev *d UNUSED, Display display, int32_t *supported) {
    PRIMARY(); if (!supported) return HWC2_ERROR_BAD_PARAMETER;
    *supported = 0; return 0;
}
static int32_t hdr(Dev *d UNUSED, Display display, uint32_t *n, int32_t *types UNUSED,
                   float *max, float *avg, float *min) {
    PRIMARY(); if (!n || !max || !avg || !min) return HWC2_ERROR_BAD_PARAMETER;
    *n = 0; *max = *avg = *min = 0; return 0;
}
static void text(const char *s, uint32_t *n, char *out) {
    if (!n) return;
    uint32_t len = strlen(s);
    if (!out) { *n = len; return; }
    if (*n > len) *n = len;
    memcpy(out, s, *n);
}
static void dump(Dev *d UNUSED, uint32_t *n, char *out) {
    text("AndroidContainer HWC2: 480x800 fullscreen device or client + one opaque overlay\n", n, out);
}
static int32_t name(Dev *d UNUSED, Display display, uint32_t *n, char *out) {
    PRIMARY(); text("AndroidContainer", n, out); return 0;
}
static void capabilities(Dev *d UNUSED, uint32_t *n, int32_t *out UNUSED) { if (n) *n = 0; }
static uint32_t max_virtual(Dev *d UNUSED) { return 0; }
static int32_t create_virtual(Dev *d UNUSED, uint32_t w UNUSED, uint32_t h UNUSED,
                              int32_t *format UNUSED, Display *out UNUSED) { return HWC2_ERROR_NO_RESOURCES; }
static int32_t destroy_virtual(Dev *d UNUSED, Display display UNUSED) { return HWC2_ERROR_BAD_DISPLAY; }
static int32_t output_buffer(Dev *d UNUSED, Display display UNUSED, buffer_handle_t h UNUSED,
                             int32_t fd UNUSED) { return HWC2_ERROR_BAD_DISPLAY; }
static int32_t region(Dev *d, Display display, Id id, hwc_region_t r UNUSED) {
    PRIMARY(); return lookup(C(d), id) ? 0 : HWC2_ERROR_BAD_LAYER;
}
static int32_t color(Dev *d, Display display, Id id, hwc_color_t value UNUSED) {
    PRIMARY(); return lookup(C(d), id) ? 0 : HWC2_ERROR_BAD_LAYER; // solid color always falls back
}
static int32_t cursor(Dev *d, Display display, Id id, int32_t x UNUSED, int32_t y UNUSED) {
    PRIMARY(); return lookup(C(d), id) ? HWC2_ERROR_UNSUPPORTED : HWC2_ERROR_BAD_LAYER;
}

// A monotonic 60 Hz software clock for the guest; not physical display timing.
static void *vsync_loop(void *arg) {
    Composer *c = arg;
    pthread_mutex_lock(&c->lock);
    while (!c->stop) {
        if (!c->powered || !c->enabled || !c->callback[HWC2_CALLBACK_VSYNC]) {
            pthread_cond_wait(&c->wake, &c->lock);
            continue;
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t ns = now.tv_sec * 1000000000LL + now.tv_nsec;
        int64_t tick = (ns / PERIOD_NS + 1) * PERIOD_NS;
        struct timespec end = {tick / 1000000000LL, tick % 1000000000LL};
        if (pthread_cond_timedwait(&c->wake, &c->lock, &end) != ETIMEDOUT ||
            c->stop || !c->enabled || !c->powered || !c->callback[HWC2_CALLBACK_VSYNC]) continue;
        HWC2_PFN_VSYNC fn = (HWC2_PFN_VSYNC)c->callback[HWC2_CALLBACK_VSYNC];
        void *cookie = c->cookie[HWC2_CALLBACK_VSYNC];
        pthread_mutex_unlock(&c->lock);
        fn(cookie, 0, tick);
        pthread_mutex_lock(&c->lock);
    }
    pthread_mutex_unlock(&c->lock);
    return NULL;
}

static int32_t register_callback(Dev *d, int32_t type, void *cookie, hwc2_function_pointer_t fn) {
    if (type < HWC2_CALLBACK_HOTPLUG || type > HWC2_CALLBACK_VSYNC) return HWC2_ERROR_BAD_PARAMETER;
    Composer *c = C(d);
    pthread_mutex_lock(&c->lock);
    c->callback[type] = fn;
    c->cookie[type] = cookie;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    if (type == HWC2_CALLBACK_HOTPLUG && fn)
        ((HWC2_PFN_HOTPLUG)fn)(cookie, 0, HWC2_CONNECTION_CONNECTED);
    return 0;
}

static int32_t power(Dev *d, Display display, int32_t mode) {
    PRIMARY();
    if (mode != HWC2_POWER_MODE_ON && mode != HWC2_POWER_MODE_OFF) return HWC2_ERROR_UNSUPPORTED;
    Composer *c = C(d);
    pthread_mutex_lock(&c->lock);
    c->powered = mode == HWC2_POWER_MODE_ON;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    return 0;
}

static int32_t vsync(Dev *d, Display display, int32_t enabled) {
    PRIMARY();
    if (enabled != HWC2_VSYNC_ENABLE && enabled != HWC2_VSYNC_DISABLE) return HWC2_ERROR_BAD_PARAMETER;
    Composer *c = C(d);
    pthread_mutex_lock(&c->lock);
    if (!c->started && enabled == HWC2_VSYNC_ENABLE) {
        if (pthread_create(&c->thread, NULL, vsync_loop, c)) {
            pthread_mutex_unlock(&c->lock);
            return HWC2_ERROR_NO_RESOURCES;
        }
        c->started = true;
    }
    c->enabled = enabled == HWC2_VSYNC_ENABLE;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    return 0;
}

// Assign to the platform typedef before erasing the function pointer type;
// accidental ABI mismatches must fail the NDK build.
#define DISPATCH(key, fn) case HWC2_FUNCTION_##key: { \
    union { HWC2_PFN_##key typed; hwc2_function_pointer_t raw; } p = {.typed = fn}; return p.raw; }
static hwc2_function_pointer_t get_function(Dev *d UNUSED, int32_t descriptor) {
    switch (descriptor) {
        DISPATCH(ACCEPT_DISPLAY_CHANGES, accept_changes)
        DISPATCH(CREATE_LAYER, create_layer)
        DISPATCH(CREATE_VIRTUAL_DISPLAY, create_virtual)
        DISPATCH(DESTROY_LAYER, destroy_layer)
        DISPATCH(DESTROY_VIRTUAL_DISPLAY, destroy_virtual)
        DISPATCH(DUMP, dump)
        DISPATCH(GET_ACTIVE_CONFIG, active_config)
        DISPATCH(GET_CHANGED_COMPOSITION_TYPES, changes)
        DISPATCH(GET_CLIENT_TARGET_SUPPORT, support)
        DISPATCH(GET_COLOR_MODES, modes)
        DISPATCH(GET_DISPLAY_ATTRIBUTE, attribute)
        DISPATCH(GET_DISPLAY_CONFIGS, configs)
        DISPATCH(GET_DISPLAY_NAME, name)
        DISPATCH(GET_DISPLAY_REQUESTS, requests)
        DISPATCH(GET_DISPLAY_TYPE, display_type)
        DISPATCH(GET_DOZE_SUPPORT, doze)
        DISPATCH(GET_HDR_CAPABILITIES, hdr)
        DISPATCH(GET_MAX_VIRTUAL_DISPLAY_COUNT, max_virtual)
        DISPATCH(GET_RELEASE_FENCES, releases)
        DISPATCH(PRESENT_DISPLAY, present)
        DISPATCH(REGISTER_CALLBACK, register_callback)
        DISPATCH(SET_ACTIVE_CONFIG, set_config)
        DISPATCH(SET_CLIENT_TARGET, target)
        DISPATCH(SET_COLOR_MODE, set_mode)
        DISPATCH(SET_COLOR_TRANSFORM, color_transform)
        DISPATCH(SET_CURSOR_POSITION, cursor)
        DISPATCH(SET_LAYER_BLEND_MODE, set_blend)
        DISPATCH(SET_LAYER_BUFFER, set_buffer)
        DISPATCH(SET_LAYER_COLOR, color)
        DISPATCH(SET_LAYER_COMPOSITION_TYPE, set_type)
        DISPATCH(SET_LAYER_DATASPACE, set_dataspace)
        DISPATCH(SET_LAYER_DISPLAY_FRAME, set_frame)
        DISPATCH(SET_LAYER_PLANE_ALPHA, set_alpha)
        DISPATCH(SET_LAYER_SOURCE_CROP, set_crop)
        DISPATCH(SET_LAYER_SURFACE_DAMAGE, region)
        DISPATCH(SET_LAYER_TRANSFORM, set_transform)
        DISPATCH(SET_LAYER_VISIBLE_REGION, region)
        DISPATCH(SET_LAYER_Z_ORDER, set_z)
        DISPATCH(SET_OUTPUT_BUFFER, output_buffer)
        DISPATCH(SET_POWER_MODE, power)
        DISPATCH(SET_VSYNC_ENABLED, vsync)
        DISPATCH(VALIDATE_DISPLAY, validate)
        default: return NULL; // no sideband capability or optional extensions
    }
}

static int close_device(hw_device_t *base) {
    Composer *c = (Composer *)base;
    pthread_mutex_lock(&c->lock);
    c->stop = true;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    if (c->started) pthread_join(c->thread, NULL);
    pthread_cond_destroy(&c->wake);
    pthread_mutex_destroy(&c->lock);
    for (unsigned i = 0; i < MAX_LAYERS; ++i) discard(&c->layers[i]);
    if (c->release >= 0) close(c->release);
    clear_composer(&c->wire);
    Packet done = {.type = COMPOSER_CLOSED, .sequence = c->wire.sequence,
                   .releases = c->wire.releases, .overlay_releases = c->retired_waits,
                   .direct_frames = c->direct_frames};
    bool sent = send_packet(c->wire.channel, &done, NULL, 0);
    close(c->wire.channel);
    free(c);
    return sent ? 0 : -EIO;
}

static int open_device(const hw_module_t *module, const char *id, hw_device_t **out) {
    if (!module || !id || !out || strcmp(id, HWC_HARDWARE_COMPOSER)) return -EINVAL;
    *out = NULL;
    const char *channel = getenv(AC_COMPOSER_CHANNEL);
    if (!channel || !*channel) return -ENODEV;
    char *end;
    long fd = strtol(channel, &end, 10);
    int type;
    socklen_t size = sizeof(type);
    if (*end || fd < 0 || fd > INT_MAX || getsockopt((int)fd, SOL_SOCKET, SO_TYPE, &type, &size) ||
        type != SOCK_SEQPACKET) return -EINVAL;
    Composer *c = calloc(1, sizeof(*c));
    if (!c) return -ENOMEM;
    c->wire.channel = fcntl((int)fd, F_DUPFD_CLOEXEC, 0);
    if (c->wire.channel < 0) { int err = errno; free(c); return -err; }
    c->wire.backing = c->wire.acquire = c->release = -1;
    c->api.common = (hw_device_t){.tag = HARDWARE_DEVICE_TAG, .version = HWC_DEVICE_API_VERSION_2_0,
                                  .module = (hw_module_t *)module, .close = close_device};
    c->api.getCapabilities = capabilities;
    c->api.getFunction = get_function;
    pthread_condattr_t attr;
    int rc = pthread_mutex_init(&c->lock, NULL);
    if (rc) goto fail;
    rc = pthread_condattr_init(&attr);
    if (!rc) {
        rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        if (!rc) rc = pthread_cond_init(&c->wake, &attr);
        pthread_condattr_destroy(&attr);
    }
    if (rc) { pthread_mutex_destroy(&c->lock); goto fail; }
    *out = &c->api.common;
    return 0;
fail:
    close(c->wire.channel);
    free(c);
    return -rc;
}

static hw_module_methods_t methods = {.open = open_device};
__attribute__((visibility("default"))) hw_module_t HAL_MODULE_INFO_SYM = {
    .tag = HARDWARE_MODULE_TAG, .module_api_version = HWC_MODULE_API_VERSION_0_1,
    .hal_api_version = HARDWARE_HAL_API_VERSION, .id = HWC_HARDWARE_MODULE_ID,
    .name = "AndroidContainer display", .author = "AndroidContainer", .methods = &methods,
};

#define _GNU_SOURCE
#include "frame_protocol.h"
#include "composer.h"
#include <dlfcn.h>
#include <GLES2/gl2.h>
#include <string.h>
#include <hardware/gralloc.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

// RGBA8888, little endian. A moving disc and eight sequence bits distinguish
// stale slots, flipped images and solid-color fallbacks on the actual display.
static void paint(uint32_t *pixels, size_t stride, unsigned frame) {
    int phase = frame % 180;
    int cx = 38 + 2 * (phase <= 90 ? phase : 180 - phase);
    for (int row = 0; row < HEIGHT; ++row) {
        int y = row * 256 / HEIGHT;
        for (int col = 0; col < WIDTH; ++col) {
            int x = col * 256 / WIDTH;
            uint32_t color = 0xff302015;
            if (y >= 24 && y < 48 && x % 32 >= 4 && x % 32 < 28)
                color = (frame >> (x / 32)) & 1 ? 0xffd6e344 : 0xff604433;
            if (y >= 124 && y < 132) color = 0xff604433;
            int dx = x - cx, dy = y - 128;
            if (dx * dx + dy * dy < 28 * 28) color = 0xffd6e344;
            if (y >= 208 && y < 224 && x < (int)((frame + 1) * 256 / FRAME_COUNT))
                color = 0xff529ffa;
            pixels[row * stride + col] = color;
        }
    }
}

void ac_render_channel(int fd);

static GLuint compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    return ok ? shader : 0;
}

// The shader and geometry originate in the independent guest. Only GLES calls
// cross the socket. The host does not know the pattern, colors or frame number
// used by the shader. The green border must disappear after HWC cropping.
static int render_overlay(int socket, BufferInfo info, unsigned sequence, unsigned tick) {
    Packet draw = {.type = DRAW, .sequence = sequence, .overlay = info};
    if (!send_packet(socket, &draw, NULL, 0)) return -1;
    static GLint counter;
    if (!tick) {
        ac_render_channel(socket);
        GLuint vs = compile(GL_VERTEX_SHADER,
            "attribute vec2 position; void main(){ gl_Position=vec4(position,0.,1.); }");
        GLuint fs = compile(GL_FRAGMENT_SHADER,
            "precision highp float; uniform float counter; void main(){"
            "float cell=floor((gl_FragCoord.x-32.)/24.);"
            "float bit=mod(floor(counter/exp2(cell)),2.);"
            "gl_FragColor=vec4(mix(vec3(210.,50.,180.),vec3(240.,220.,50.),bit)/255.,1.); }");
        if (!vs || !fs) return -1;
        GLuint program = glCreateProgram();
        glAttachShader(program, vs); glAttachShader(program, fs);
        glBindAttribLocation(program, 0, "position");
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) return -1;
        glDeleteShader(vs); glDeleteShader(fs);
        glUseProgram(program);
        counter = glGetUniformLocation(program, "counter");
        if (counter < 0) return -1;
        glViewport(0, 0, OVERLAY_W, OVERLAY_H);
        glEnableVertexAttribArray(0);
    }
    const GLfloat quad[] = {-.75f,-.75f, .75f,-.75f, -.75f,.75f, .75f,.75f};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glUniform1f(counter, (GLfloat)tick);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFlush();
    Packet reply;
    int fds[MAX_FDS];
    int n = receive_packet(socket, &reply, fds);
    if (n == 1 && reply.type == DRAW_FENCE && reply.sequence == sequence &&
        reply.overlay.slot == info.slot) return fds[0];
    for (int i = 0; i < n; ++i) close(fds[i]);
    return -1;
}

static void hotplug(void *data, hwc2_display_t display, int32_t connection) {
    *(bool *)data = display == 0 && connection == HWC2_CONNECTION_CONNECTED;
}

#define LOAD(key, name) \
    union { hwc2_function_pointer_t raw; HWC2_PFN_##key fn; } name##_ptr = \
        {.raw = dev->getFunction(dev, HWC2_FUNCTION_##key)}; \
    HWC2_PFN_##key name = name##_ptr.fn; \
    if (!name) return 125

int main(int argc, char **argv) {
    if (argc != 2) return 110;
    int socket = atoi(argv[1]);
    if (setenv(AC_COMPOSER_CHANNEL, argv[1], 1) || setenv("AC_ALLOCATOR_FD", argv[1], 1)) return 122;
#ifdef AC_DYNAMIC_HWC
    void *library = dlopen(AC_COMPOSER_PATH, RTLD_NOW | RTLD_LOCAL);
    if (!library) return 123;
    const hw_module_t *module = dlsym(library, HAL_MODULE_INFO_SYM_AS_STR);
    void *alloc_lib = dlopen("/system/lib64/hw/gralloc.container.so", RTLD_NOW | RTLD_LOCAL);
    if (!alloc_lib) return 132;
    const gralloc_module_t *gralloc = dlsym(alloc_lib, HAL_MODULE_INFO_SYM_AS_STR);
#else
    extern gralloc_module_t ac_gralloc;
    const gralloc_module_t *gralloc = &ac_gralloc;
    const hw_module_t *module = &HAL_MODULE_INFO_SYM;
#endif
    alloc_device_t *allocator = NULL;
    if (!gralloc || strcmp(gralloc->common.id, GRALLOC_HARDWARE_MODULE_ID) ||
        gralloc_open(&gralloc->common, &allocator) || !allocator) return 133;
    hwc2_device_t *dev = NULL;
    if (!module || module->tag != HARDWARE_MODULE_TAG || strcmp(module->id, HWC_HARDWARE_MODULE_ID) ||
        hwc2_open(module, &dev) || !dev || dev->common.tag != HARDWARE_DEVICE_TAG ||
        dev->common.version != HWC_DEVICE_API_VERSION_2_0) return 124;
    LOAD(REGISTER_CALLBACK, callback);
    LOAD(GET_DISPLAY_ATTRIBUTE, attribute);
    LOAD(SET_POWER_MODE, power);
    LOAD(CREATE_LAYER, create);
    LOAD(DESTROY_LAYER, destroy);
    LOAD(SET_LAYER_COMPOSITION_TYPE, set_type);
    LOAD(SET_LAYER_Z_ORDER, set_z);
    LOAD(SET_LAYER_SOURCE_CROP, crop);
    LOAD(SET_LAYER_DISPLAY_FRAME, frame);
    LOAD(SET_LAYER_BUFFER, buffer);
    LOAD(VALIDATE_DISPLAY, validate);
    LOAD(GET_DISPLAY_REQUESTS, display_requests);
    LOAD(PRESENT_DISPLAY, present_display_fn);
    LOAD(GET_RELEASE_FENCES, releases);
    bool connected = false;
    int32_t w, h;
    if (callback(dev, HWC2_CALLBACK_HOTPLUG, &connected, (hwc2_function_pointer_t)hotplug) ||
        !connected || attribute(dev, 0, 0, HWC2_ATTRIBUTE_WIDTH, &w) || w != WIDTH ||
        attribute(dev, 0, 0, HWC2_ATTRIBUTE_HEIGHT, &h) || h != HEIGHT ||
        power(dev, 0, HWC2_POWER_MODE_ON)) return 126;
    hwc2_layer_t base, overlay;
    if (create(dev, 0, &base) || create(dev, 0, &overlay) ||
        set_type(dev, 0, base, HWC2_COMPOSITION_DEVICE) ||
        frame(dev, 0, base, (hwc_rect_t){0, 0, WIDTH, HEIGHT}) ||
        crop(dev, 0, base, (hwc_frect_t){0, 0, WIDTH, HEIGHT}) ||
        set_type(dev, 0, overlay, HWC2_COMPOSITION_DEVICE) || set_z(dev, 0, overlay, 1) ||
        crop(dev, 0, overlay, (hwc_frect_t){32, 16, 224, 112})) return 127;
    unsigned presents = 0, released = 0;
    buffer_handle_t targets[POOL_SIZE];
    BufferInfo info[POOL_SIZE];
    // The allocator consumes the initial loans before HWC uses this channel.
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        int width = i < SLOT_COUNT ? WIDTH : OVERLAY_W;
        int height = i < SLOT_COUNT ? HEIGHT : OVERLAY_H;
        int usage = GRALLOC_USAGE_HW_COMPOSER |
                    (i < SLOT_COUNT ? GRALLOC_USAGE_SW_WRITE_OFTEN : GRALLOC_USAGE_HW_RENDER);
        int stride;
        if (allocator->alloc(allocator, width, height, FORMAT_RGBA8888, usage, &targets[i], &stride) ||
            gralloc->validateBufferSize(gralloc, targets[i], width, height, FORMAT_RGBA8888,
                                        usage, stride)) return 109;
        info[i] = (BufferInfo){i, width, height, stride, FORMAT_RGBA8888};
        if (memcmp(targets[i]->data + 1, &info[i], sizeof(info[i]))) return 108;
    }
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        unsigned i = n % SLOT_COUNT;
        void *pixels = NULL;
        if (gralloc->lock(gralloc, targets[i], GRALLOC_USAGE_SW_WRITE_OFTEN,
                          0, 0, WIDTH, HEIGHT, &pixels) || !pixels) return 113;
        paint(pixels, info[i].stride, n);
        if (gralloc->unlock(gralloc, targets[i]) || buffer(dev, 0, base, targets[i], -1)) return 114;
        if (n < 160 && !(n % 2)) {
            unsigned tick = n / 2, j = SLOT_COUNT + tick % SLOT_COUNT;
            int left = 30 + 2 * (int)tick;
            int fence = render_overlay(socket, info[j], n, tick);
            if (fence < 0) return 112;
            int rc = frame(dev, 0, overlay, (hwc_rect_t){left, 180, left + 240, 280});
            if (!rc) rc = buffer(dev, 0, overlay, targets[j], fence);
            close(fence);
            if (rc) return 118;
        } else if (n == 160 && destroy(dev, 0, overlay)) return 119;
        uint32_t types, requests;
        int32_t mask;
        // No client target is supplied, even when the overlay is retired.
        if (validate(dev, 0, &types, &requests) || types || requests ||
            display_requests(dev, 0, &mask, &requests, NULL, NULL) || mask || requests) return 111;
        int present;
        if (present_display_fn(dev, 0, &present)) return 115;
        uint32_t count = 0;
        if (releases(dev, 0, &count, NULL, NULL) || count > 1) return 129;
        if (count) {
            hwc2_layer_t id;
            int release;
            if (releases(dev, 0, &count, &id, &release) || count != 1 || id != overlay ||
                n >= 160 || n % 2 || release < 0 || !wait_and_close(release)) return 130;
            ++released;
        }
        if (!wait_and_close(present)) return 116;
        if (present >= 0) ++presents;
    }
    if (destroy(dev, 0, base) || hwc2_close(dev)) return 131;
    for (unsigned i = 0; i < POOL_SIZE; ++i)
        if (allocator->free(allocator, targets[i])) return 134;
    if (gralloc_close(allocator)) return 135;
#ifdef AC_DYNAMIC_HWC
    dlclose(alloc_lib);
    dlclose(library);
#endif
    Packet done = {.type = FINISHED, .sequence = FRAME_COUNT,
                   .presents = presents, .overlay_releases = released};
    return send_packet(socket, &done, NULL, 0) ? 0 : 117;
}

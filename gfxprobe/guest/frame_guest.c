#define _GNU_SOURCE
#include "frame_protocol.h"
#include "composer.h"
#include <dlfcn.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <string.h>
#include <hardware/gralloc.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

void ac_render_channel(int fd);

static GLuint compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    return ok ? shader : 0;
}

// All scene content lives in the guest. Both programs target the same host
// context; the host checks the borrowed buffer before exposing it to GL.
// gl_FragCoord may be mediump. Promote before scaling and work in reduced
// ratios to avoid a half-float overflow at x=256 or y=256.
static const char base_shader[] =
    "precision highp float; uniform float counter; void main(){"
    "highp vec2 pos=gl_FragCoord.xy;"
    "vec2 p=floor((floor(pos)*8.+.5)/vec2(15.,25.));"
    "vec3 c=vec3(21.,32.,48.), dim=vec3(51.,68.,96.), cyan=vec3(68.,227.,214.);"
    "float cell=mod(p.x,32.);"
    "if(p.y>=24. && p.y<48. && cell>=4. && cell<28.)"
    " c=mix(dim,cyan,mod(floor(counter/exp2(floor(p.x/32.))),2.));"
    "if(p.y>=124. && p.y<132.) c=dim;"
    "vec2 d=p-vec2(38.+2.*min(counter,180.-counter),128.);"
    "if(dot(d,d)<784.) c=cyan;"
    "if(p.y>=208. && p.y<224. && p.x<floor(((counter+1.)*64.+.5)/45.)) c=vec3(250.,159.,82.);"
    "gl_FragColor=vec4(c/255.,1.); }";
static const char overlay_shader[] =
    "precision highp float; uniform float counter; void main(){"
    "float cell=floor((gl_FragCoord.x-32.)/24.);"
    "float bit=mod(floor(counter/exp2(cell)),2.);"
    "gl_FragColor=vec4(mix(vec3(210.,50.,180.),vec3(240.,220.,50.),bit)/255.,1.); }";

typedef struct { GLuint id; GLint counter; } Program;
static bool link_program(Program *p, const char *fragment) {
    GLuint vs = compile(GL_VERTEX_SHADER,
        "attribute vec2 position; void main(){ gl_Position=vec4(position,0.,1.); }");
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
    if (!vs || !fs) return false;
    p->id = glCreateProgram();
    glAttachShader(p->id, vs); glAttachShader(p->id, fs);
    glBindAttribLocation(p->id, 0, "position");
    glLinkProgram(p->id);
    GLint ok = 0;
    glGetProgramiv(p->id, GL_LINK_STATUS, &ok);
    if (!ok) return false;
    glDeleteShader(vs); glDeleteShader(fs);
    p->counter = glGetUniformLocation(p->id, "counter");
    return p->counter >= 0;
}

static int render_layer(int socket, buffer_handle_t handle, unsigned sequence) {
    // The driver uses the same imported image representation as the SF slice.
    // This process already owns the gralloc loan for the entire draw.
    ClientHandle image;
    memcpy(&image, handle, sizeof(image));
    BufferInfo info = image.info;
    Packet draw = {.type = DRAW, .sequence = sequence, .info = info};
    if (!send_packet(socket, &draw, &image.fd, 1)) return -1;
    static GLuint texture, fbo;
    if (!texture) {
        glGenTextures(1, &texture);
        glGenFramebuffers(1, &fbo);
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, &image);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return -1;
    static Program programs[2];
    bool overlay = info.slot >= SLOT_COUNT;
    Program *program = &programs[overlay];
    if (!program->id && !link_program(program, overlay ? overlay_shader : base_shader)) return -1;
    glUseProgram(program->id);
    glViewport(0, 0, info.width, info.height);
    glEnableVertexAttribArray(0);
    // Green must be invisible after the crop; the base covers its full slot.
    if (overlay) { glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT); }
    GLfloat r = overlay ? .75f : 1.f;
    const GLfloat quad[] = {-r,-r, r,-r, -r,r, r,r};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glUniform1f(program->counter, (GLfloat)(overlay ? sequence / 2 : sequence));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFlush();
    Packet reply;
    int fds[MAX_FDS];
    int n = receive_packet(socket, &reply, fds);
    if (n == 1 && reply.type == DRAW_FENCE && reply.sequence == sequence &&
        reply.info.slot == info.slot) return fds[0];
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
        int usage = GRALLOC_USAGE_HW_COMPOSER | GRALLOC_USAGE_HW_RENDER;
        int stride;
        if (allocator->alloc(allocator, width, height, FORMAT_RGBA8888, usage, &targets[i], &stride) ||
            gralloc->validateBufferSize(gralloc, targets[i], width, height, FORMAT_RGBA8888,
                                        usage, stride)) return 109;
        info[i] = (BufferInfo){i, width, height, stride, FORMAT_RGBA8888};
        if (memcmp(targets[i]->data + 1, &info[i], sizeof(info[i]))) return 108;
    }
    ac_render_channel(socket);
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        unsigned i = n % SLOT_COUNT;
        int base_fence = render_layer(socket, targets[i], n);
        if (base_fence < 0) return 113;
        int base_rc = buffer(dev, 0, base, targets[i], base_fence);
        close(base_fence);
        if (base_rc) return 114;
        if (n < 160 && !(n % 2)) {
            unsigned tick = n / 2, j = SLOT_COUNT + tick % SLOT_COUNT;
            int left = 30 + 2 * (int)tick;
            int fence = render_layer(socket, targets[j], n);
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

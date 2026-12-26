// Offline transport peer. Runs the APK's actual ARM64 guest under qemu-user.
// Mesa checks the shader output. memfd/eventfd test sequencing, not physical sync.
#define _GNU_SOURCE
#include "frame_protocol.h"
#include "../jni/render_executor.h"
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static Packet read_message(int channel, int fds[MAX_FDS], int *count, pid_t child) {
    Packet p;
    *count = receive_packet(channel, &p, fds);
    if (*count < 0) {
        int status;
        close(channel);
        if (waitpid(child, &status, 0) == child) fprintf(stderr, "guest status=%#x\n", status);
        exit(1);
    }
    return p;
}

// Independent integer reference for the guest's floating-point shader.
static uint32_t base_pixel(unsigned col, unsigned row, unsigned n) {
    int x = col * 256 / WIDTH, y = row * 256 / HEIGHT;
    int dx = x - 38 - 2 * (int)(n <= 90 ? n : 180 - n), dy = y - 128;
    if (dx*dx + dy*dy < 28*28) return 0xffd6e344;
    if (y >= 124 && y < 132) return 0xff604433;
    if (y >= 24 && y < 48 && x % 32 >= 4 && x % 32 < 28)
        return (n >> (x/32)) & 1 ? 0xffd6e344 : 0xff604433;
    if (y >= 208 && y < 224 && (unsigned)x < (n+1)*256/FRAME_COUNT) return 0xff529ffa;
    return 0xff302015;
}

// Mesa has no AHardwareBuffer; allocate storage on the actual guest texture.
static bool bind_target(void *data, unsigned texture) {
    const BufferInfo *b = data;
    GLint current;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &current);
    if ((unsigned)current != texture) return false;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, b->width, b->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    return glGetError() == GL_NO_ERROR;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        close(pair[0]);
        char fd[32];
        snprintf(fd, sizeof(fd), "%d", pair[1]);
        assert(!chdir(argv[1]));
        execlp("qemu-aarch64", "qemu-aarch64", "-L", argv[1], "-E", "LD_LIBRARY_PATH=/system/lib64",
               "-E", "AC_MEMFD_PEER=1", "system/bin/frame_guest", fd, (char *)NULL);
        _exit(200);
    }
    close(pair[1]);
    int channel = pair[0];
    assert(!setenv("EGL_PLATFORM", "surfaceless", 1));
    assert(!setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1));
    assert(!setenv("GALLIUM_DRIVER", "llvmpipe", 1));
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig cfg;
    EGLint num;
    assert(eglInitialize(dpy, NULL, NULL) && eglChooseConfig(dpy, attrs, &cfg, 1, &num) && num);
    EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLint dims[] = {EGL_WIDTH, WIDTH, EGL_HEIGHT, HEIGHT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, version);
    EGLSurface surface = eglCreatePbufferSurface(dpy, cfg, dims);
    assert(ctx && surface && eglMakeCurrent(dpy, surface, surface, ctx));
    render_reset();
    RegisteredBuffer pool[POOL_SIZE];
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        bool base = i < SLOT_COUNT;
        BufferInfo b = {i, base ? WIDTH : OVERLAY_W, base ? HEIGHT : OVERLAY_H,
                        base ? 768 : OVERLAY_W, FORMAT_RGBA8888};
        int fd = memfd_create("hwc-peer", MFD_CLOEXEC);
        size_t bytes = b.stride * b.height * 4;
        assert(fd >= 0 && !ftruncate(fd, bytes));
        pool[i].info = b;
        assert(!fstat(fd, &pool[i].identity));
        Packet p = {.type = SHARED_MEMORY, .info = b};
        assert(send_packet(channel, &p, &fd, 1));
        close(fd);
    }
    int active = -1, fds[MAX_FDS], count;
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        Packet p = read_message(channel, fds, &count, pid);
        bool update = n < 160 && !(n % 2);
        for (unsigned layer = 0; layer <= (unsigned)update; ++layer) {
            unsigned slot = layer ? SLOT_COUNT + n/2 % SLOT_COUNT : n % SLOT_COUNT;
            assert(p.type == DRAW && count == 1 && p.sequence == n);
            assert(matches_buffer(&pool[slot], &p.info, fds[0]));
            close(fds[0]);
            assert(render_target(channel, slot, bind_target, &p.info) == 1);
            static uint32_t pixels[WIDTH*HEIGHT];
            glReadPixels(0, 0, p.info.width, p.info.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            assert(!glGetError());
            for (unsigned y = 0; y < p.info.height; ++y) for (unsigned x = 0; x < p.info.width; ++x) {
                uint32_t expected = 0xff00ff00;
                if (!layer) expected = base_pixel(x, y, n);
                else if (x >= 32 && x < 224 && y >= 16 && y < 112)
                    expected = ((n/2) >> ((x-32)/24)) & 1 ? 0xff32dcf0 : 0xffb432d2;
                if (pixels[y*p.info.width+x] != expected) {
                    fprintf(stderr, "seq=%u layer=%u x=%u y=%u got=%08x want=%08x\n",
                            n, layer, x, y, pixels[y*p.info.width+x], expected);
                    abort();
                }
            }
            int acquire = eventfd(2*n + layer + 1, EFD_CLOEXEC | EFD_NONBLOCK);
            Packet fence = {.type = DRAW_FENCE, .sequence = n, .info.slot = slot};
            assert(send_packet(channel, &fence, &acquire, 1));
            close(acquire);
            p = read_message(channel, fds, &count, pid);
        }
        assert(match_frame(&p, fds, count, n, pool, active));
        assert(p.action == (update ? UPDATE : n == 160 ? REMOVE : KEEP));
        assert(p.fences == (update ? 3u : 1u));
        eventfd_t value;
        assert(!eventfd_read(fds[1 + update], &value) && value == 2*n + 1);
        if (update) {
            assert(!eventfd_read(fds[3], &value) && value == 2*n + 2);
            assert(p.dest.left == (int)n + 30 && p.crop.left == 32);
        }
        for (int i = 0; i < count; ++i) close(fds[i]);
        Packet reply = {.type = COMPLETE, .sequence = n, .info.slot = p.info.slot,
                        .action = p.action, .overlay.slot = p.overlay.slot, .fences = PRESENT_FD};
        int out[3], k = 0;
        out[k++] = eventfd(1, EFD_CLOEXEC);
        if (n) { reply.fences |= RELEASE_FD; out[k++] = eventfd(1, EFD_CLOEXEC); }
        if (active >= 0 && (update || p.action == REMOVE)) {
            reply.fences |= OVERLAY_RELEASE_FD;
            out[k++] = eventfd(1, EFD_CLOEXEC);
        }
        if (update) active = p.overlay.slot;
        if (p.action == REMOVE) active = -1;
        assert(send_packet(channel, &reply, out, k));
        while (k) close(out[--k]);
    }
    Packet closed = read_message(channel, fds, &count, pid);
    assert(!count && closed.type == COMPOSER_CLOSED && closed.sequence == FRAME_COUNT &&
           closed.direct_frames == FRAME_COUNT && closed.releases == FRAME_COUNT - 1 && closed.overlay_releases == 1);
    Packet done = read_message(channel, fds, &count, pid);
    assert(!count && done.type == FINISHED && done.sequence == FRAME_COUNT &&
           done.presents == FRAME_COUNT && done.overlay_releases == 79);
    close(channel);
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(dpy, surface);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    puts("PASS ARM64 HWC2: gralloc, 180 GLES bases + 80 overlays pixel checked, 260 acquires, 79 release FDs + 1 retired");
}

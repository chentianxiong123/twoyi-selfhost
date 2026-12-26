// Submit colors through SurfaceFlinger Binder, without access to the HWC channel.
#include <binder/ProcessState.h>
#include <gui/SurfaceComposerClient.h>
#include <gui/SurfaceControl.h>
#include <gui/Surface.h>
#include <android/native_window.h>
#include <gui/ISurfaceComposerClient.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
using namespace android;
// Exercise the actual Android window producer. The only input from the
// launcher is a one-byte pacing token after the preceding frame was shown.
static int window_scene(const sp<SurfaceComposerClient>& client, int step, int frames) {
    constexpr int w = 480, h = 800;
    auto control = client->createSurface(String8("Container window"), w, h,
            PIXEL_FORMAT_RGBA_8888, ISurfaceComposerClient::eFXSurfaceBufferQueue);
    if (!control) { fprintf(stderr, "Window: createSurface failed\n"); return 1; }
    auto surface = control->getSurface();
    if (!surface || SurfaceComposerClient::Transaction().setLayer(control, 5).show(control).apply()) {
        fprintf(stderr, "Window: show failed\n"); return 1;
    }
    ANativeWindow *window = surface.get();
    for (int n = 0; n < frames; ++n) {
        char token;
        if (n && (read(step, &token, 1) != 1 || token != 'N')) return 1;
        ANativeWindow_Buffer b{};
        ARect dirty{0, 0, w, h};
        int rc = ANativeWindow_lock(window, &b, &dirty);
        if (rc || !b.bits || b.width != w || b.height != h || b.stride < w || b.format != PIXEL_FORMAT_RGBA_8888) {
            fprintf(stderr, "Window: lock frame=%d rc=%d %dx%d stride=%d format=%d\n",
                    n, rc, b.width, b.height, b.stride, b.format); return 1;
        }
        // Asymmetric rows expose a flipped EGL image. The top strip encodes
        // the frame number so a stale or repeated buffer never validates.
        int left = (n * 5) % (w - 80), top = 80 + (n * 7) % (h - 160);
        for (int y = 0; y < h; ++y) {
            uint32_t *row = static_cast<uint32_t *>(b.bits) + y * b.stride;
            std::fill_n(row, w, y < 48 ? 0xffc06000u + n : 0xff302010u);
            if (y >= top && y < top+80) std::fill_n(row + left, 80, 0xff60e040u);
        }
        rc = ANativeWindow_unlockAndPost(window);
        if (rc) { fprintf(stderr, "Window: post frame=%d rc=%d\n", n, rc); return 1; }
        if (!n || n+1 == frames) fprintf(stderr, "Window: ANativeWindow posted=%d size=%dx%d stride=%d\n", n+1, w, h, b.stride);
    }
    pause();
    return 0;
}

int main(int argc, char **argv) {
    int frames = argc == 2 ? atoi(argv[1]) : 1;
    const char *channel = getenv("AC_STEP_FD");
    int step = frames > 1 ? (channel ? atoi(channel) : open("/data/next", O_RDONLY | O_CLOEXEC)) : -1;
    if (frames > 1 && step < 0) { perror("Scene: open next"); return 1; }
    ProcessState::self()->startThreadPool();
    auto client = sp<SurfaceComposerClient>::make();
    if (client->initCheck()) { fprintf(stderr, "Scene: no SurfaceFlinger\n"); return 1; }
    if (getenv("AC_WINDOW")) return window_scene(client, step, frames);
    auto layer = client->createSurface(String8("Container scene"), 0, 0, PIXEL_FORMAT_RGBA_8888,
                                       ISurfaceComposerClient::eFXSurfaceEffect);
    if (!layer) { fprintf(stderr, "Scene: createSurface failed\n"); return 1; }
    auto image = client->createSurface(String8("Container image"), 64, 64, PIXEL_FORMAT_RGBA_8888,
                                       ISurfaceComposerClient::eFXSurfaceBufferState);
    constexpr uint32_t usage = GraphicBuffer::USAGE_SW_WRITE_OFTEN;
    auto pixels = sp<GraphicBuffer>::make(64u, 64u, PIXEL_FORMAT_RGBA_8888, 1u,
        uint64_t(usage | GraphicBuffer::USAGE_HW_TEXTURE), "scene");
    void *address = nullptr;
    if (!image || pixels->initCheck() || pixels->lock(usage, &address)) {
        fprintf(stderr, "Scene: image allocation failed\n"); return 1;
    }
    for (int i = 0; i < 4096; ++i) static_cast<uint32_t *>(address)[i] = 0xff00ff00;
    if (pixels->unlock()) return 1;
    auto status = SurfaceComposerClient::Transaction().setBuffer(image, pixels).setLayer(image, 6).setPosition(image, 100, 200)
        .show(image).setLayer(layer, 5)
        .setCrop(layer, Rect(480, 800)).setColor(layer, half3{1.f, 0.f, 0.f}).show(layer).apply();
    fprintf(stderr, "Scene: submitted red background + green buffer, status=%d\n", status);
    if (status) return 1;
    // Pace transactions by completed presents, not wall time. This client can
    // only read a next-frame token; it cannot access rendering or HWC channels.
    for (int n = 1; n < frames; ++n) {
        char token;
        if (read(step, &token, 1) != 1 || token != 'N') return 1;
        auto rc = SurfaceComposerClient::Transaction()
            .setPosition(image, 100 + (n * 37) % 300, 200 + (n * 53) % 500).apply();
        if (rc) { fprintf(stderr, "Scene: move %d failed: %d\n", n, rc); return 1; }
    }
    pause();
}

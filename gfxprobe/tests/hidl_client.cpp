// Independent Android client of the binderized Composer HAL. No direct HWC calls.
#include <android/hardware/graphics/composer/2.1/IComposer.h>
#include <android/hardware/graphics/composer/2.1/IComposerClient.h>
#include <android/hardware/graphics/composer/2.1/IComposerCallback.h>
#include <hidl/HidlTransportSupport.h>
#include <fmq/MessageQueue.h>
#include <android/hardware/graphics/mapper/2.0/IMapper.h>
#include <android/hardware/graphics/allocator/2.0/IAllocator.h>
#include <android/native_window.h>
#include <binder/IServiceManager.h>
#include <binder/ProcessState.h>
#include <binder/IPCThreadState.h>
#include <binder/Parcel.h>
#include <gui/Surface.h>
#include <media/NdkImageReader.h>
#include <vndk/hardware_buffer.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <unistd.h>
extern "C" {
#include "frame_protocol.h"
}
using android::sp;
using namespace android::hardware;
using namespace android::hardware::graphics::composer::V2_1;
using Client = IComposerClient;
using Cmd = Client::Command;
using Queue = MessageQueue<uint32_t, kSynchronizedReadWrite>;
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); _exit(1); } } while (0)

struct Events : IComposerCallback {
    std::atomic<bool> connected{false};
    std::atomic<int64_t> tick{0};
    Return<void> onHotplug(uint64_t id, Connection status) override {
        connected = id == 0 && status == Connection::CONNECTED;
        return Void();
    }
    Return<void> onRefresh(uint64_t) override { return Void(); }
    Return<void> onVsync(uint64_t id, int64_t ns) override {
        if (!id) tick = ns;
        return Void();
    }
};

using Mapper = graphics::mapper::V2_0::IMapper;
using MapError = graphics::mapper::V2_0::Error;
using Allocator = graphics::allocator::V2_0::IAllocator;
using Usage = graphics::common::V1_0::BufferUsage;
using Format = graphics::common::V1_0::PixelFormat;

static uint32_t op(Cmd cmd, unsigned length) { return uint32_t(cmd) | length; }

static uint32_t float_word(float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

static void fill(void *ptr, uint32_t stride, unsigned n) {
    auto *pixels = static_cast<uint32_t *>(ptr);
    for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < WIDTH; ++x)
        pixels[y * stride + x] = 0xff000000 | (((y << 9) | x) ^ (n * 0x010101u));
}

struct Presenter {
    sp<Client> client;
    uint64_t layer;
    Queue input{256};
    std::unique_ptr<Queue> output;

    Presenter(const sp<Client>& c, uint64_t id) : client(c), layer(id) {
        CHECK(client->setClientTargetSlotCount(0, SLOT_COUNT) == Error::NONE);
        CHECK(input.isValid() && client->setInputCommandQueue(*input.getDesc()) == Error::NONE);
    }

    void present(unsigned n, const native_handle_t *buffer, bool direct = false) {
        unsigned slot = n % SLOT_COUNT;
        bool cached = n >= SLOT_COUNT;
        hidl_vec<hidl_handle> handles;
        if (!cached) {
            handles.resize(1);
            handles[0] = buffer;
        }
        const uint32_t index = cached ? uint32_t(Client::HandleIndex::CACHED) : 0;
        const uint32_t empty = uint32_t(Client::HandleIndex::EMPTY);
        uint32_t setup[] = {
            op(Cmd::SELECT_DISPLAY, 2), 0, 0,
            op(Cmd::SELECT_LAYER, 2), uint32_t(layer), uint32_t(layer >> 32),
            op(Cmd::SET_LAYER_COMPOSITION_TYPE, 1), uint32_t(Client::Composition::DEVICE),
        };
        // Direct mode deliberately sends no client target. The layer slot cache
        // belongs to Composer and is independent of its client target cache.
        uint32_t device[] = {
            op(Cmd::SET_LAYER_DISPLAY_FRAME, 4), 0, 0, WIDTH, HEIGHT,
            op(Cmd::SET_LAYER_SOURCE_CROP, 4), 0, 0, float_word(WIDTH), float_word(HEIGHT),
            op(Cmd::SET_LAYER_BUFFER, 3), slot, index, empty,
            op(Cmd::VALIDATE_DISPLAY, 0), op(Cmd::PRESENT_DISPLAY, 0),
        };
        uint32_t fallback[] = {
            op(Cmd::VALIDATE_DISPLAY, 0), op(Cmd::ACCEPT_DISPLAY_CHANGES, 0),
            op(Cmd::SET_CLIENT_TARGET, 4), slot, index, empty, 0, op(Cmd::PRESENT_DISPLAY, 0),
        };
        size_t length = std::size(setup);
        CHECK(input.write(setup, length));
        size_t tail = direct ? std::size(device) : std::size(fallback);
        CHECK(input.write(direct ? device : fallback, tail));
        length += tail;
        bool negotiated = false, presented = false;
        CHECK(client->executeCommands(length, handles, [&](Error e, bool changed, unsigned count,
                                                           const hidl_vec<hidl_handle>& fds) {
            CHECK(e == Error::NONE && count && count <= 256);
            if (changed || !output) {
                CHECK(client->getOutputCommandQueue([&](Error status, const auto& desc) {
                    CHECK(status == Error::NONE);
                    output = std::make_unique<Queue>(desc, false);
                }).isOk());
            }
            uint32_t reply[256];
            CHECK(output && output->isValid() && output->read(reply, count));
            for (unsigned at = 0; at < count;) {
                auto cmd = Cmd(reply[at] & 0xffff0000);
                unsigned size = reply[at++] & 0xffff;
                CHECK(size <= count - at);
                auto *args = reply + at;
                if (cmd == Cmd::SET_ERROR) {
                    CHECK(size == 2);
                    fprintf(stderr, "composer error %u at command word %u\n", args[1], args[0]);
                    _exit(1);
                } else if (cmd == Cmd::SET_CHANGED_COMPOSITION_TYPES) {
                    CHECK(size == 3 && (args[0] | (uint64_t(args[1]) << 32)) == layer &&
                          args[2] == uint32_t(Client::Composition::CLIENT));
                    negotiated = true;
                } else if (cmd == Cmd::SET_DISPLAY_REQUESTS) {
                    CHECK(size >= 1 && args[0] == 0);
                } else if (cmd == Cmd::SET_PRESENT_FENCE) {
                    CHECK(size == 1 && args[0] < fds.size());
                    const native_handle_t *h = fds[args[0]].getNativeHandle();
                    uint64_t value = 0;
                    CHECK(h && h->numFds == 1 && read(h->data[0], &value, sizeof(value)) == sizeof(value)
                          && value == n + 1);
                    presented = true;
                }
                at += size;
            }
        }).isOk());
        CHECK(negotiated == !direct && presented);
    }
};

static void submit_buffers(Presenter& display) {
    auto mapper = Mapper::getService();
    auto allocator = Allocator::getService();
    CHECK(mapper && !mapper->isRemote() && allocator && allocator->isRemote());
    hidl_vec<uint32_t> descriptor;
    constexpr auto write = uint64_t(Usage::CPU_WRITE_OFTEN);
    CHECK(mapper->createDescriptor({WIDTH, HEIGHT, 1, Format::RGBA_8888,
          write | uint64_t(Usage::COMPOSER_CLIENT_TARGET)}, [&](MapError e, const auto& d) {
        CHECK(e == MapError::NONE); descriptor = d;
    }).isOk());
    void *buffers[SLOT_COUNT] = {};
    uint32_t stride = 0;
    CHECK(allocator->allocate(descriptor, SLOT_COUNT, [&](MapError e, uint32_t pitch, const auto& handles) {
        CHECK(e == MapError::NONE && handles.size() == SLOT_COUNT && pitch >= WIDTH);
        stride = pitch;
        for (unsigned i = 0; i < SLOT_COUNT; ++i) {
            CHECK(mapper->importBuffer(handles[i], [&](MapError result, void *ptr) {
                CHECK(result == MapError::NONE && ptr); buffers[i] = ptr;
            }).isOk());
        }
    }).isOk());
    for (unsigned n = 0; n < 4; ++n) {
        void *buffer = buffers[n % SLOT_COUNT];
        CHECK(mapper->lock(buffer, write, {0, 0, WIDTH, HEIGHT}, {}, [&](MapError e, void *ptr) {
            CHECK(e == MapError::NONE && ptr);
            fill(ptr, stride, n);
        }).isOk());
        CHECK(mapper->unlock(buffer, [](MapError e, const hidl_handle& fence) {
            CHECK(e == MapError::NONE && !fence.getNativeHandle());
        }).isOk());
        display.present(n, static_cast<native_handle_t *>(buffer));
    }
    for (auto buffer : buffers) CHECK(mapper->freeBuffer(buffer) == MapError::NONE);
}

static void paint(ANativeWindow *window, unsigned n) {
    ANativeWindow_Buffer b{};
    ARect dirty{0, 0, WIDTH, HEIGHT};
    CHECK(ANativeWindow_lock(window, &b, &dirty) == 0);
    CHECK(b.bits && b.width == WIDTH && b.height == HEIGHT && b.stride >= WIDTH &&
          b.format == FORMAT_RGBA8888);
    fill(b.bits, b.stride, n);
    CHECK(ANativeWindow_unlockAndPost(window) == 0);
}

using android::Surface;
using android::IGraphicBufferProducer;
static const android::String16 kPainter("container.window.painter");
constexpr uint32_t DRAW_FRAME = android::IBinder::FIRST_CALL_TRANSACTION;

// Only a queue endpoint and frame number cross this test RPC. Android's
// IGraphicBufferProducer handles dequeue/requestBuffer/queueBuffer itself.
struct Painter : android::BBinder {
    sp<Surface> surface;
    android::status_t onTransact(uint32_t code, const android::Parcel& data, android::Parcel *reply,
                                 uint32_t flags) override {
        if (code != DRAW_FRAME) return BBinder::onTransact(code, data, reply, flags);
        uint32_t n = data.readUint32();
        if (!n) {
            auto binder = data.readStrongBinder();
            CHECK(binder && binder->remoteBinder());
            auto producer = android::interface_cast<IGraphicBufferProducer>(binder);
            CHECK(producer && !surface);
            surface = sp<Surface>::make(producer);
        }
        CHECK(surface);
        paint(surface.get(), n);
        return reply->writeUint32(n);
    }
};

static void submit_window(Presenter& display, bool remote) {
    AImageReader *reader = nullptr;
    CHECK(AImageReader_newWithUsage(WIDTH, HEIGHT, AIMAGE_FORMAT_RGBA_8888,
          AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, SLOT_COUNT, &reader) == AMEDIA_OK);
    ANativeWindow *window = nullptr;
    CHECK(AImageReader_getWindow(reader, &window) == AMEDIA_OK && window);
    sp<android::IBinder> painter;
    if (remote) {
        android::ProcessState::self()->startThreadPool();
        auto sm = android::defaultServiceManager();
        CHECK(sm);
        painter = sm->waitForService(kPainter);
        CHECK(painter && painter->remoteBinder());
    }
    AImage *previous = nullptr;
    const unsigned frames = remote ? FRAME_COUNT : 4;
    for (unsigned n = 0; n < frames; ++n) {
        if (remote) {
            android::Parcel data, reply;
            CHECK(data.writeUint32(n) == 0);
            if (!n) {
                auto producer = static_cast<Surface *>(window)->getIGraphicBufferProducer();
                CHECK(data.writeStrongBinder(android::IInterface::asBinder(producer)) == 0);
            }
            CHECK(painter->transact(DRAW_FRAME, data, &reply) == 0);
            uint32_t done;
            CHECK(reply.readUint32(&done) == 0 && done == n);
        } else {
            paint(window, n);
        }
        AImage *image = nullptr;
        CHECK(AImageReader_acquireNextImage(reader, &image) == AMEDIA_OK && image);
        AHardwareBuffer *buffer = nullptr;
        CHECK(AImage_getHardwareBuffer(image, &buffer) == AMEDIA_OK && buffer);
        const native_handle_t *handle = AHardwareBuffer_getNativeHandle(buffer);
        CHECK(handle);
        display.present(n, handle, remote);
        // HWC waits for the previous target's release before returning from present.
        if (previous) AImage_delete(previous);
        previous = image;
    }
    AImage_delete(previous);
    AImageReader_delete(reader);
    if (remote) puts("PASS remote IGraphicBufferProducer -> fullscreen DEVICE, no client target");
    puts("PASS ANativeWindow -> BufferQueue -> AImageReader -> Composer");
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--painter")) {
        android::ProcessState::self()->startThreadPool();
        auto sm = android::defaultServiceManager();
        CHECK(sm && sm->addService(kPainter, sp<Painter>::make()) == 0);
        android::IPCThreadState::self()->joinThreadPool();
        return 1;
    }
    bool remote = argc == 2 && !strcmp(argv[1], "--remote");
    CHECK(argc == 1 || remote || (argc == 2 && !strcmp(argv[1], "--window")));
    configureRpcThreadpool(3, false);
    auto service = IComposer::getService("default");
    CHECK(service && service->isRemote());
    sp<Client> client;
    CHECK(service->createClient([&](Error e, const sp<Client>& c) {
        CHECK(e == Error::NONE); client = c;
    }).isOk());
    CHECK(client && client->isRemote());
    auto events = sp<Events>::make();
    CHECK(client->registerCallback(events).isOk());
    for (int n = 0; n < 200 && !events->connected; ++n) usleep(10000);
    CHECK(events->connected);
    std::string name;
    CHECK(client->getDisplayName(0, [&](Error e, const hidl_string& s) {
        CHECK(e == Error::NONE); name = s.c_str();
    }).isOk());
    CHECK(name == "AndroidContainer");
    auto attr = [&](Client::Attribute a) {
        int result = -1;
        CHECK(client->getDisplayAttribute(0, 0, a, [&](Error e, int32_t v) {
            CHECK(e == Error::NONE); result = v;
        }).isOk());
        return result;
    };
    CHECK(attr(Client::Attribute::WIDTH) == WIDTH && attr(Client::Attribute::HEIGHT) == HEIGHT);
    CHECK(attr(Client::Attribute::VSYNC_PERIOD) == 16666667);
    CHECK(client->setPowerMode(0, Client::PowerMode::ON) == Error::NONE);
    CHECK(client->setVsyncEnabled(0, Client::Vsync::ENABLE) == Error::NONE);
    for (int n = 0; n < 200 && !events->tick; ++n) usleep(10000);
    CHECK(events->tick > 0);
    CHECK(client->setVsyncEnabled(0, Client::Vsync::DISABLE) == Error::NONE);
    uint64_t layer = 0;
    CHECK(client->createLayer(0, 2, [&](Error e, uint64_t id) {
        CHECK(e == Error::NONE); layer = id;
    }).isOk());
    CHECK(layer != 0);
    Presenter display(client, layer);
    if (argc == 2) submit_window(display, remote);
    else submit_buffers(display);
    CHECK(client->destroyLayer(0, layer) == Error::NONE);
    puts("PASS remote Composer 2.1: AndroidContainer 480x800, hotplug, vsync, allocation, FMQ present, cached slots");
    return 0;
}

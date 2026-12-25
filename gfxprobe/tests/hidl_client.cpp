// Independent Android client of the binderized Composer HAL. No direct HWC calls.
#include <android/hardware/graphics/composer/2.1/IComposer.h>
#include <android/hardware/graphics/composer/2.1/IComposerClient.h>
#include <android/hardware/graphics/composer/2.1/IComposerCallback.h>
#include <hidl/HidlTransportSupport.h>
#include <fmq/MessageQueue.h>
#include <android/hardware/graphics/mapper/2.0/IMapper.h>
#include <android/hardware/graphics/allocator/2.0/IAllocator.h>
#include <atomic>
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

static void submit(const sp<Client>& client, uint64_t layer) {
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
    CHECK(client->setClientTargetSlotCount(0, SLOT_COUNT) == Error::NONE);
    Queue input(256);
    CHECK(input.isValid() && client->setInputCommandQueue(*input.getDesc()) == Error::NONE);
    std::unique_ptr<Queue> output;
    for (unsigned n = 0; n < 4; ++n) {
        unsigned slot = n % SLOT_COUNT;
        void *buffer = buffers[slot];
        CHECK(mapper->lock(buffer, write, {0, 0, WIDTH, HEIGHT}, {}, [&](MapError e, void *ptr) {
            CHECK(e == MapError::NONE && ptr);
            auto *pixels = static_cast<uint32_t *>(ptr);
            for (unsigned y = 0; y < HEIGHT; ++y) for (unsigned x = 0; x < WIDTH; ++x)
                pixels[y * stride + x] = 0xff000000 | (n << 20) | (y << 9) | x;
        }).isOk());
        CHECK(mapper->unlock(buffer, [](MapError e, const hidl_handle& fence) {
            CHECK(e == MapError::NONE && !fence.getNativeHandle());
        }).isOk());
        bool cached = n >= SLOT_COUNT;
        hidl_vec<hidl_handle> handles;
        if (!cached) {
            handles.resize(1);
            handles[0].setTo(static_cast<native_handle_t *>(buffer), false);
        }
        // Ask for DEVICE so the reply must negotiate CLIENT. Then use the
        // real HIDL slot cache on the second pass (no native handles sent).
        uint32_t words[] = {
            op(Cmd::SELECT_DISPLAY, 2), 0, 0,
            op(Cmd::SELECT_LAYER, 2), uint32_t(layer), uint32_t(layer >> 32),
            op(Cmd::SET_LAYER_COMPOSITION_TYPE, 1), uint32_t(Client::Composition::DEVICE),
            op(Cmd::VALIDATE_DISPLAY, 0), op(Cmd::ACCEPT_DISPLAY_CHANGES, 0),
            op(Cmd::SET_CLIENT_TARGET, 4), slot, cached ? uint32_t(Client::HandleIndex::CACHED) : 0,
            uint32_t(Client::HandleIndex::EMPTY), 0, op(Cmd::PRESENT_DISPLAY, 0),
        };
        constexpr size_t length = sizeof(words) / sizeof(words[0]);
        CHECK(input.write(words, length));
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
        CHECK(negotiated && presented);
    }
    for (auto buffer : buffers) CHECK(mapper->freeBuffer(buffer) == MapError::NONE);
}

int main() {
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
    submit(client, layer);
    CHECK(client->destroyLayer(0, layer) == Error::NONE);
    puts("PASS remote Composer 2.1: AndroidContainer 480x800, hotplug, vsync, allocation, FMQ present, cached targets");
    return 0;
}

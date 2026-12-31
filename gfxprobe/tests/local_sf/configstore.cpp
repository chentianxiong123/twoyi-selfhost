// Display policy for the container's single portrait SDR compositor.
#include <android/hardware/configstore/1.1/ISurfaceFlingerConfigs.h>
#include <hidl/HidlTransportSupport.h>
#include <cstdio>

namespace {
using namespace android::hardware;
using namespace android::hardware::configstore::V1_1;

class DisplayConfig final : public ISurfaceFlingerConfigs {
public:
    // Unspecified timings and limits leave SurfaceFlinger's defaults intact.
    Return<void> vsyncEventPhaseOffsetNs(vsyncEventPhaseOffsetNs_cb cb) override { cb({}); return Void(); }
    Return<void> vsyncSfEventPhaseOffsetNs(vsyncSfEventPhaseOffsetNs_cb cb) override { cb({}); return Void(); }
    Return<void> presentTimeOffsetFromVSyncNs(presentTimeOffsetFromVSyncNs_cb cb) override { cb({}); return Void(); }
    Return<void> maxVirtualDisplaySize(maxVirtualDisplaySize_cb cb) override { cb({}); return Void(); }
    Return<void> maxFrameBufferAcquiredBuffers(maxFrameBufferAcquiredBuffers_cb cb) override { cb({}); return Void(); }
    Return<void> hasSyncFramework(hasSyncFramework_cb cb) override { cb({}); return Void(); }
    Return<void> useContextPriority(useContextPriority_cb cb) override { cb({true, false}); return Void(); }
    Return<void> hasWideColorDisplay(hasWideColorDisplay_cb cb) override { cb({true, false}); return Void(); }
    Return<void> hasHDRDisplay(hasHDRDisplay_cb cb) override { cb({true, false}); return Void(); }
    Return<void> useHwcForRGBtoYUV(useHwcForRGBtoYUV_cb cb) override { cb({true, false}); return Void(); }
    Return<void> useVrFlinger(useVrFlinger_cb cb) override { cb({true, false}); return Void(); }
    // The launcher already owns the separate allocator role.
    Return<void> startGraphicsAllocatorService(startGraphicsAllocatorService_cb cb) override {
        cb({true, false});
        return Void();
    }
    Return<void> primaryDisplayOrientation(primaryDisplayOrientation_cb cb) override {
        cb({true, DisplayOrientation::ORIENTATION_0});
        return Void();
    }
};
}

int main() {
    android::hardware::configureRpcThreadpool(1, true);
    auto service = android::sp<DisplayConfig>::make();
    if (service->registerAsService() != android::OK) return 1;
    fprintf(stderr, "ContainerConfig: portrait SDR, separate allocator\n");
    android::hardware::joinRpcThreadpool();
    return 1;
}

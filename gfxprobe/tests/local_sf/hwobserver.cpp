// Separate process on the guest bus. Check actual replies, not the ready property.
#include <android/hidl/manager/1.2/IServiceManager.h>
#include <hidl/HidlTransportSupport.h>
#include <hidl/ServiceManagement.h>
#include <hwbinder/ProcessState.h>
#include <atomic>
#include <cstdio>
#include <unistd.h>

namespace {
constexpr auto config = "android.hardware.configstore@1.1::ISurfaceFlingerConfigs";
class Notification final : public android::hidl::manager::V1_0::IServiceNotification {
public:
    std::atomic<bool> seen{false};
    android::hardware::Return<void> onRegistration(const android::hardware::hidl_string &fq,
            const android::hardware::hidl_string &name, bool preexisting) override {
        seen = fq == config && name == "default" && preexisting;
        return android::hardware::Void();
    }
};
}

bool observe_hidl() {
    using namespace android::hardware;
    using android::hidl::base::V1_0::IBase;
    using android::hidl::manager::V1_2::IServiceManager;
    using Transport = IServiceManager::Transport;
    using Service = android::sp<IBase>;
    static const bool started = [] {
        configureRpcThreadpool(1, false);
        ProcessState::self()->startThreadPool();
        return true;
    }();
    (void)started;
    auto manager = defaultServiceManager1_2();
    if (!manager || !manager->isRemote()) return false;
    constexpr auto parent = "android.hardware.configstore@1.0::ISurfaceFlingerConfigs";
    constexpr auto mapper = "android.hardware.graphics.mapper@2.0::IMapper";
    constexpr auto absent = "android.hardware.graphics.allocator@4.0::IAllocator";
    if (manager->getTransport(config, "default").withDefault(Transport::EMPTY) != Transport::HWBINDER ||
        manager->getTransport(mapper, "default").withDefault(Transport::EMPTY) != Transport::PASSTHROUGH ||
        manager->getTransport(absent, "default").withDefault(Transport::HWBINDER) != Transport::EMPTY ||
        manager->getTransport(config, "other").withDefault(Transport::HWBINDER) != Transport::EMPTY) return false;
    auto current = manager->get(config, "default").withDefault(Service());
    auto inherited = manager->get(parent, "default").withDefault(Service());
    if (!current || !current->isRemote() || !inherited || !interfacesEqual(current, inherited)) return false;
    // Attempt registration from the same Linux UID but a different role.
    if (manager->addWithChain("default", current, {config, parent, IBase::descriptor}).withDefault(true)) return false;
    auto after = manager->get(parent, "default").withDefault(Service());
    if (!after || !interfacesEqual(current, after) || !after->ping().isOk()) return false;
    auto cb = android::sp<Notification>::make();
    if (!manager->registerForNotifications(config, "default", cb).withDefault(false)) return false;
    for (int i = 0; i < 100 && !cb->seen; ++i) usleep(10000);
    if (!manager->unregisterForNotifications(config, "default", cb).withDefault(false) || !cb->seen) return false;
    fprintf(stderr, "query HIDL configstore inherited=ok mapper=passthrough absent=empty publisher=denied ping=ok notification=ok\n");
    return true;
}

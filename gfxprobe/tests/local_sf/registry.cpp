// Private Android 13 graphics registry. No host service or kernel Binder access.
#include <android/os/BnServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/IPermissionController.h>
#include <utils/String8.h>
#include <binder/ProcessState.h>
#include <sys/system_properties.h>
#include <sys/socket.h>
#include <poll.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
using namespace android;
using namespace android::os;
using binder::Status;
using std::string;
using std::vector;
using std::optional;

// Only the scene launched alongside this guest display may manage its layers.
// This object exists solely on the app-private guest bus.
class GraphicsPolicy final : public BnPermissionController {
    const pid_t sf, scene;
public:
    GraphicsPolicy(pid_t sf, pid_t scene) : sf(sf), scene(scene) {}
    bool checkPermission(const String16 &permission, int32_t pid, int32_t uid) override {
        auto ipc = IPCThreadState::self();
        bool allowed = ipc->getCallingPid() == sf && ipc->getCallingUid() == getuid() &&
                       pid == scene && uid == int32_t(getuid()) &&
                       permission == String16("android.permission.ACCESS_SURFACE_FLINGER");
        fprintf(stderr,"GraphicsPolicy: %s pid=%d uid=%d allowed=%d\n",String8(permission).c_str(),pid,uid,allowed);
        return allowed;
    }
    int32_t noteOp(const String16 &, int32_t, const String16 &) override { return 2; } // MODE_ERRORED
    void getPackagesForUid(uid_t, Vector<String16> &) override {}
    bool isRuntimePermission(const String16 &) override { return false; }
    int getPackageUid(const String16 &, int) override { return -1; }
};

// One polling thread. The launcher owns the lifetime of all peers and shuts
// down the slice as a unit if a peer dies. No lazy activation or replacement.
class Registry final : public BnServiceManager {
    struct Entry {
        string name;
        sp<IBinder> service;
        sp<IServiceCallback> waiter;
    } entries[2] = {{"SurfaceFlinger", {}, {}}, {"SurfaceFlingerAIDL", {}, {}}};
    Entry *find(const string &name) {
        for (auto &e : entries) if (name == e.name) return &e;
        return nullptr;
    }
    static Status unsupported() { return Status::fromStatusT(UNKNOWN_TRANSACTION); }
public:
    pid_t publisher = -1;
    sp<GraphicsPolicy> policy;
    Status getService(const string &name, sp<IBinder> *out) override {
        auto e = find(name);
        *out = e ? e->service : nullptr;
        if (name == "permission") *out = policy;
        return Status::ok();
    }
    Status checkService(const string &name, sp<IBinder> *out) override { return getService(name, out); }
    Status addService(const string &name, const sp<IBinder> &service, bool, int32_t) override {
        auto e = find(name);
        auto ipc = IPCThreadState::self();
        pid_t pid = ipc->getCallingPid();
        fprintf(stderr,"Registry: add %s pid=%d expected=%d uid=%u\n",name.c_str(),pid,publisher,ipc->getCallingUid());
        if (!e || !service || e->service || publisher <= 0 || pid != publisher || ipc->getCallingUid() != getuid())
            return Status::fromExceptionCode(Status::EX_SECURITY);
        e->service = service;
        if (e->waiter) e->waiter->onRegistration(name, service);
        return Status::ok();
    }
    Status registerForNotifications(const string &name, const sp<IServiceCallback> &cb) override {
        auto e = find(name);
        if (!e || !cb || e->waiter) return unsupported();
        e->waiter = cb;
        if (e->service) return cb->onRegistration(name,e->service);
        return Status::ok();
    }
    Status unregisterForNotifications(const string &name, const sp<IServiceCallback> &cb) override {
        auto e = find(name);
        if (!e || !e->waiter || IInterface::asBinder(e->waiter) != IInterface::asBinder(cb)) return unsupported();
        e->waiter.clear();
        return Status::ok();
    }
    Status isDeclared(const string &, bool *out) override { *out = false; return Status::ok(); }
    Status listServices(int32_t, vector<string> *out) override {
        for (auto &e : entries) if (e.service) out->push_back(e.name);
        return Status::ok();
    }
    Status getDeclaredInstances(const string &, vector<string> *) override { return unsupported(); }
    Status updatableViaApex(const string &, optional<string> *) override { return unsupported(); }
    Status getConnectionInfo(const string &, optional<ConnectionInfo> *) override { return unsupported(); }
    Status registerClientCallback(const string &, const sp<IBinder> &, const sp<IClientCallback> &) override { return unsupported(); }
    Status tryUnregisterService(const string &, const sp<IBinder> &) override { return unsupported(); }
    Status getServiceDebugInfo(vector<ServiceDebugInfo> *) override { return unsupported(); }
};

// The compatibility image embeds its socket transport in libbinder. Keep
// that bootstrap separate from the service directory and the host APK.
extern "C" int virtual_binder_driver_main(const char *, int) __attribute__((weak));

int main() {
    const char *channel = getenv("AC_REGISTRY_FD");
    if (!channel) return 1;
    int fd = atoi(channel);
    constexpr auto driver = "/dev/vbinder";
    if (!virtual_binder_driver_main || virtual_binder_driver_main(driver, 0)) return 1;
    auto process = ProcessState::initWithDriver(driver);
    process->setThreadPoolMaxThreadCount(0);
    auto registry = sp<Registry>::make();
    auto ipc = IPCThreadState::self();
    ipc->setTheContextObject(registry);
    if (!process->becomeContextManager()) { fprintf(stderr,"Registry: no context manager\n"); return 1; }
    pollfd p = {-1, POLLIN, 0};
    if (ipc->setupPolling(&p.fd) || __system_property_set("servicemanager.ready","true")) return 2;
    // Launcher publishes the exact child PID before any request is dispatched.
    pid_t peers[2];
    if (recv(fd,peers,sizeof(peers),MSG_TRUNC) != sizeof(peers) || peers[0] <= 0 || peers[1] <= 0) return 3;
    registry->publisher = peers[0];
    registry->policy = sp<GraphicsPolicy>::make(peers[0],peers[1]);
    close(fd);
    while (TEMP_FAILURE_RETRY(poll(&p,1,-1)) == 1 && (p.revents & POLLIN)) ipc->handlePolledCommands();
    return 4;
}

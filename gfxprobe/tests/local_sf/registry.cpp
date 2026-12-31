// Private Android 13 graphics registry. No host service or kernel Binder access.
#include "app_data.h"
#include "binder_identity.h"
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
#include <map>
#include <binder/IServiceManager.h>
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
        sp<IBinder> service;
        sp<IServiceCallback> waiter;
    };
    std::map<string, Entry> entries{{"SurfaceFlinger", {}}, {"SurfaceFlingerAIDL", {}}};
    Entry *find(const string &name) {
        auto it = entries.find(name);
        return it == entries.end() ? nullptr : &it->second;
    }
    static Status unsupported() { return Status::fromStatusT(UNKNOWN_TRANSACTION); }
public:
    pid_t publisher = -1, server = -1;
    sp<GraphicsPolicy> policy;
    void startServer(pid_t pid) {
        server = pid;
        entries["installd"].service = sp<AppData>::make(pid, binder_guest_uid(pid, getuid()));
    }
    Status getService(const string &name, sp<IBinder> *out) override {
        auto e = find(name);
        *out = e ? e->service : nullptr;
        if (name == "permission" && !*out) *out = policy;
        return Status::ok();
    }
    Status checkService(const string &name, sp<IBinder> *out) override { return getService(name, out); }
    Status addService(const string &name, const sp<IBinder> &service, bool, int32_t) override {
        auto e = find(name);
        auto ipc = IPCThreadState::self();
        pid_t pid = ipc->getCallingPid();
        bool graphics = name == "SurfaceFlinger" || name == "SurfaceFlingerAIDL";
        pid_t expected = graphics ? publisher : server;
        fprintf(stderr,"Registry: add %s pid=%d expected=%d uid=%u\n",name.c_str(),pid,expected,ipc->getCallingUid());
        if (!service || (e && e->service) || expected <= 0 || pid != expected ||
            ipc->getCallingUid() != uid_t(binder_guest_uid(expected, getuid())) ||
            name.empty() || name.size() > 127 || (!e && entries.size() >= 512))
            return Status::fromExceptionCode(Status::EX_SECURITY);
        if (!e) e = &entries[name];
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
    Status isDeclared(const string &name, bool *out) override {
        *out = server > 0 && name == "android.hardware.health.IHealth/default" && find(name);
        return Status::ok();
    }
    Status listServices(int32_t, vector<string> *out) override {
        for (auto &e : entries) if (e.second.service) out->push_back(e.first);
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

// Fixed Android 13 AIDL contracts. A successful ping alone says nothing
// about the display list or whether package scanning produced usable state.
static bool query(const sp<IBinder> &service, const String16 &descriptor) {
    Parcel request, reply;
    Status result;
    if (descriptor == String16("android.os.storage.IStorageManager")) {
        // Public QPR3 IStorageManager.Stub: supportsCheckpoint=85. This is a
        // capability query, not proof of a vold daemon or an encrypted volume.
        request.writeInterfaceToken(descriptor);
        int32_t supported = -1;
        if (service->transact(85,request,&reply) || result.readFromParcel(reply) ||
                !result.isOk() || reply.readInt32(&supported) || supported || reply.dataAvail()) return false;
        // The independent observer has no STORAGE_INTERNAL or mount-format
        // permission. These calls must fail before a backend can be invoked.
        for (uint32_t code : {67u, 68u, 86u, 87u}) {
            Parcel deniedRequest, deniedReply;
            Status denied;
            deniedRequest.writeInterfaceToken(descriptor);
            if (code == 67 || code == 68) {
                deniedRequest.writeString16(static_cast<const char16_t *>(nullptr), 0);
                deniedRequest.writeInt32(0); // user0
                if (code == 67) deniedRequest.writeInt32(0); // serial
                deniedRequest.writeInt32(3); // DE | CE
            } else if (code == 86) deniedRequest.writeInt32(1);
            if (service->transact(code,deniedRequest,&deniedReply) || denied.readFromParcel(deniedReply) ||
                    denied.exceptionCode() != Status::EX_SECURITY) return false;
        }
        fprintf(stderr,"query storage checkpoint=0 unauthorized prepare/destroy/start/needs denied\n");
        return true;
    }
    if (descriptor == String16("io.androidcontainer.IStorageAccess")) {
        // This independent observer is not the preinstalled consent UI. Both
        // disclosure and mutation must fail before examining a target package.
        for (uint32_t code : {uint32_t(IBinder::FIRST_CALL_TRANSACTION),
                              uint32_t(IBinder::FIRST_CALL_TRANSACTION + 1)}) {
            Parcel request, reply;
            Status denied;
            request.writeInterfaceToken(descriptor);
            request.writeString16(String16("me.zhanghai.android.files"));
            if (code == IBinder::FIRST_CALL_TRANSACTION + 1) request.writeInt32(1);
            if (service->transact(code,request,&reply) || denied.readFromParcel(reply) ||
                    denied.exceptionCode() != Status::EX_SECURITY) return false;
        }
        fprintf(stderr,"query storage access unauthorized read/write denied\n");
        return true;
    }
    if (descriptor == String16("android.hardware.display.IDisplayManager")) {
        request.writeInterfaceToken(descriptor);
        request.writeInt32(0); // getDisplayIds(includeDisabled=false)
        if (service->transact(2,request,&reply) || result.readFromParcel(reply) || !result.isOk()) return false;
        int32_t count, id;
        if (reply.readInt32(&count) || count < 1 || count > 64) return false;
        for (int i = 0; i < count; ++i) {
            if (reply.readInt32(&id)) return false;
            if (!id) {
                fprintf(stderr,"query display default=0 count=%d\n",count);
                return true;
            }
        }
        return false;
    }
    if (descriptor == String16("android.content.pm.IPackageManager")) {
        request.writeInterfaceToken(descriptor);
        request.writeString16(String16("android"));
        request.writeInt64(0); // getPackageUid(package, flags, user)
        request.writeInt32(0);
        int32_t uid;
        if (service->transact(5,request,&reply) || result.readFromParcel(reply) || !result.isOk() ||
            reply.readInt32(&uid) || uid < 0) return false;
        fprintf(stderr,"query package android uid=%d\n",uid);
    }
    if (descriptor == String16("android.os.IBatteryPropertiesRegistrar")) {
        request.writeInterfaceToken(descriptor);
        request.writeInt32(4); // BatteryManager.BATTERY_PROPERTY_CAPACITY
        int32_t status, present;
        int64_t level;
        if (service->transact(1,request,&reply) || result.readFromParcel(reply) || !result.isOk() ||
            reply.readInt32(&status) || status || reply.readInt32(&present) || present != 1 ||
            reply.readInt64(&level) || level < 0 || level > 100) return false;
        fprintf(stderr,"query battery capacity=%lld\n",(long long)level);
    }
    if (descriptor == String16("android.view.IWindowManager")) {
        request.writeInterfaceToken(descriptor);
        request.writeInt32(0); // getInitialDisplaySize(displayId), image's transaction 6
        int32_t present, width, height;
        if (service->transact(6,request,&reply) || result.readFromParcel(reply) || !result.isOk() ||
            reply.readInt32(&present) || present != 1 || reply.readInt32(&width) ||
            reply.readInt32(&height) || width <= 0 || height <= 0 || reply.dataAvail()) return false;
        fprintf(stderr,"query window default=0 size=%dx%d\n",width,height);
    }
    if (descriptor == String16("android.location.ILocationManager")) {
        request.writeInterfaceToken(descriptor);
        // Image Android 13 ILocationManager.Stub: getAllProviders = 37.
        int32_t count;
        if (service->transact(37,request,&reply) || result.readFromParcel(reply) || !result.isOk() ||
            reply.readInt32(&count) || count < 1 || count > 64) return false;
        bool passive = false, fused = false, gps = false;
        for (int i = 0; i < count; ++i) {
            String16 provider;
            if (reply.readString16(&provider)) return false;
            passive |= provider == String16("passive");
            fused |= provider == String16("fused");
            gps |= provider == String16("gps");
        }
        if (!passive || !fused || reply.dataAvail()) return false;
        Parcel enabledRequest, enabledReply;
        enabledRequest.writeInterfaceToken(descriptor);
        enabledRequest.writeInt32(0); // isLocationEnabledForUser(0) = 48.
        int32_t enabled;
        if (service->transact(48,enabledRequest,&enabledReply) || result.readFromParcel(enabledReply) ||
            !result.isOk() || enabledReply.readInt32(&enabled) || (enabled != 0 && enabled != 1) ||
            enabledReply.dataAvail()) return false;
        fprintf(stderr,"query location providers=%d passive=%d fused=%d gps=%d user=0 enabled=%d\n",
                count,passive,fused,gps,enabled);
    }
    return true;
}

// A separate client must find and transact with the remote objects. Do not
// make synchronous calls to publishers on the registry's own polling thread.
bool observe_hidl();
static const char *driverPath() {
    const char *mode = getenv("AC_BINDER_NATIVE");
    return mode && !strcmp(mode, "1") ? "/dev/binder" : "/dev/vbinder";
}

static int observe() {
    ProcessState::initWithDriver(driverPath());
    auto sm = defaultServiceManager();
    const char *names[] = {"SurfaceFlinger", "platform_compat", "activity_task", "appops",
                           "power", "display", "activity", "package", "battery", "batteryproperties", "sensorservice", "window",
                           "location", "time_zone_detector", "container.storage_access", "mount"};
    bool seen[sizeof(names)/sizeof(*names)] = {};
    bool queried[sizeof(names)/sizeof(*names)] = {};
    bool hidl = false;
    for (;;) {
        for (size_t i = 0; i < sizeof(names)/sizeof(*names); ++i) {
            if (queried[i]) continue;
            auto service = sm->checkService(String16(names[i]));
            if (!service || !service->remoteBinder() || service->pingBinder() != OK) continue;
            String8 descriptor(service->getInterfaceDescriptor());
            if (!descriptor.size()) continue;
            if (!seen[i]) fprintf(stderr,"remote %s %s ping=ok\n", names[i], descriptor.c_str());
            seen[i] = true;
            queried[i] = query(service,service->getInterfaceDescriptor());
        }
        if (!hidl && queried[0]) hidl = observe_hidl();
        usleep(100000);
    }
}

int main(int argc, char **argv) {
    if (!binder_identity_init()) return 1;
    if (argc == 2 && !strcmp(argv[1], "--observe")) return observe();
    const char *channel = getenv("AC_REGISTRY_FD");
    if (!channel) return 1;
    int fd = atoi(channel);
    const char *driver = driverPath();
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
    pid_t peers[3] = {};
    ssize_t length = recv(fd,peers,sizeof(peers),MSG_TRUNC);
    if ((length != 2*sizeof(pid_t) && length != sizeof(peers)) || peers[0] <= 0 || peers[1] <= 0) return 3;
    if (length == sizeof(peers)) {
        if (peers[2] <= 0 || peers[2] != peers[1]) return 3;
        registry->startServer(peers[2]);
    }
    registry->publisher = peers[0];
    registry->policy = sp<GraphicsPolicy>::make(peers[0],peers[1]);
    close(fd);
    while (TEMP_FAILURE_RETRY(poll(&p,1,-1)) == 1 && (p.revents & POLLIN)) ipc->handlePolledCommands();
    return 4;
}

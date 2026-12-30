// Single-threaded HIDL directory for the HALs actually shipped by the system slice.
#include <android/hidl/manager/1.2/IServiceManager.h>
#include <hidl/HidlTransportSupport.h>
#include <hwbinder/Binder.h>
#include <hwbinder/IPCThreadState.h>
#include <hwbinder/ProcessState.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

using android::sp;
using android::wp;
using namespace android::hardware;
using android::hidl::base::V1_0::IBase;
using android::hidl::manager::V1_0::IServiceNotification;
using android::hidl::manager::V1_2::IClientCallback;
using android::hidl::manager::V1_2::IServiceManager;
using Names = hidl_vec<hidl_string>;
using Service = sp<IBase>;
using Listener = sp<IServiceNotification>;
using Transport = IServiceManager::Transport;

namespace {
enum Publisher { Allocator, Composer, Config, Server, Count, Mapper, Manager };
// VINTF subset plus the backwards compatible minor versions. Never advertise
// a remote mapper or an unimplemented HAL just because a client requested it.
struct Rule { Publisher owner; const char *parent = nullptr; };
const std::map<std::string, Rule> rules = {
    {"android.hardware.graphics.allocator@2.0::IAllocator", {Allocator}},
    {"android.hardware.graphics.composer@2.1::IComposer", {Composer}},
    {"android.hardware.configstore@1.1::ISurfaceFlingerConfigs", {Config, "android.hardware.configstore@1.0::ISurfaceFlingerConfigs"}},
    {"android.hardware.configstore@1.0::ISurfaceFlingerConfigs", {Config}},
    {"android.hardware.graphics.mapper@2.0::IMapper", {Mapper}},
    {"android.hardware.graphics.mapper@2.1::IMapper", {Mapper}},
    {"android.hardware.sensors@1.0::ISensors", {Server}},
    {"android.frameworks.sensorservice@1.0::ISensorManager", {Server}},
    {"android.hidl.manager@1.0::IServiceManager", {Manager}},
    {"android.hidl.manager@1.1::IServiceManager", {Manager}},
    {"android.hidl.manager@1.2::IServiceManager", {Manager}},
};
const Rule *rule(const hidl_string &fq) {
    if (fq.size() > 128) return nullptr;
    auto it = rules.find(std::string(fq.c_str(), fq.size()));
    return it == rules.end() ? nullptr : &it->second;
}
bool caller() {
    auto ipc = IPCThreadState::self();
    return ipc->getCallingPid() > 0 && ipc->getCallingUid() == getuid();
}
class Directory final : public IServiceManager, public hidl_death_recipient {
    struct Entry { Service service; uint64_t cookie; pid_t pid; };
    struct Watch { hidl_string fq, name; Listener cb; uint64_t cookie; pid_t pid; };
    std::map<std::string, Entry> entries;
    std::vector<Watch> watches;
    uint64_t sequence = 0;
    bool publisher(const Rule *r) const {
        return r && r->owner < Count && caller() && IPCThreadState::self()->getCallingPid() == peers[r->owner];
    }
    bool matches(const Watch &w, const hidl_string &fq, const hidl_string &name, const Listener &cb) {
        return w.pid == IPCThreadState::self()->getCallingPid() && w.fq == fq && w.name == name && interfacesEqual(w.cb, cb);
    }
    void removeWatch(uint64_t cookie, bool unlink) {
        auto it = std::find_if(watches.begin(), watches.end(), [=](const Watch &w) { return w.cookie == cookie; });
        if (it == watches.end()) return;
        auto cb = it->cb;
        watches.erase(it);
        if (unlink) cb->unlinkToDeath(this).isOk();
    }
    void serviceDied(uint64_t cookie, const wp<IBase> &) override {
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->second.cookie == cookie) it = entries.erase(it);
            else ++it;
        }
        removeWatch(cookie, false);
    }
public:
    pid_t peers[Count] = {};
    Return<Transport> getTransport(const hidl_string &fq, const hidl_string &name) override {
        const Rule *r = rule(fq);
        if (!caller() || !r || name != "default") return Transport::EMPTY;
        return r->owner == Mapper ? Transport::PASSTHROUGH : Transport::HWBINDER;
    }
    Return<Service> get(const hidl_string &fq, const hidl_string &name) override {
        const Rule *r = rule(fq);
        if (!caller() || !r || name != "default") return Service();
        if (r->owner == Manager) return Service(this);
        auto it = entries.find(fq.c_str());
        return it == entries.end() ? Service() : it->second.service;
    }
    Return<bool> add(const hidl_string &name, const Service &service) override {
        if (!caller() || name != "default" || !service || !service->isRemote() ||
            std::find(peers, peers + Count, IPCThreadState::self()->getCallingPid()) == peers + Count) return false;
        Names chain;
        if (!service->interfaceChain([&](const Names &names) { chain = names; }).isOk()) return false;
        return addWithChain(name, service, chain);
    }
    Return<bool> addWithChain(const hidl_string &name, const Service &service, const Names &chain) override {
        if (name != "default" || !service || !service->isRemote() || chain.size() < 2 ||
            chain[chain.size()-1] != IBase::descriptor) return false;
        const Rule *r = rule(chain[0]);
        if (!publisher(r)) {
            fprintf(stderr, "HWRegistry: denied publisher pid=%d\n", IPCThreadState::self()->getCallingPid());
            return false;
        }
        if (chain.size() != (r->parent ? 3u : 2u) || (r->parent && chain[1] != r->parent)) return false;
        for (size_t i = 0; i + 1 < chain.size(); ++i)
            if (entries.count(chain[i].c_str())) return false;
        const auto cookie = ++sequence;
        if (!service->linkToDeath(this, cookie).withDefault(false)) return false;
        pid_t pid = IPCThreadState::self()->getCallingPid();
        for (size_t i = 0; i + 1 < chain.size(); ++i) {
            entries.emplace(chain[i].c_str(), Entry{service, cookie, pid});
            fprintf(stderr, "HWRegistry: registered %s/default pid=%d\n", chain[i].c_str(), pid);
        }
        const auto listeners = watches;
        for (const auto &w : listeners) {
            if ((w.fq == chain[0] || (r->parent && w.fq == chain[1])) &&
                !w.cb->onRegistration(w.fq, "default", false).isOk()) removeWatch(w.cookie, true);
        }
        return true;
    }
    Return<bool> registerForNotifications(const hidl_string &fq, const hidl_string &name, const Listener &cb) override {
        const Rule *r = rule(fq);
        if (!caller() || !r || r->owner == Mapper || (name.size() && name != "default") ||
            !cb || !cb->isRemote() || watches.size() >= 128) return false;
        for (const auto &w : watches) if (matches(w, fq, name, cb)) return true;
        auto cookie = ++sequence;
        if (!cb->linkToDeath(this, cookie).withDefault(false)) return false;
        watches.push_back({fq, name, cb, cookie, IPCThreadState::self()->getCallingPid()});
        if ((r->owner == Manager || entries.count(fq.c_str())) && !cb->onRegistration(fq, "default", true).isOk()) {
            removeWatch(cookie, true);
            return false;
        }
        return true;
    }
    Return<bool> unregisterForNotifications(const hidl_string &fq, const hidl_string &name, const Listener &cb) override {
        if (!caller() || !cb) return false;
        for (const auto &w : watches) if (matches(w, fq, name, cb)) {
            removeWatch(w.cookie, true);
            return true;
        }
        return false;
    }
    Return<void> list(list_cb cb) override {
        std::vector<hidl_string> names;
        if (caller()) for (const auto &[fq, r] : rules)
            if (r.owner == Manager || entries.count(fq)) names.emplace_back(fq + "/default");
        cb(names);
        return Void();
    }
    Return<void> listByInterface(const hidl_string &fq, listByInterface_cb cb) override {
        auto r = rule(fq);
        cb(caller() && r && (r->owner == Manager || entries.count(fq.c_str())) ? Names{"default"} : Names{});
        return Void();
    }
    Return<void> listManifestByInterface(const hidl_string &fq, listManifestByInterface_cb cb) override {
        cb(caller() && rule(fq) ? Names{"default"} : Names{});
        return Void();
    }
    Return<void> debugDump(debugDump_cb cb) override {
        std::vector<InstanceDebugInfo> info;
        if (caller()) for (const auto &[fq, entry] : entries)
            info.push_back({fq, "default", entry.pid, {}, android::hidl::base::V1_0::DebugInfo::Architecture::IS_64BIT});
        cb(info);
        return Void();
    }
    Return<void> registerPassthroughClient(const hidl_string &, const hidl_string &) override { return Void(); }
    // All publishers are fixed for the lifetime of this session. No lazy HALs.
    Return<bool> registerClientCallback(const hidl_string &, const hidl_string &, const Service &, const sp<IClientCallback> &) override { return false; }
    Return<bool> unregisterClientCallback(const Service &, const sp<IClientCallback> &) override { return false; }
    Return<bool> tryUnregister(const hidl_string &, const hidl_string &, const Service &) override { return false; }
};
}

extern "C" int hw_virtual_binder_driver_main(const char *, int);
extern "C" int container_binder_hw_context_claimed();
int main() {
    const char *channel = getenv("AC_HWREGISTRY_FD");
    if (!channel || hw_virtual_binder_driver_main("/dev/hwbinder", 0)) return 1;
    int fd = atoi(channel);
    configureRpcThreadpool(1, true);
    auto directory = sp<Directory>::make();
    auto binder = getOrCreateCachedBinder(directory.get());
    if (!binder || !binder->localBinder()) return 2;
    IPCThreadState::self()->setTheContextObject(binder->localBinder());
    ProcessState::self()->becomeContextManager();
    if (getenv("AC_BINDER_NATIVE") && !container_binder_hw_context_claimed()) return 7;
    if (__system_property_set("hwservicemanager.ready", "true")) return 3;
    // Launcher forks the HALs after ready. Do not dispatch until their PIDs arrive.
    auto &peers = directory->peers;
    if (TEMP_FAILURE_RETRY(recv(fd, peers, sizeof(peers), MSG_TRUNC)) != sizeof(peers)) return 4;
    close(fd);
    for (auto pid : peers) if (pid <= 0 || std::count(peers, peers + Count, pid) != 1) return 5;
    fprintf(stderr, "HWRegistry: serving HIDL 1.2\n");
    joinRpcThreadpool();
    return 6;
}

// Android 13 IHealth v1: a stationary, mains-powered virtual device. No host HAL.
#pragma once
#include <binder/Binder.h>
#include <binder/IPCThreadState.h>
#include <binder/Parcel.h>
#include <binder/Stability.h>
#include <cstdio>
#include <mutex>
#include <unistd.h>

namespace android {
class VirtualHealth final : public BBinder {
    const pid_t server;
    const String16 descriptor{"android.hardware.health.IHealth"};
    sp<IBinder> callback;
    std::mutex lock;
    enum : uint32_t { REGISTER = 1, UNREGISTER, UPDATE, CHARGE, CURRENT, AVERAGE, CAPACITY,
                      ENERGY, STATUS, STORAGE, DISK, INFO, HASH = 0xfffffe, VERSION = 0xffffff };
    enum : int32_t { FULL = 5, GOOD = 2, LEVEL = 100, UAH = 4000000, MV = 4000 };

    // Stable AIDL HealthInfo, including the presence marker and parcelable size.
    static status_t snapshot(Parcel &p) {
        p.writeInt32(1);
        size_t start = p.dataPosition();
        p.writeInt32(0);
        p.writeInt32(1); // AC
        for (int i=0; i<5; ++i) p.writeInt32(0); // USB, wireless, dock, charging current/voltage
        p.writeInt32(FULL); p.writeInt32(GOOD); p.writeInt32(1); // present
        p.writeInt32(LEVEL); p.writeInt32(MV); p.writeInt32(250); // tenths Celsius
        p.writeInt32(0); p.writeInt32(0); // current, cycle count
        p.writeInt32(UAH); p.writeInt32(UAH);
        p.writeString16(String16("Li-ion"));
        p.writeInt32(0); p.writeInt32(0); p.writeInt32(0); // average, disk and storage arrays
        p.writeInt32(5); // BatteryCapacityLevel.FULL
        p.writeInt64(0); p.writeInt32(UAH);
        size_t end = p.dataPosition();
        p.setDataPosition(start);
        p.writeInt32(end-start);
        p.setDataPosition(end);
        return p.errorCheck();
    }
public:
    static constexpr auto name = "android.hardware.health.IHealth/default";
    explicit VirtualHealth(pid_t pid) : server(pid) { internal::Stability::markVintf(this); }
    const String16 &getInterfaceDescriptor() const override { return descriptor; }
    status_t onTransact(uint32_t code, const Parcel &in, Parcel *out, uint32_t flags) override {
        if (code > LAST_CALL_TRANSACTION) return BBinder::onTransact(code,in,out,flags);
        auto ipc = IPCThreadState::self();
        // BatteryPropertiesRegistrar forwards read-only queries under its caller's
        // identity. Only the server itself can register a callback or send updates.
        if ((code <= UPDATE && ipc->getCallingPid() != server) || ipc->getCallingUid() != getuid() || !out ||
            !in.enforceInterface(descriptor)) return PERMISSION_DENIED;
        if (code == REGISTER || code == UNREGISTER) {
            auto cb = in.readStrongBinder();
            if (!cb || !cb->localBinder() || in.dataAvail()) return BAD_VALUE;
            std::lock_guard<std::mutex> guard(lock);
            if (code == REGISTER) {
                if (callback && cb != callback) return ALREADY_EXISTS;
                callback = cb;
            } else {
                if (cb != callback) return NAME_NOT_FOUND;
                callback.clear();
            }
            return out->writeNoException();
        }
        if (in.dataAvail()) return BAD_VALUE;
        if (code == UPDATE) {
            sp<IBinder> target;
            {
                std::lock_guard<std::mutex> guard(lock);
                target = callback;
            }
            if (!target) return out->writeNoException();
            Parcel event;
            event.writeInterfaceToken(String16("android.hardware.health.IHealthInfoCallback"));
            if (auto error = snapshot(event)) return error;
            // A local callback may call back into this service. Drop the lock first.
            status_t rc = target->transact(FIRST_CALL_TRANSACTION,event,nullptr,FLAG_ONEWAY);
            fprintf(stderr,"VirtualHealth: AC full callback status=%d\n",rc);
            if (rc != OK) return rc;
        }
        if (auto error = out->writeNoException()) return error;
        switch (code) {
            case UPDATE: return OK;
            case CHARGE: return out->writeInt32(UAH);
            case CURRENT: case AVERAGE: case STORAGE: case DISK: return out->writeInt32(0);
            case CAPACITY: return out->writeInt32(LEVEL);
            case ENERGY: return out->writeInt64(int64_t(UAH)*MV);
            case STATUS: return out->writeInt32(FULL);
            case INFO: return snapshot(*out);
            case VERSION: return out->writeInt32(1);
            case HASH: return out->writeString16(String16("94e77215594f8ad98ab33a769263d48fdabed92e"));
            default: return UNKNOWN_TRANSACTION;
        }
    }
};
} // namespace android

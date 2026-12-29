// Android 13 IInstalld subset for a disposable, single-UID guest. No host
// package manager, ownership changes, mounts, deletion, or dex compilation.
#pragma once
#include <binder/Binder.h>
#include <binder/IPCThreadState.h>
#include <binder/Parcel.h>
#include <utils/String8.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace android {
class AppData final : public BBinder {
    const pid_t server;
    const uid_t serverUid;
    const String16 descriptor{"android.os.IInstalld"};
    enum : uint32_t { CREATE = 4, BATCH = 5, INVALIDATE_MOUNTS = 40, QUOTA_SUPPORTED = 41 };
    struct Request {
        std::string package;
        int32_t flags = 0;
        bool supported = false;
    };
    static bool parse(const Parcel &in, Request &request) {
        if (in.readInt32() != 1) return false; // non-null CreateAppDataArgs
        size_t start = in.dataPosition();
        int32_t size, user, app, previous, sdk;
        String16 package;
        std::optional<String16> volume, seInfo;
        if (in.readInt32(&size) || size < 4 || size_t(size) > in.dataSize() - start ||
            in.readString16(&volume) || in.readString16(&package) || in.readInt32(&user) ||
            in.readInt32(&request.flags) || in.readInt32(&app) || in.readInt32(&previous) ||
            in.readString16(&seInfo) || in.readInt32(&sdk) || in.dataPosition() != start + size) return false;
        String8 name(package);
        request.package.assign(name.c_str(),name.size());
        request.supported = !volume && !user && (request.flags & 3) && !request.package.empty() &&
            request.package.size() <= 255 && request.package.front() != '.' &&
            request.package.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._") == std::string::npos;
        return true;
    }
    static int directory(int parent, const char *name) {
        if (mkdirat(parent,name,0700) && errno != EEXIST) return -1;
        return openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    }
    static int prepare(const char *path, const char *package, int64_t *inode) {
        int base = open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if (base < 0) return errno;
        int dir = directory(base,package);
        int error = dir < 0 ? errno : 0;
        close(base);
        if (error) return error;
        for (const char *name : {"cache", "code_cache"}) {
            int fd = directory(dir,name);
            if (fd < 0) { error = errno; break; }
            close(fd);
        }
        struct stat st;
        if (!error && inode) {
            if (fstat(dir,&st)) error = errno;
            else *inode = st.st_ino;
        }
        close(dir);
        return error;
    }
public:
    AppData(pid_t pid, uid_t uid) : server(pid), serverUid(uid) {}
    const String16 &getInterfaceDescriptor() const override { return descriptor; }
    status_t onTransact(uint32_t code, const Parcel &in, Parcel *out, uint32_t flags) override {
        if (code > LAST_CALL_TRANSACTION) return BBinder::onTransact(code,in,out,flags);
        auto ipc = IPCThreadState::self();
        if (ipc->getCallingPid() != server || ipc->getCallingUid() != serverUid || !out ||
            !in.enforceInterface(descriptor)) return PERMISSION_DENIED;
        if (code == INVALIDATE_MOUNTS) return out->writeNoException(); // no mount cache
        if (code == QUOTA_SUPPORTED) {
            out->writeNoException();
            return out->writeInt32(0);
        }
        if (code != CREATE && code != BATCH) {
            fprintf(stderr,"AppData: unsupported transaction %u\n",code);
            return UNKNOWN_TRANSACTION;
        }
        int32_t count = code == BATCH ? in.readInt32() : 1;
        if (count < 1 || count > 256) return BAD_VALUE;
        std::vector<Request> requests(count);
        for (auto &request : requests) if (!parse(in,request)) return BAD_VALUE;
        if (in.dataAvail()) return BAD_VALUE;
        out->writeNoException();
        if (code == BATCH) out->writeInt32(count);
        for (auto &request : requests) {
            int64_t inode = -1;
            const char *pkg = request.package.c_str();
            int error = request.supported ? 0 : ENOTSUP;
            if (!error && (request.flags & 1)) error = prepare("/data/user_de/0",pkg,nullptr);
            if (!error && (request.flags & 2)) error = prepare("/data/user/0",pkg,&inode);
            fprintf(stderr,"AppData: %s flags=%#x inode=%lld error=%d\n",pkg,request.flags,(long long)inode,error);
            out->writeInt32(1); // non-null CreateAppDataResult
            out->writeInt32(20); // size, CE inode, exception code, null string
            out->writeInt64(inode);
            out->writeInt32(error);
            out->writeInt32(-1);
        }
        return out->errorCheck();
    }
};
} // namespace android

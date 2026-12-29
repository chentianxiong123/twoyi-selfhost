// Loaded by private server / Zygote ART only. No host or kernel credentials change.
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include "../health.h"
#include "sensors.h"
#include <hidl/HidlTransportSupport.h>
#include <jni.h>
#include <sys/mman.h>
#include <unistd.h>
#include "identity.h"

// Exported by this Android 13 image. Retain the platform parser and its errors.
void android_os_Process_readProcLines(JNIEnv *, jobject, jstring, jobjectArray, jlongArray);

namespace {
jint guestUid = 1000;
GuestIdentities *identities;

// PMS uses Process.myUid() for local intent resolution, independently of
// Binder. Keep both Java views consistent; libc keeps the real Linux identity.
jint processUid(JNIEnv *, jobject) { return guestUid; }

// Process.getUidForPid() reads Uid: through this native method. AMS otherwise
// mistakes its live SettingsProvider for a dead process because its ProcessRecord
// contains guest uid 1000 while /proc correctly reports the host APK's Linux UID.
void procLines(JNIEnv *env, jobject owner, jstring path, jobjectArray fields, jlongArray values) {
    android_os_Process_readProcLines(env, owner, path, fields, values);
    if (env->ExceptionCheck() || !path || !fields || !values) return;
    const char *text = env->GetStringUTFChars(path, nullptr);
    if (!text) return;
    int pid = -1, length = 0;
    bool status = sscanf(text, "/proc/%d/status%n", &pid, &length) == 1 &&
                  length > 0 && !text[length] && pid > 0;
    env->ReleaseStringUTFChars(path, text);
    if (!status) return;
    int uid = guest_identity_uid(identities, pid, -1);
    if (uid < 0) return; // Unregistered/stale PIDs retain the platform result.
    jsize count = env->GetArrayLength(fields);
    if (count > env->GetArrayLength(values)) return;
    for (jsize i = 0; i < count; ++i) {
        auto field = static_cast<jstring>(env->GetObjectArrayElement(fields, i));
        if (!field) return;
        const char *name = env->GetStringUTFChars(field, nullptr);
        if (!name) { env->DeleteLocalRef(field); return; }
        bool isUid = !strcmp(name, "Uid:");
        env->ReleaseStringUTFChars(field, name);
        env->DeleteLocalRef(field);
        if (!isUid) continue;
        jlong value;
        env->GetLongArrayRegion(values, i, 1, &value);
        if (env->ExceptionCheck() || value != getuid()) return;
        value = uid;
        env->SetLongArrayRegion(values, i, 1, &value);
        static unsigned reports;
        if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) < 8)
            fprintf(stderr, "GuestIdentity: proc uid pid=%d Linux uid=%u guest uid=%d\n",
                    pid, getuid(), uid);
    }
}

// android.os.Binder.getCallingUid() is @CriticalNative in the Android 13 image.
// A local call (including clearCallingIdentity) belongs to the guest server.
// All sibling processes share a Linux UID, so a UID match alone is insufficient.
jint callingUid() {
    auto ipc = android::IPCThreadState::selfOrNull();
    if (!ipc) return guestUid; // No IPC state: not handling a transaction.
    uid_t uid = ipc->getCallingUid();
    if (uid != getuid()) return jint(uid);
    pid_t pid = ipc->getCallingPid();
    if (pid == getpid()) return guestUid;
    jint result = guest_identity_uid(identities, pid, jint(uid));
    static unsigned reports;
    if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) < 8)
        fprintf(stderr, "GuestIdentity: local=%d peer pid=%d Linux uid=%u guest uid=%d\n",
                guestUid, pid, uid, result);
    return result;
}
}

GuestIdentities *guestIdentities(bool writable) {
    if (identities) return identities;
    const char *value = getenv("AC_IDENTITY_FD");
    if (!value) return nullptr;
    int fd = atoi(value);
    void *area = mmap(nullptr, sizeof(GuestIdentities), PROT_READ | (writable ? PROT_WRITE : 0),
                      MAP_SHARED, fd, 0);
    close(fd);
    unsetenv("AC_IDENTITY_FD");
    if (area == MAP_FAILED) return nullptr;
    auto table = static_cast<GuestIdentities *>(area);
    if (table->magic != GUEST_IDENTITY_MAGIC) { munmap(area, sizeof(*table)); return nullptr; }
    identities = table;
    return identities;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_Bootstrap_publishHardware(JNIEnv *, jclass) {
    using namespace android;
    hardware::configureRpcThreadpool(2, false);
    auto sensors = sp<hardware::sensors::V1_0::EmptySensors>::make();
    if (sensors->registerAsService() != OK) return false;
    auto sm = defaultServiceManager();
    return sm && sm->addService(String16(VirtualHealth::name),
                               sp<VirtualHealth>::make(getpid())) == OK;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_Bootstrap_initServerIdentity(JNIEnv *env, jclass) {
    if (getenv("AC_IDENTITY_FD") && !guestIdentities(false)) return false;
    return initGuestIdentity(env, 1000);
}

bool initGuestIdentity(JNIEnv *env, jint uid) {
    guestUid = uid;
    jclass binder = env->FindClass("android/os/Binder");
    if (!binder) return false;
    jclass os = env->FindClass("libcore/io/Linux");
    jclass process = env->FindClass("android/os/Process");
    JNINativeMethod local[] = {
        {"getuid", "()I", reinterpret_cast<void *>(processUid)},
        {"geteuid", "()I", reinterpret_cast<void *>(processUid)}
    };
    JNINativeMethod method = {"getCallingUid", "()I", reinterpret_cast<void *>(callingUid)};
    JNINativeMethod proc = {"readProcLines", "(Ljava/lang/String;[Ljava/lang/String;[J)V",
                           reinterpret_cast<void *>(procLines)};
    return os && process && env->RegisterNatives(process, &proc, 1) == JNI_OK &&
           env->RegisterNatives(os, local, 2) == JNI_OK &&
           env->RegisterNatives(binder, &method, 1) == JNI_OK;
}

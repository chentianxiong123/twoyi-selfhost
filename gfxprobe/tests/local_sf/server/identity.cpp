// Loaded by the private server ART only. No host or kernel credentials change.
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include "../health.h"
#include "sensors.h"
#include <hidl/HidlTransportSupport.h>
#include <jni.h>
#include <unistd.h>

namespace {
constexpr jint guestSystem = 1000;

// PMS uses Process.myUid() for local intent resolution, independently of
// Binder. Keep both Java views consistent; libc and the transport stay native.
jint processUid(JNIEnv *, jobject) { return guestSystem; }

// android.os.Binder.getCallingUid() is @CriticalNative in the Android 13 image.
// A local call (including clearCallingIdentity) belongs to the guest server.
// All sibling processes share a Linux UID, so a UID match alone is insufficient.
jint callingUid() {
    auto ipc = android::IPCThreadState::selfOrNull();
    if (!ipc) return guestSystem; // No IPC state: not handling a transaction.
    uid_t uid = ipc->getCallingUid();
    return ipc->getCallingPid() == getpid() && uid == getuid() ? guestSystem : jint(uid);
}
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
    jclass binder = env->FindClass("android/os/Binder");
    if (!binder) return false;
    jclass os = env->FindClass("libcore/io/Linux");
    JNINativeMethod local = {"getuid", "()I", reinterpret_cast<void *>(processUid)};
    JNINativeMethod method = {"getCallingUid", "()I", reinterpret_cast<void *>(callingUid)};
    return os && env->RegisterNatives(os, &local, 1) == JNI_OK &&
           env->RegisterNatives(binder, &method, 1) == JNI_OK;
}

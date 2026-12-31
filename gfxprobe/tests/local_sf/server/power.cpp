// SPDX-License-Identifier: Apache-2.0
// SystemServer runs inside an ordinary app. PowerManagerService owns the guest
// wake-lock state; no guest request is forwarded to host power or TUN devices.
#include <jni.h>
#include <cstdio>

namespace {
void blocker(JNIEnv*, jclass, jstring) {}
void autoSuspend(JNIEnv*, jclass, jboolean) {}
jboolean forceSuspend(JNIEnv*, jclass) { return JNI_FALSE; }

jint waitWakeup(JNIEnv*, jclass, jobject) {
    // A negative count ends BatteryStatsService.WakeupReasonThread. Zero
    // would mean a real wakeup with unknown cause and cause a busy loop.
    fprintf(stderr, "ContainerPower: wakeup monitoring unavailable\n");
    return -1;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_Bootstrap_bindGuestPower(JNIEnv* env, jclass) {
    // Retain SDK nativeInit and the userActivityFromNative callback from
    // InputDispatcher. Only the calls requiring system suspend are local.
    const JNINativeMethod power[] = {
        {"nativeAcquireSuspendBlocker", "(Ljava/lang/String;)V", (void*)blocker},
        {"nativeReleaseSuspendBlocker", "(Ljava/lang/String;)V", (void*)blocker},
        {"nativeSetAutoSuspend", "(Z)V", (void*)autoSuspend},
        {"nativeForceSuspend", "()Z", (void*)forceSuspend},
    };
    const JNINativeMethod battery[] = {
        {"nativeWaitWakeup", "(Ljava/nio/ByteBuffer;)I", (void*)waitWakeup},
    };
    jclass p = env->FindClass("com/android/server/power/PowerManagerService");
    if (!p || env->RegisterNatives(p, power, sizeof(power) / sizeof(*power))) return JNI_FALSE;
    jclass b = env->FindClass("com/android/server/am/BatteryStatsService");
    if (!b || env->RegisterNatives(b, battery, sizeof(battery) / sizeof(*battery))) return JNI_FALSE;
    fprintf(stderr, "ContainerPower: host suspend disabled; no image-specific VPN JNI\n");
    return JNI_TRUE;
}

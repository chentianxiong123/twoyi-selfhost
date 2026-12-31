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

// Temporary ABI for the optional QPR3 offline service. The SDK implements
// only the standard Vpn class; never claim success or create a host tunnel.
void noTunnel(JNIEnv* env) {
    jclass ex = env->FindClass("java/lang/IllegalStateException");
    if (ex) env->ThrowNew(ex, "Guest VPN tunnel unavailable");
}
void prepare(JNIEnv* env, jclass, jint) { noTunnel(env); }
jint create(JNIEnv* env, jclass, jint) { noTunnel(env); return -1; }
jstring name(JNIEnv* env, jclass, jint) { noTunnel(env); return nullptr; }
void configure(JNIEnv* env, jclass, jint, jbyteArray) { noTunnel(env); }
jboolean change(JNIEnv* env, jclass, jstring, jstring, jint, jint, jboolean) {
    noTunnel(env);
    return JNI_FALSE;
}
jint addresses(JNIEnv* env, jclass, jstring, jstring) { noTunnel(env); return -1; }
void reset(JNIEnv* env, jclass, jstring) { noTunnel(env); }
jint check(JNIEnv*, jclass, jstring) { return 0; } // interface absent
} // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_Bootstrap_bindGuestPower(JNIEnv* env, jclass, jclass offlineVpn) {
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
    const JNINativeMethod vpn[] = {
        {"jniSetPreparedUid", "(I)V", (void*)prepare},
        {"jniCreate", "(I)I", (void*)create},
        {"jniGetName", "(I)Ljava/lang/String;", (void*)name},
        {"jniConfigure", "(I[B)V", (void*)configure},
        {"jniChangeAddress", "(Ljava/lang/String;Ljava/lang/String;IIZ)Z", (void*)change},
        {"jniSetAddresses", "(Ljava/lang/String;Ljava/lang/String;)I", (void*)addresses},
        {"jniReset", "(Ljava/lang/String;)V", (void*)reset},
        {"jniCheck", "(Ljava/lang/String;)I", (void*)check},
    };
    jclass p = env->FindClass("com/android/server/power/PowerManagerService");
    if (!p || env->RegisterNatives(p, power, sizeof(power) / sizeof(*power))) return JNI_FALSE;
    jclass b = env->FindClass("com/android/server/am/BatteryStatsService");
    if (!b || env->RegisterNatives(b, battery, sizeof(battery) / sizeof(*battery))) return JNI_FALSE;
    if (offlineVpn && env->RegisterNatives(offlineVpn, vpn, sizeof(vpn) / sizeof(*vpn))) return JNI_FALSE;
    fprintf(stderr, "ContainerPower: host suspend disabled; offline VPN class=%d\n", offlineVpn != nullptr);
    return JNI_TRUE;
}

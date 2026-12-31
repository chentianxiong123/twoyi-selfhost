// Android 13 AlarmManagerService JNI. Guest wakeup and non-wakeup queues
// stay independent, but neither may wake the physical phone or set its clock.
#include <errno.h>
#include <jni.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <unistd.h>

enum { CHANGE = 5, COUNT = CHANGE + 1, TIME_CHANGED = 1 << 16 };
struct timers { int fd[COUNT]; };

// The service owns the handle until finalization, after its waiter exits.
static void release_timers(JNIEnv *env, jclass cls, jlong handle) {
    (void)env; (void)cls;
    struct timers *t = (void *)(uintptr_t)handle;
    if (!t) return;
    for (int i = 0; i < COUNT; ++i) if (t->fd[i] >= 0) close(t->fd[i]);
    free(t);
}

static jlong open_timers(JNIEnv *env, jclass cls) {
    const clockid_t clocks[COUNT] = { CLOCK_REALTIME, CLOCK_REALTIME, CLOCK_BOOTTIME,
                                      CLOCK_BOOTTIME, CLOCK_MONOTONIC, CLOCK_REALTIME };
    struct timers *t = malloc(sizeof(*t));
    if (!t) return 0;
    for (int i = 0; i < COUNT; ++i) t->fd[i] = -1;
    for (int i = 0; i < COUNT; ++i) {
        t->fd[i] = timerfd_create(clocks[i], TFD_NONBLOCK | TFD_CLOEXEC);
        if (t->fd[i] < 0) goto failed;
    }
    // A disarmed, cancelable realtime timer reports discontinuous clock changes.
    if (timerfd_settime(t->fd[CHANGE], TFD_TIMER_CANCEL_ON_SET | TFD_TIMER_ABSTIME,
                        &(struct itimerspec){0}, NULL)) goto failed;
    fprintf(stderr, "ContainerAlarm: timerfd ready wakeup=0 host-clock-write=0\n");
    return (jlong)(uintptr_t)t;
failed:
    fprintf(stderr, "ContainerAlarm: timerfd unavailable errno=%d; using framework Handler\n", errno);
    release_timers(env, cls, (jlong)(uintptr_t)t);
    return 0;
}

static jint schedule(JNIEnv *env, jclass cls, jlong handle, jint type, jlong sec, jlong nsec) {
    (void)env; (void)cls;
    struct timers *t = (void *)(uintptr_t)handle;
    if (!t) return ENODEV;
    if (type < 0 || type >= CHANGE || sec < 0 || nsec < 0 || nsec >= 1000000000) return EINVAL;
    // Android uses zero for immediate delivery; Linux uses zero for disarm.
    struct itimerspec deadline = { .it_value = { sec, (sec || nsec) ? nsec : 1 } };
    return timerfd_settime(t->fd[type], TFD_TIMER_ABSTIME, &deadline, NULL) ? errno : 0;
}

static jlong remaining(JNIEnv *env, jclass cls, jlong handle, jint type) {
    (void)env; (void)cls;
    struct timers *t = (void *)(uintptr_t)handle;
    if (!t) return -ENODEV;
    if (type < 0 || type >= CHANGE) return -EINVAL;
    struct itimerspec value;
    if (timerfd_gettime(t->fd[type], &value)) return -errno;
    return value.it_value.tv_sec * 1000LL + value.it_value.tv_nsec / 1000000;
}

static jint await_alarm(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    struct timers *t = (void *)(uintptr_t)handle;
    if (!t) return 0;
    struct pollfd queue[COUNT];
    for (int i = 0; i < COUNT; ++i) queue[i] = (struct pollfd){ t->fd[i], POLLIN, 0 };
    for (;;) {
        if (poll(queue, COUNT, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int mask = 0;
        for (int i = 0; i < COUNT; ++i) {
            if (!queue[i].revents) continue;
            uint64_t count;
            ssize_t n = read(queue[i].fd, &count, sizeof(count));
            if (n == sizeof(count)) mask |= (i == CHANGE ? TIME_CHANGED : 1 << i);
            else if (n < 0 && errno == ECANCELED) mask |= TIME_CHANGED;
            else if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue; // concurrent rearm
            else goto failed;
        }
        if (mask) return mask;
    }
failed:
    (*env)->ThrowNew(env, (*env)->FindClass(env, "java/lang/IllegalStateException"), "Alarm timer failed");
    return 0;
}

static jint deny_time(JNIEnv *env, jclass cls, jlong handle, jlong millis) {
    (void)env; (void)cls; (void)handle; (void)millis;
    return -1;
}
static jint deny_zone(JNIEnv *env, jclass cls, jlong handle, jint minutes) {
    return deny_time(env, cls, handle, minutes);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)reserved;
    JNIEnv *env;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass cls = (*env)->FindClass(env, "com/android/server/alarm/AlarmManagerService");
    const JNINativeMethod methods[] = {
        {"init", "()J", open_timers}, {"close", "(J)V", release_timers},
        {"set", "(JIJJ)I", schedule}, {"getNextAlarm", "(JI)J", remaining},
        {"waitForAlarm", "(J)I", await_alarm}, {"setKernelTime", "(JJ)I", deny_time},
        {"setKernelTimezone", "(JI)I", deny_zone},
    };
    if (!cls || (*env)->RegisterNatives(env, cls, methods, sizeof(methods) / sizeof(methods[0]))) return JNI_ERR;
    return JNI_VERSION_1_6;
}

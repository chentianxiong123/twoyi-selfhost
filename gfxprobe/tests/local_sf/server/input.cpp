// One read consumes one complete inherited SOCK_SEQPACKET message.
#include "../window_step.h"
#include <jni.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

static int fd = -2;
static int channel() {
    if (fd == -2) {
        const char *text = getenv("AC_STEP_FD");
        char *end = nullptr;
        long value = text ? strtol(text, &end, 10) : -1;
        int type = 0;
        socklen_t size = sizeof(type);
        fd = value >= 3 && value <= 0x7fffffff && end && !*end ? int(value) : -1;
        unsetenv("AC_STEP_FD");
        if (fd >= 0 && (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) ||
                type != SOCK_SEQPACKET || fcntl(fd, F_SETFD, FD_CLOEXEC))) {
            close(fd);
            fd = -1;
        }
    }
    return fd;
}

extern "C" JNIEXPORT void JNICALL
Java_io_androidcontainer_server_InputBridge_closeChannel(JNIEnv *, jclass) {
    if (channel() >= 0) close(fd);
    fd = -1;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_InputBridge_markReady(JNIEnv *, jclass) {
    int fd = channel();
    const unsigned char ready = 1;
    return fd >= 0 && send(fd, &ready, sizeof(ready), MSG_NOSIGNAL) == sizeof(ready);
}

extern "C" JNIEXPORT jintArray JNICALL
Java_io_androidcontainer_server_InputBridge_receiveStep(JNIEnv *env, jclass) {
    int fd = channel();
    if (fd < 0) return nullptr;
    WindowStep step;
    ssize_t bytes;
    do { bytes = recv(fd, &step, sizeof(step), MSG_TRUNC); } while (bytes < 0 && errno == EINTR);
    if (bytes != sizeof(step) || step.action < TOUCH_DOWN || step.action > TOUCH_BACK ||
            step.x < 0 || step.x >= 480 || step.y < 0 || step.y >= 800) {
        return nullptr;
    }
    jint values[] = {jint(step.frame), step.action, step.x, step.y};
    jintArray result = env->NewIntArray(4);
    if (result) env->SetIntArrayRegion(result, 0, 4, values);
    return result;
}

#define _GNU_SOURCE
#include "../guest/frame_protocol.h"
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/surface_control.h>
#include <string.h>
#include <errno.h>
#include <jni.h>
#include <limits.h>
#include <poll.h>
#include <semaphore.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int shim_run_root(const char *, const char *, int, char **, char **);
extern char **environ;

typedef struct {
    AHardwareBuffer *buffer;
    BufferInfo info;
    struct stat identity;
} Slot;

// Only one transaction in flight. A late binder callback owns its own reference
// so a timeout or Activity teardown cannot invalidate the layer or the semaphore.
typedef struct {
    ASurfaceControl *layer;
    atomic_int refs;
    sem_t done;
    int present, release;
    int64_t latch;
} Display;

static void drop_display(Display *d) {
    if (atomic_fetch_sub(&d->refs, 1) != 1) return;
    if (d->present >= 0) close(d->present);
    if (d->release >= 0) close(d->release);
    if (d->layer) ASurfaceControl_release(d->layer);
    sem_destroy(&d->done);
    free(d);
}

static void completed(void *context, ASurfaceTransactionStats *stats) {
    Display *d = context;
    d->latch = ASurfaceTransactionStats_getLatchTime(stats);
    d->present = ASurfaceTransactionStats_getPresentFenceFd(stats);
    d->release = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, d->layer);
    sem_post(&d->done);
    drop_display(d);
}

int export_linear_buffer(AHardwareBuffer *buffer, BufferInfo *info);

static bool register_slot(int socket, Slot *slot, unsigned index) {
    slot->info = (BufferInfo){index, WIDTH, HEIGHT, 0, FORMAT_RGBA8888};
    int fd = export_linear_buffer(slot->buffer, &slot->info);
    if (fd < 0) return false;
    Packet packet = {.type = BUFFER, .info = slot->info};
    bool ok = fstat(fd, &slot->identity) == 0 && send_packet(socket, &packet, &fd, 1);
    close(fd);
    return ok;
}

static bool receive_target(int socket, const Slot *slot, unsigned sequence, int *acquire) {
    Packet packet;
    int fds[2];
    int count = receive_packet(socket, &packet, fds);
    if (count < 1) return false;
    struct stat identity;
    bool ok = packet.type == PRESENT && packet.sequence == sequence &&
              !memcmp(&packet.info, &slot->info, sizeof(slot->info)) &&
              fstat(fds[0], &identity) == 0 && identity.st_dev == slot->identity.st_dev &&
              identity.st_ino == slot->identity.st_ino;
    close(fds[0]);
    if (!ok) {
        if (count == 2) close(fds[1]);
        errno = EPROTO;
        return false;
    }
    *acquire = count == 2 ? fds[1] : -1;
    return true;
}

static bool return_fences(int socket, Display *d, unsigned sequence, unsigned index) {
    Packet reply = {.type = COMPLETE, .sequence = sequence, .info.slot = index};
    int fds[2];
    unsigned count = 0;
    if (d->present >= 0) { reply.fences |= PRESENT_FD; fds[count++] = d->present; }
    if (d->release >= 0) { reply.fences |= RELEASE_FD; fds[count++] = d->release; }
    bool ok = send_packet(socket, &reply, fds, count);
    for (unsigned i = 0; i < count; ++i) close(fds[i]);
    d->present = d->release = -1;
    return ok;
}

static pid_t start_guest(const char *root, int sockets[2]) {
    char channel[32];
    snprintf(channel, sizeof(channel), "%d", sockets[1]);
    char *args[] = {channel};
    char report[PATH_MAX];
    if (snprintf(report, sizeof(report), "%s/shim_guest_report.txt", root) >= (int)sizeof(report))
        return -1;
    pid_t pid = fork();
    if (pid == 0) {
        close(sockets[0]);
        setenv("SHIM_REPORT", report, 1);
        shim_run_root(root, "system/bin/frame_guest", 1, args, environ);
        _exit(121);
    }
    return pid;
}

#define LOG(...) do { \
    char line[384]; snprintf(line, sizeof(line), __VA_ARGS__); \
    __android_log_print(ANDROID_LOG_INFO, "GUESTFRAME", "%s", line); \
    strlcat(report, line, sizeof(report)); strlcat(report, "\n", sizeof(report)); \
} while (0)
#define CHECK(test, ...) do { if (!(test)) { LOG("FAIL " __VA_ARGS__); goto cleanup; } } while (0)

JNIEXPORT jstring JNICALL Java_com_twoyi_gfxprobe_MainActivity_runGuestFrame(
        JNIEnv *env, jobject activity, jobject surface, jstring guest_root, jint generation) {
    char report[4096] = {0};
    const char *root = (*env)->GetStringUTFChars(env, guest_root, NULL);
    if (!root) return NULL;
    jfieldID current = (*env)->GetFieldID(env, (*env)->GetObjectClass(env, activity),
                                         "surfaceGeneration", "I");
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    Slot slots[SLOT_COUNT] = {0};
    Display *d = NULL;
    int sockets[2] = {-1, -1}, status = 0;
    pid_t pid = -1;
    bool success = false;
    unsigned presents = 0, releases = 0, acquires = 0, count = 0;
    int64_t first = 0, last = 0;
    LOG("START host=%d uid=%d generation=%d", getpid(), getuid(), generation);
    CHECK(current && window, "surface unavailable");
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0,
          "socketpair errno=%d", errno);
    pid = start_guest(root, sockets);
    CHECK(pid > 0, "fork errno=%d", errno);
    close(sockets[1]); sockets[1] = -1;
    // Allocation deliberately follows fork. Only the channel is inherited.
    AHardwareBuffer_Desc desc = {.width = WIDTH, .height = HEIGHT, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                 AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY};
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        int rc = AHardwareBuffer_allocate(&desc, &slots[i].buffer);
        CHECK(!rc, "allocate slot=%u rc=%d", i, rc);
        CHECK(register_slot(sockets[0], &slots[i], i), "linear export slot=%u errno=%d", i, errno);
        LOG("EXPORT slot=%u inode=%llu bytes=%lld", i, (unsigned long long)slots[i].identity.st_ino,
            (long long)slots[i].identity.st_size);
    }
    CHECK(slots[0].identity.st_ino != slots[1].identity.st_ino ||
          slots[0].identity.st_dev != slots[1].identity.st_dev, "aliased slots");
    int width = ANativeWindow_getWidth(window), height = ANativeWindow_getHeight(window);
    LOG("QUEUE guest=%d slots=%d stride=%u,%u size=%dx%d window=%dx%d", pid, SLOT_COUNT,
        slots[0].info.stride, slots[1].info.stride, WIDTH, HEIGHT, width, height);
    CHECK(width > 0 && height > 0, "invalid window size");
    d = calloc(1, sizeof(*d));
    CHECK(d, "display allocation");
    if (sem_init(&d->done, 0, 0)) { free(d); d = NULL; LOG("FAIL sem_init"); goto cleanup; }
    atomic_init(&d->refs, 1);
    d->release = d->present = -1;
    d->layer = ASurfaceControl_createFromWindow(window, "AndroidContainer.Guest");
    CHECK(d->layer, "createFromWindow");
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        CHECK((*env)->GetIntField(env, activity, current) == generation, "surface replaced");
        unsigned index = n % SLOT_COUNT;
        Slot *slot = &slots[index];
        int acquire = -1;
        CHECK(receive_target(sockets[0], slot, n, &acquire), "target frame=%u errno=%d", n, errno);
        if (acquire >= 0) ++acquires;
        ASurfaceTransaction *tx = ASurfaceTransaction_create();
        if (!tx && acquire >= 0) close(acquire);
        CHECK(tx, "transaction allocation");
        ASurfaceTransaction_setBuffer(tx, d->layer, slot->buffer, acquire);
        if (!n) {
            ARect src = {0, 0, WIDTH, HEIGHT}, dst = {0, 0, width, height};
            ASurfaceTransaction_setGeometry(tx, d->layer, &src, &dst, 0);
            ASurfaceTransaction_setZOrder(tx, d->layer, 1);
            ASurfaceTransaction_setVisibility(tx, d->layer, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
        }
        atomic_fetch_add(&d->refs, 1);
        ASurfaceTransaction_setOnComplete(tx, d, completed);
        ASurfaceTransaction_apply(tx);
        ASurfaceTransaction_delete(tx);
        struct timespec deadline;
        clock_gettime(CLOCK_MONOTONIC, &deadline);
        deadline.tv_sec += 3;
        CHECK(TEMP_FAILURE_RETRY(sem_timedwait_monotonic_np(&d->done, &deadline)) == 0,
              "onComplete frame=%u errno=%d", n, errno);
        CHECK(d->latch > last, "non-increasing latch frame=%u time=%lld", n, (long long)d->latch);
        if (!n) first = d->latch;
        last = d->latch;
        presents += d->present >= 0;
        releases += d->release >= 0;
        CHECK(return_fences(sockets[0], d, n, index), "fence transfer frame=%u", n);
        ++count;
        if (n < 3 || count % 30 == 0)
            LOG("LATCH seq=%u slot=%u time_ns=%lld present_fds=%u release_fds=%u", n, index,
                (long long)last, presents, releases);
        // Low-motion, bounded diagnostic. This deliberately isn't a throughput benchmark.
        usleep(20000);
    }
    Packet done;
    int extra[2];
    int received = receive_packet(sockets[0], &done, extra);
    for (int i = 0; i < received; ++i) close(extra[i]);
    CHECK(received == 0 && done.type == FINISHED && done.sequence == count &&
          done.presents == presents && done.releases == releases, "guest fence accounting");
    LOG("GUEST_ACK targets=%u backing_verified=%u present_waits=%u release_waits=%u",
        done.sequence, count, done.presents, done.releases);
    for (int attempt = 0; attempt < 100; ++attempt) {
        pid_t result = TEMP_FAILURE_RETRY(waitpid(pid, &status, WNOHANG));
        if (result == pid) { pid = -1; break; }
        CHECK(result == 0, "waitpid errno=%d", errno);
        usleep(10000);
    }
    CHECK(pid == -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "guest exit pid=%d status=%#x", pid, status);
    LOG("DONE frames=%u reuses=%u elapsed_ms=%lld acquire_fds=%u present_signaled=%u "
        "release_signaled=%u guest_exit=0", count, count - SLOT_COUNT,
        (long long)((last - first) / 1000000), acquires, presents, releases);
    success = true;
cleanup:
    if (sockets[0] >= 0) close(sockets[0]);
    if (sockets[1] >= 0) close(sockets[1]);
    if (pid > 0) {
        kill(pid, SIGKILL);
        TEMP_FAILURE_RETRY(waitpid(pid, &status, 0));
        LOG("STOP after=%u child_status=%#x", count, status);
    }
    if (d) {
        if (!success && d->layer) {
            ASurfaceTransaction *tx = ASurfaceTransaction_create();
            if (tx) {
                ASurfaceTransaction_reparent(tx, d->layer, NULL);
                ASurfaceTransaction_apply(tx);
                ASurfaceTransaction_delete(tx);
            }
        }
        drop_display(d);
    }
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        if (slots[i].buffer) AHardwareBuffer_release(slots[i].buffer);
    }
    if (window) ANativeWindow_release(window);
    (*env)->ReleaseStringUTFChars(env, guest_root, root);
    return (*env)->NewStringUTF(env, report);
}

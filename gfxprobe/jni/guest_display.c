#define _GNU_SOURCE
#include "overlay_gpu.h"
#include <linux/sync_file.h>
#include <sys/ioctl.h>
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

// Only one transaction in flight. A late binder callback owns its own reference
// so a timeout or Activity teardown cannot invalidate the layer or the semaphore.
typedef struct {
    ASurfaceControl *layer, *overlay;
    bool overlay_changed;
    atomic_int refs;
    sem_t done;
    int present, release, overlay_release;
    int64_t latch;
} Display;

static void drop_display(Display *d) {
    if (atomic_fetch_sub(&d->refs, 1) != 1) return;
    if (d->present >= 0) close(d->present);
    if (d->release >= 0) close(d->release);
    if (d->overlay_release >= 0) close(d->overlay_release);
    if (d->overlay) ASurfaceControl_release(d->overlay);
    if (d->layer) ASurfaceControl_release(d->layer);
    sem_destroy(&d->done);
    free(d);
}

static void completed(void *context, ASurfaceTransactionStats *stats) {
    Display *d = context;
    d->latch = ASurfaceTransactionStats_getLatchTime(stats);
    d->present = ASurfaceTransactionStats_getPresentFenceFd(stats);
    d->release = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, d->layer);
    if (d->overlay_changed)
        d->overlay_release = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, d->overlay);
    sem_post(&d->done);
    drop_display(d);
}

int export_linear_buffer(AHardwareBuffer *buffer, BufferInfo *info);

static bool register_slot(int socket, RegisteredBuffer *slot, AHardwareBuffer *buffer, unsigned index) {
    slot->info = (BufferInfo){index, index < SLOT_COUNT ? WIDTH : OVERLAY_W,
                              index < SLOT_COUNT ? HEIGHT : OVERLAY_H, 0, FORMAT_RGBA8888};
    int fd = export_linear_buffer(buffer, &slot->info);
    if (fd < 0) return false;
    Packet packet = {.type = BUFFER, .info = slot->info};
    bool ok = fstat(fd, &slot->identity) == 0 && send_packet(socket, &packet, &fd, 1);
    close(fd);
    return ok;
}

// Check sync_file status without waiting. The exported FD travels to the
// guest; only its submitted acquire descriptor is passed to SurfaceControl.
static bool check_sync(int fd, unsigned *pending) {
    struct sync_file_info info = {0};
    if (ioctl(fd, SYNC_IOC_FILE_INFO, &info) || !info.num_fences || info.status < 0) return false;
    if (info.status == 0) ++*pending;
    return true;
}

static bool return_fences(int socket, Display *d, const Packet *frame) {
    Packet reply = {.type = COMPLETE, .sequence = frame->sequence, .info.slot = frame->info.slot,
                    .action = frame->action, .overlay.slot = frame->overlay.slot};
    int fds[MAX_FDS];
    unsigned count = 0;
    if (d->present >= 0) { reply.fences |= PRESENT_FD; fds[count++] = d->present; }
    if (d->release >= 0) { reply.fences |= RELEASE_FD; fds[count++] = d->release; }
    if (d->overlay_release >= 0) {
        reply.fences |= OVERLAY_RELEASE_FD;
        fds[count++] = d->overlay_release;
    }
    bool ok = send_packet(socket, &reply, fds, count);
    for (unsigned i = 0; i < count; ++i) close(fds[i]);
    d->present = d->release = d->overlay_release = -1;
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
    RegisteredBuffer slots[POOL_SIZE] = {0};
    AHardwareBuffer *buffers[POOL_SIZE] = {0};
    OverlayGpu *gpu = NULL;
    unsigned gl_draws = 0, draws = 0, pending_export = 0, pending_submit = 0;
    int active = -1;
    unsigned updates = 0, holds = 0, removals = 0, overlay_releases = 0;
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
                 AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT};
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        if (i == SLOT_COUNT) {
            desc.width = OVERLAY_W;
            desc.height = OVERLAY_H;
        }
        int rc = AHardwareBuffer_allocate(&desc, &buffers[i]);
        CHECK(!rc, "allocate slot=%u rc=%d", i, rc);
        CHECK(register_slot(sockets[0], &slots[i], buffers[i], i), "linear export slot=%u errno=%d", i, errno);
        for (unsigned j = 0; j < i; ++j)
            CHECK(slots[i].identity.st_ino != slots[j].identity.st_ino ||
                  slots[i].identity.st_dev != slots[j].identity.st_dev, "aliased slots");
        LOG("EXPORT slot=%u stride=%u inode=%llu bytes=%lld", i, slots[i].info.stride, (unsigned long long)slots[i].identity.st_ino,
            (long long)slots[i].identity.st_size);
    }
    gpu = open_gpu(buffers);
    CHECK(gpu, "GPU target import");
    int width = ANativeWindow_getWidth(window), height = ANativeWindow_getHeight(window);
    LOG("QUEUE guest=%d slots=%d stride=%u,%u size=%dx%d window=%dx%d", pid, POOL_SIZE,
        slots[0].info.stride, slots[1].info.stride, WIDTH, HEIGHT, width, height);
    CHECK(width > 0 && height > 0, "invalid window size");
    d = calloc(1, sizeof(*d));
    CHECK(d, "display allocation");
    if (sem_init(&d->done, 0, 0)) { free(d); d = NULL; LOG("FAIL sem_init"); goto cleanup; }
    atomic_init(&d->refs, 1);
    d->release = d->present = d->overlay_release = -1;
    d->layer = ASurfaceControl_createFromWindow(window, "AndroidContainer.Guest");
    CHECK(d->layer, "createFromWindow");
    for (unsigned n = 0; n < FRAME_COUNT; ++n) {
        CHECK((*env)->GetIntField(env, activity, current) == generation, "surface replaced");
        unsigned index = n % SLOT_COUNT;
        Packet frame;
        int fds[MAX_FDS];
        int nfds = receive_packet(sockets[0], &frame, fds);
        CHECK(nfds >= 0, "receive frame=%u errno=%d", n, errno);
        if (frame.type != DRAW) for (int i = 0; i < nfds; ++i) close(fds[i]);
        CHECK(frame.type == DRAW, "missing base draw seq=%u", n);
        int overlay_slot = -1;
        // Each frame must start with a base draw. At most one overlay draw may
        // follow it, and neither producer can write a currently displayed slot.
        for (unsigned layer = 0; layer < 2 && frame.type == DRAW; ++layer) {
            unsigned id = frame.info.slot;
            bool allowed = layer ? id >= SLOT_COUNT && id < POOL_SIZE && (int)id != active : id == index;
            bool valid_draw = nfds == 1 && frame.sequence == n && allowed &&
                              matches_buffer(&slots[id], &frame.info, fds[0]);
            for (int i = 0; i < nfds; ++i) close(fds[i]);
            CHECK(valid_draw,
                  "invalid draw seq=%u slot=%u", n, id);
            int fd = draw_gpu(gpu, id, sockets[0], &gl_draws);
            CHECK(fd >= 0, "GPU draw/export seq=%u slot=%u", n, id);
            Packet reply = {.type = DRAW_FENCE, .sequence = n, .info.slot = id};
            bool sent = check_sync(fd, &pending_export) && send_packet(sockets[0], &reply, &fd, 1);
            close(fd);
            CHECK(sent, "native sync export seq=%u errno=%d", n, errno);
            ++draws;
            if (layer) overlay_slot = id;
            nfds = receive_packet(sockets[0], &frame, fds);
            CHECK(nfds >= 0, "GPU response seq=%u errno=%d", n, errno);
        }
        bool valid = match_frame(&frame, fds, nfds, n, slots, active);
        if (overlay_slot >= 0) {
            valid = valid && frame.action == UPDATE && frame.overlay.slot == (unsigned)overlay_slot &&
                    frame.fences == 3 && check_sync(fds[2], &pending_submit) && check_sync(fds[3], &pending_submit);
        } else valid = valid && frame.action != UPDATE && frame.fences == 1 && check_sync(fds[1], &pending_submit);
        ARect dst = {0};
        if (valid && (frame.action == UPDATE || frame.action == MOVE)) {
            Rect r = frame.dest;
            dst = (ARect){r.left * width / WIDTH, r.top * height / HEIGHT,
                          r.right * width / WIDTH, r.bottom * height / HEIGHT};
            valid = dst.left < dst.right && dst.top < dst.bottom;
            if (valid && !d->overlay)
                d->overlay = ASurfaceControl_createFromWindow(window, "AndroidContainer.Overlay");
            valid = valid && d->overlay;
        }
        ASurfaceTransaction *tx = valid ? ASurfaceTransaction_create() : NULL;
        if (!tx) for (int i = 0; i < nfds; ++i) close(fds[i]);
        CHECK(tx, "invalid batch or transaction allocation frame=%u", n);
        int next = 0;
        close(fds[next++]);
        if (frame.action == UPDATE) close(fds[next++]);
        acquires += __builtin_popcount(frame.fences);
        ASurfaceTransaction_setBuffer(tx, d->layer, buffers[index],
                                      frame.fences & 1 ? fds[next++] : -1);
        d->overlay_changed = frame.action == UPDATE || frame.action == REMOVE;
        if (frame.action == UPDATE) {
            Rect r = frame.crop;
            ARect src = {r.left, r.top, r.right, r.bottom};
            active = frame.overlay.slot;
            ASurfaceTransaction_setBuffer(tx, d->overlay, buffers[active],
                                          frame.fences & 2 ? fds[next++] : -1);
            ASurfaceTransaction_setGeometry(tx, d->overlay, &src, &dst, 0);
            ASurfaceTransaction_setZOrder(tx, d->overlay, 2);
            ASurfaceTransaction_setVisibility(tx, d->overlay, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
            ++updates;
        } else if (frame.action == MOVE) {
            Rect r = frame.crop;
            ARect src = {r.left, r.top, r.right, r.bottom};
            ASurfaceTransaction_setGeometry(tx, d->overlay, &src, &dst, 0);
            ++holds;
        } else if (frame.action == REMOVE) {
            ASurfaceTransaction_reparent(tx, d->overlay, NULL);
            ++removals;
        } else if (active >= 0) ++holds;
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
        overlay_releases += d->overlay_release >= 0;
        if (frame.action == REMOVE) {
            LOG("REMOVE seq=%u slot=%d release_fd=%d", n, active, d->overlay_release >= 0);
            ASurfaceControl_release(d->overlay);
            d->overlay = NULL;
            active = -1;
        }
        CHECK(return_fences(sockets[0], d, &frame), "fence transfer frame=%u", n);
        ++count;
        if (n < 3 || count % 30 == 0)
            LOG("LATCH seq=%u slot=%u time_ns=%lld present_fds=%u release_fds=%u", n, index,
                (long long)last, presents, releases);
        // Low-motion, bounded diagnostic. This deliberately isn't a throughput benchmark.
        usleep(20000);
    }
    Packet done;
    int extra[MAX_FDS];
    int received = receive_packet(sockets[0], &done, extra);
    for (int i = 0; i < received; ++i) close(extra[i]);
    CHECK(received == 0 && done.type == COMPOSER_CLOSED && done.sequence == count &&
          done.releases == releases && done.direct_frames == count, "composer close accounting");
    unsigned direct = done.direct_frames;
    unsigned retired = done.overlay_releases;
    received = receive_packet(sockets[0], &done, extra);
    for (int i = 0; i < received; ++i) close(extra[i]);
    CHECK(received == 0 && done.type == FINISHED && done.sequence == count &&
          done.presents == presents && done.overlay_releases + retired == overlay_releases,
          "guest fence accounting");
    LOG("HWC2 frames=%u direct=%u release_waits=%u destroyed_layer_waits=%u",
        count, direct, done.overlay_releases, retired);
    LOG("GLES draw_calls=%u direct_ahb_frames=%u", gl_draws, draws);
    LOG("GPU draws=%u sync_exports=%u sync_submits=%u pending_export=%u pending_submit=%u",
        draws, draws, acquires, pending_export, pending_submit);
    LOG("OVERLAY size=%dx%d updates=%u holds=%u removals=%u release_waits=%u",
        OVERLAY_W, OVERLAY_H, updates, holds, removals, overlay_releases);
    LOG("GUEST_ACK targets=%u backing_verified=%u present_waits=%u release_waits=%u",
        done.sequence, count, done.presents, releases);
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
                if (d->overlay) ASurfaceTransaction_reparent(tx, d->overlay, NULL);
                ASurfaceTransaction_apply(tx);
                ASurfaceTransaction_delete(tx);
            }
        }
        drop_display(d);
    }
    close_gpu(gpu);
    for (unsigned i = 0; i < POOL_SIZE; ++i) {
        if (buffers[i]) AHardwareBuffer_release(buffers[i]);
    }
    if (window) ANativeWindow_release(window);
    (*env)->ReleaseStringUTFChars(env, guest_root, root);
    return (*env)->NewStringUTF(env, report);
}

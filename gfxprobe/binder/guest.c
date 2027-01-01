// Replace the image's virtual driver entry points; keep Android Parcel/libbinder ABI.
#include "compat.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>

static const char *broker_dir(void) {
#ifndef __ANDROID__
    const char *dir = getenv("AC_BINDER_DIR");
    if (dir) return dir;
#endif
    return "/dev/container-binder";
}
#include "client.inc"

static int (*identity_uid)(int, int);
void container_binder_set_identity(int (*callback)(int, int)) { identity_uid = callback; }
int ac_authenticated_uid(int pid, int fallback) {
    return identity_uid ? identity_uid(pid, fallback) : fallback;
}

static int enabled(void) {
    const char *mode = getenv("AC_BINDER_NATIVE");
    return mode && !strcmp(mode, "1");
}
static long result(long value) {
    if (value < 0 && value > -4096) { errno = (int)-value; return -1; }
    return value;
}
static void *original(const char *name) { return dlsym(RTLD_NEXT, name); }

int virtual_binder_open(const char *path, int flags) {
    if (enabled()) return (int)result(tawcroot_binder_open(AT_FDCWD, path, flags));
    int (*fn)(const char *, int) = original("virtual_binder_open");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(path, flags);
}
int virtual_binder_ioctl(int fd, unsigned cmd, void *arg) {
    if (enabled()) {
        long rc = tawcroot_binder_ioctl(fd, cmd, (long)arg, NULL);
        if (rc == -EFAULT)
            fprintf(stderr, "ContainerBinder: ioctl failed pid=%d tid=%ld fd=%d cmd=0x%x status=%ld\n",
                    getpid(), syscall(SYS_gettid), fd, cmd, rc);
        return (int)result(rc);
    }
    int (*fn)(int, unsigned, void *) = original("virtual_binder_ioctl");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(fd, cmd, arg);
}
void *virtual_binder_mmap(void *p, size_t n, int prot, int flags, int fd, off_t offset) {
    if (enabled()) {
        tawcroot_syscall_args args = {(long)p, (long)n, prot, flags, fd, offset};
        return (void *)result(handle_mmap(&args, NULL));
    }
    void *(*fn)(void *, size_t, int, int, int, off_t) = original("virtual_binder_mmap");
    if (!fn) { errno = ENOSYS; return MAP_FAILED; }
    return fn(p, n, prot, flags, fd, offset);
}
int virtual_binder_setup_polling(int fd, int *out) {
    if (enabled()) {
        if (!out || !find_binder(fd)) { errno = EINVAL; return -1; }
        // The process socket remains readable while the broker has queued work.
        *out = fd;
        return 0;
    }
    int (*fn)(int, int *) = original("virtual_binder_setup_polling");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(fd, out);
}

int ac_broker_main(int, char **);
static pthread_mutex_t startup_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t startup_changed = PTHREAD_COND_INITIALIZER;
static int startup_status;
void ac_broker_ready(void) {
    pthread_mutex_lock(&startup_lock);
    startup_status = 1;
    pthread_cond_broadcast(&startup_changed);
    pthread_mutex_unlock(&startup_lock);
}
static void *broker(void *unused) {
    (void)unused;
    char *args[] = {"container-binderd", (char *)broker_dir(), NULL};
    int rc = ac_broker_main(2, args);
    pthread_mutex_lock(&startup_lock);
    startup_status = -1;
    pthread_cond_broadcast(&startup_changed);
    pthread_mutex_unlock(&startup_lock);
    fprintf(stderr, "ContainerBinder: broker exited=%d\n", rc);
    return NULL;
}
int virtual_binder_driver_main(const char *path, int mode) {
    if (!enabled()) {
        int (*fn)(const char *, int) = original("virtual_binder_driver_main");
        if (!fn) { errno = ENOSYS; return -1; }
        return fn(path, mode);
    }
    pthread_mutex_lock(&startup_lock);
    if (!startup_status) {
        pthread_t worker;
        startup_status = 2;
        int rc = pthread_create(&worker, NULL, broker, NULL);
        if (rc) startup_status = -1;
        else pthread_detach(worker);
    }
    while (startup_status == 2) pthread_cond_wait(&startup_changed, &startup_lock);
    int ok = startup_status == 1;
    pthread_mutex_unlock(&startup_lock);
    if (ok) fprintf(stderr, "ContainerBinder: public broker ready; legacy driver disabled\n");
    return ok ? 0 : -1;
}

// The same broker owns distinct Binder and HIDL contexts. HSM must not start a second one.
int hw_virtual_binder_driver_main(const char *path, int mode) {
    if (enabled()) {
        // HSM can start concurrently with the registry. Require a real BW_HELLO
        // reply before reporting success, even if the socket already exists.
        int fd = virtual_binder_open("/dev/hwbinder", O_RDWR | O_CLOEXEC);
        if (fd < 0) return -1;
        return close(fd);
    }
    int (*fn)(const char *, int) = original("hw_virtual_binder_driver_main");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(path, mode);
}
int hw_virtual_binder_open(const char *path, int flags) {
    if (enabled()) return virtual_binder_open(path, flags);
    int (*fn)(const char *, int) = original("hw_virtual_binder_open");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(path, flags);
}
// Only the public VNDK libhidlbase imports this entry. Never fall through to
// a host device or activate an image driver after a failed public handshake.
int acHo(const char *path, int flags) {
    if (!enabled() || !path || strcmp(path, "/dev/hwbinder")) { errno = ENODEV; return -1; }
    int fd = hw_virtual_binder_open(path, flags);
    if (fd >= 0) fprintf(stderr, "ContainerBinder: AOSP HIDL 33 connected pid=%d\n", getpid());
    return fd;
}
// libhidlbase's becomeContextManager() returns void. Require a successful
// broker reply in this process before the directory can publish ready.
static int hw_context_claimed;
int container_binder_hw_context_claimed(void) { return hw_context_claimed; }
int hw_virtual_binder_ioctl(int fd, unsigned cmd, void *arg) {
    if (enabled()) {
        int rc = virtual_binder_ioctl(fd, cmd, arg);
        if (!rc && (cmd == BINDER_SET_CONTEXT_MGR || cmd == BINDER_SET_CONTEXT_MGR_EXT))
            hw_context_claimed = 1;
        return rc;
    }
    int (*fn)(int, unsigned, void *) = original("hw_virtual_binder_ioctl");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(fd, cmd, arg);
}
void *hw_virtual_binder_mmap(void *p, size_t n, int prot, int flags, int fd, off_t offset) {
    if (enabled()) return virtual_binder_mmap(p, n, prot, flags, fd, offset);
    void *(*fn)(void *, size_t, int, int, int, off_t) = original("hw_virtual_binder_mmap");
    if (!fn) { errno = ENOSYS; return MAP_FAILED; }
    return fn(p, n, prot, flags, fd, offset);
}
int hw_virtual_binder_setup_polling(int fd, int *out) {
    if (enabled()) return virtual_binder_setup_polling(fd, out);
    int (*fn)(int, int *) = original("hw_virtual_binder_setup_polling");
    if (!fn) { errno = ENOSYS; return -1; }
    return fn(fd, out);
}
// Resolve once, outside the close path. Preserve Bionic's normal close checks
// for non-Binder descriptors and for compatibility sessions.
static int (*libc_close)(int);
__attribute__((constructor)) static void resolve_close(void) {
    libc_close = original("close");
}
int close(int fd) {
    if (fd >= TAWCROOT_RESERVED_FD_BASE && enabled()) tawcroot_binder_close(fd);
    return libc_close ? libc_close(fd) : (int)syscall(SYS_close, fd);
}

// Short names fit in the VNDK DSO's existing string table (see vndk.py).
extern __typeof(hw_virtual_binder_ioctl) acHi __attribute__((alias("hw_virtual_binder_ioctl")));
extern __typeof(hw_virtual_binder_mmap) acHm __attribute__((alias("hw_virtual_binder_mmap")));

// Unlike libhidlbase, VNDK libbinder also uses __open_2/access for ordinary
// files and mmap for Parcel blobs. Only driver paths belong to the broker.
static const char *binder_device(const char *path) {
    if (!strcmp(path, "/dev/vbinder")) return "binder";
    return device_name(path);
}
int acBa(const char *path, int mode) {
    const char *name = binder_device(path);
    if (!name) return access(path, mode);
    if (!enabled()) { errno = ENODEV; return -1; }
    char socket_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    int n = snprintf(socket_path, sizeof(socket_path), "%s/%s", broker_dir(), name);
    if (n < 0 || (size_t)n >= sizeof(socket_path)) { errno = ENAMETOOLONG; return -1; }
    return access(socket_path, mode);
}
int acBo(const char *path, int flags) {
    if (!binder_device(path)) {
        if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) { errno = EINVAL; return -1; }
        return open(path, flags);
    }
    if (!enabled()) { errno = ENODEV; return -1; }
    int fd = virtual_binder_open(path, flags);
    if (fd >= 0) fprintf(stderr, "ContainerBinder: AOSP Binder 33 connected pid=%d driver=%s\n", getpid(), path);
    return fd;
}
void *acBm(void *p, size_t n, int prot, int flags, int fd, off_t offset) {
    if (!find_binder(fd)) return mmap(p, n, prot, flags, fd, offset);
    return virtual_binder_mmap(p, n, prot, flags, fd, offset);
}
extern __typeof(virtual_binder_ioctl) acBi __attribute__((alias("virtual_binder_ioctl")));

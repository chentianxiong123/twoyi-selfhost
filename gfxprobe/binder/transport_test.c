// Three real processes, Android Binder UAPI, no image library or kernel Binder.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/android/binder.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "copy_filter_test.h"

void container_binder_set_identity(int (*)(int, int));
int hw_virtual_binder_driver_main(const char *, int);
int virtual_binder_driver_main(const char *, int);
int virtual_binder_open(const char *, int);
int virtual_binder_ioctl(int, unsigned, void *);
void *virtual_binder_mmap(void *, size_t, int, int, int, off_t);

#define CHECK(x) do { if (!(x)) { perror(#x); abort(); } } while (0)
static int fd;
static uid_t expected_uid;
static int guest_uid(int pid, int fallback) {
    return pid > 0 && fallback == (int)getuid() ? fallback + 12345 : -1;
}
static unsigned char outgoing[8192];
static size_t used;
static int server, received, died;
static volatile sig_atomic_t interrupted;
static void interrupt_wait(int sig) { (void)sig; ++interrupted; }
static uint32_t handle;
static int fda_borrowed = -1, fda_retained = -1, ordinary_received = -1;
static const uint64_t nonce = 0x4f83b2ce97a10342ULL;
static struct { uint64_t value; struct binder_fd_object fd; struct flat_binder_object node; } payload;

static void command(uint32_t cmd, const void *arg) {
    size_t size = _IOC_SIZE(cmd);
    CHECK(used + 4 + size <= sizeof(outgoing));
    memcpy(outgoing + used, &cmd, 4);
    if (size) memcpy(outgoing + used + 4, arg, size);
    used += 4 + size;
}
static void transaction(uint32_t cmd, uint32_t target, uint32_t code, unsigned flags,
        void *bytes, size_t size, binder_size_t *offsets, size_t count) {
    struct binder_transaction_data tr = { .target.handle = target, .code = code, .flags = flags,
        .data_size = size, .offsets_size = count * sizeof(*offsets),
        .data.ptr = {(uintptr_t)bytes, (uintptr_t)offsets} };
    command(cmd, &tr);
}
static void flush(void) {
    struct binder_write_read bwr = { .write_size = used, .write_buffer = (uintptr_t)outgoing };
    CHECK(!virtual_binder_ioctl(fd, BINDER_WRITE_READ, &bwr));
    CHECK(bwr.write_consumed == used);
    used = 0;
}
static void step(void) {
    unsigned char bytes[4096];
    struct binder_write_read bwr = { .write_size = used, .write_buffer = (uintptr_t)outgoing,
        .read_size = sizeof(bytes), .read_buffer = (uintptr_t)bytes };
    CHECK(!virtual_binder_ioctl(fd, BINDER_WRITE_READ, &bwr));
    CHECK(bwr.write_consumed == used);
    used = 0;
    for (size_t at = 0; at < bwr.read_consumed;) {
        uint32_t cmd;
        CHECK(bwr.read_consumed - at >= 4);
        memcpy(&cmd, bytes + at, 4);
        size_t size = _IOC_SIZE(cmd);
        at += 4;
        CHECK(size <= bwr.read_consumed - at);
        if (cmd == BR_INCREFS || cmd == BR_ACQUIRE) {
            struct binder_ptr_cookie pc; memcpy(&pc, bytes + at, sizeof(pc));
            command(cmd == BR_INCREFS ? BC_INCREFS_DONE : BC_ACQUIRE_DONE, &pc);
        } else if (cmd == BR_TRANSACTION || cmd == BR_REPLY || cmd == BR_TRANSACTION_SEC_CTX) {
            struct binder_transaction_data tr; memcpy(&tr, bytes + at, sizeof(tr));
            int freed = 0;
            CHECK(tr.sender_euid == expected_uid);
            if (server && tr.code == 3) { CHECK(tr.flags & TF_ONE_WAY); _exit(0); }
            if (server) {
                CHECK(cmd != BR_REPLY && tr.sender_pid != getpid());
                if (tr.code == 1) {
                    CHECK(tr.data_size == sizeof(payload) && tr.offsets_size == 2 * sizeof(binder_size_t));
                    memcpy(&payload, (void *)(uintptr_t)tr.data.ptr.buffer, sizeof(payload));
                    CHECK(payload.value == nonce && payload.fd.hdr.type == BINDER_TYPE_FD);
                    uint64_t actual = 0; CHECK(pread(payload.fd.fd, &actual, 8, 0) == 8 && actual == nonce);
                    payload.value ^= 0x513;
                    payload.node = (struct flat_binder_object){ .hdr.type = BINDER_TYPE_BINDER,
                        .flags = FLAT_BINDER_FLAG_ACCEPTS_FDS, .binder = 0x12345000, .cookie = 0x54321000 };
                    binder_size_t offsets[] = {offsetof(__typeof__(payload), fd), offsetof(__typeof__(payload), node)};
                    transaction(BC_REPLY, 0, 0, TF_ACCEPT_FDS, &payload, sizeof(payload), offsets, 2);
                    flush(); // offsets and the returned fd must remain valid until consumed
                    ordinary_received = payload.fd.fd;
                } else if (tr.code == 4) {
                    struct { struct binder_buffer_object ptr; struct binder_fd_array_object fds; } sg;
                    CHECK(tr.data_size == sizeof(sg));
                    memcpy(&sg, (void *)(uintptr_t)tr.data.ptr.buffer, sizeof(sg));
                    CHECK(sg.ptr.hdr.type == BINDER_TYPE_PTR && sg.ptr.length == 8);
                    CHECK(sg.fds.hdr.type == BINDER_TYPE_FDA && sg.fds.num_fds == 1);
                    int incoming; memcpy(&incoming, (void *)(uintptr_t)sg.ptr.buffer, 4);
                    uint64_t actual = 0; CHECK(pread(incoming, &actual, 8, 0) == 8 && actual == nonce);
                    fda_borrowed = incoming;
                    fda_retained = fcntl(incoming, F_DUPFD_CLOEXEC, 0);
                    CHECK(fda_retained >= 0);
                    // No reply/work is pending. FDA free+read must return so
                    // the client can finish the deferred close, as Binder does.
                    binder_uintptr_t ptr = tr.data.ptr.buffer;
                    command(BC_FREE_BUFFER, &ptr);
                    unsigned char nothing[128];
                    struct binder_write_read idle = {.write_size=used, .write_buffer=(uintptr_t)outgoing,
                        .read_size=sizeof(nothing), .read_buffer=(uintptr_t)nothing};
                    CHECK(!virtual_binder_ioctl(fd, BINDER_WRITE_READ, &idle));
                    CHECK(idle.write_consumed == used && idle.read_consumed >= 4);
                    used = 0; freed = 1;
                    CHECK(fcntl(incoming, F_GETFD) == -1 && errno == EBADF);
                    payload.value = nonce + 3;
                    transaction(BC_REPLY, 0, 0, 0, &payload.value, 8, NULL, 0);
                } else {
                    CHECK(tr.code == 2 && tr.target.ptr == 0x12345000 && tr.cookie == 0x54321000);
                    // Deliver an ordinary, non-SA_RESTART signal while the
                    // client waits for this reply; it must still get BW_DONE.
                    usleep(20000);
                    CHECK(!kill(tr.sender_pid, SIGUSR1));
                    usleep(20000);
                    payload.value = nonce + 2;
                    transaction(BC_REPLY, 0, 0, 0, &payload.value, 8, NULL, 0);
                }
            } else {
                CHECK(cmd == BR_REPLY);
                if (!received) {
                    CHECK(tr.data_size == sizeof(payload));
                    memcpy(&payload, (void *)(uintptr_t)tr.data.ptr.buffer, sizeof(payload));
                    CHECK(payload.value == (nonce ^ 0x513) && payload.node.hdr.type == BINDER_TYPE_HANDLE);
                    uint64_t actual = 0; CHECK(pread(payload.fd.fd, &actual, 8, 0) == 8 && actual == nonce);
                    close(payload.fd.fd);
                    handle = payload.node.handle;
                    command(BC_ACQUIRE, &handle);
                } else {
                    uint64_t actual; memcpy(&actual, (void *)(uintptr_t)tr.data.ptr.buffer, 8);
                    CHECK(actual == nonce + (received == 1 ? 2 : 3));
                }
                received++;
            }
            if (!freed) { binder_uintptr_t ptr = tr.data.ptr.buffer; command(BC_FREE_BUFFER, &ptr); }
        } else if (cmd == BR_DEAD_BINDER) {
            binder_uintptr_t cookie; memcpy(&cookie, bytes + at, sizeof(cookie));
            CHECK(cookie == 0xaabbccdd); command(BC_DEAD_BINDER_DONE, &cookie); died++;
        } else {
            CHECK(cmd == BR_NOOP || cmd == BR_TRANSACTION_COMPLETE || cmd == BR_SPAWN_LOOPER ||
                  cmd == BR_RELEASE || cmd == BR_DECREFS || cmd == BR_OK);
        }
        at += size;
    }
}
int main(int argc, char **argv) {
    CHECK(argc == 2);
    alarm(20);
    if (!strcmp(argv[1], "broker")) {
        container_binder_set_identity(guest_uid);
        CHECK(!virtual_binder_driver_main("/dev/vbinder", 0));
        puts("READY"); fflush(stdout);
        for (;;) pause();
    }
    const char *device = getenv("AC_BINDER_TEST_DEVICE");
    int hidl = device && !strcmp(device, "/dev/hwbinder");
    expected_uid = hidl ? getuid() : (uid_t)guest_uid(getpid(), getuid());
    if (hidl && !strcmp(argv[1], "server")) CHECK(!hw_virtual_binder_driver_main(device, 0));
    fd = virtual_binder_open(device ? device : "/dev/vbinder", O_RDWR | O_CLOEXEC); CHECK(fd >= 0);
    struct binder_version version; CHECK(!virtual_binder_ioctl(fd, BINDER_VERSION, &version));
    CHECK(version.protocol_version == BINDER_CURRENT_PROTOCOL_VERSION);
    CHECK(virtual_binder_ioctl(fd, BINDER_VERSION, (void *)1) == -1 && errno == EFAULT);
    CHECK(virtual_binder_mmap(NULL, 1 << 20, PROT_READ, MAP_PRIVATE, fd, 0) != MAP_FAILED);
    // Restrict after earlier copies succeeded, as renderer startup does.
    const char *copy_error = getenv("AC_BINDER_TEST_COPY_ERRNO");
    if (copy_error) restrict_copy(atoi(copy_error), 0);
    if (getenv("AC_BINDER_TEST_NO_PPOLL")) restrict_poll();
    struct sigaction action = {.sa_handler = interrupt_wait};
    CHECK(!sigemptyset(&action.sa_mask));
    CHECK(!sigaction(SIGUSR1, &action, NULL));
    uint32_t max = 0; CHECK(!virtual_binder_ioctl(fd, BINDER_SET_MAX_THREADS, &max));
    server = !strcmp(argv[1], "server");
    command(BC_ENTER_LOOPER, NULL);
    if (server) {
        struct flat_binder_object context = {.flags = FLAT_BINDER_FLAG_ACCEPTS_FDS};
        CHECK(!virtual_binder_ioctl(fd, BINDER_SET_CONTEXT_MGR_EXT, &context));
        flush();
        puts("READY"); fflush(stdout);
        for (;;) {
            step();
            if (used) flush();
            if (fda_borrowed >= 0) {
                CHECK(fcntl(fda_borrowed, F_GETFD) == -1 && errno == EBADF);
                uint64_t actual = 0;
                CHECK(pread(fda_retained, &actual, 8, 0) == 8 && actual == nonce);
                CHECK(!close(fda_retained));
                fda_borrowed = fda_retained = -1;
            }
            if (ordinary_received >= 0) {
                CHECK(fcntl(ordinary_received, F_GETFD) >= 0);
                CHECK(!close(ordinary_received));
                ordinary_received = -1;
            }
        }
    }
    int mem = memfd_create("binder-test", MFD_CLOEXEC); CHECK(mem >= 0);
    CHECK(write(mem, &nonce, 8) == 8);
    payload.value = nonce;
    payload.fd = (struct binder_fd_object){ .hdr.type = BINDER_TYPE_FD, .fd = mem };
    payload.node.hdr.type = BINDER_TYPE_BINDER; // null object
    binder_size_t offsets[] = {offsetof(__typeof__(payload), fd), offsetof(__typeof__(payload), node)};
    transaction(BC_TRANSACTION, 0, 1, TF_ACCEPT_FDS, &payload, sizeof(payload), offsets, 2);
    while (!received) step();
    CHECK(handle > 0);
    transaction(BC_TRANSACTION, handle, 2, 0, NULL, 0, NULL, 0);
    while (received < 2) step();
    CHECK(interrupted == 1);
    int array[] = {mem, -1};
    struct { struct binder_buffer_object ptr; struct binder_fd_array_object fds; } sg = {
        .ptr = {.hdr.type = BINDER_TYPE_PTR, .buffer = (uintptr_t)array, .length = sizeof(array)},
        .fds = {.hdr.type = BINDER_TYPE_FDA, .num_fds = 1, .parent = 0, .parent_offset = 0} };
    binder_size_t sg_offsets[] = {0, offsetof(__typeof__(sg), fds)};
    struct binder_transaction_data_sg tsg = { .transaction_data = {.target.handle = handle,
        .code = 4, .flags = TF_ACCEPT_FDS, .data_size = sizeof(sg), .offsets_size = sizeof(sg_offsets),
        .data.ptr = {(uintptr_t)&sg, (uintptr_t)sg_offsets}}, .buffers_size = 8 };
    for (unsigned i = 0; i < 96; ++i) {
        command(BC_TRANSACTION_SG, &tsg);
        while (received < 3 + (int)i) step();
    }
    struct binder_handle_cookie death = {.handle = handle, .cookie = 0xaabbccdd};
    command(BC_REQUEST_DEATH_NOTIFICATION, &death);
    transaction(BC_TRANSACTION, handle, 3, TF_ONE_WAY, NULL, 0, NULL, 0);
    while (!died) step();
    flush();
    close(mem);
    close(fd);
    puts("PASS sender UID / sync reply / interrupted wait / caller-owned FD / binder-to-handle / remote node call / 96 HIDL FDA frees with live clone / oneway / death / EFAULT");
    return 0;
}

// binder13/diagnostic/binder_probe.c
// Independent minimal ARM64 Binder probe (raw kernel protocol, no libbinder
// link). Verifies: open /dev/binder, BINDER_VERSION, mmap, become context
// manager (opt-in), register a test service, query it, transact, death
// notification. Every step reports a stable marker; failures include errno
// and the exact ioctl request number. Nothing is faked: if the kernel has no
// binder device the probe exits with an explicit error, never a pass.
//
// Build (static, ARM64): aarch64-linux-gnu-gcc-14 -O2 -static -Wall -Wextra -o binder_probe binder_probe.c
// Run: ./binder_probe /dev/binder   (default path if no arg given)
// Exit codes: 0 all steps attempted reached the payload stage or completed;
//             see markers on stdout for actual results. Non-zero = fatal
//             before payload stage (open/version/mmap/ioctl).
//
// Modes (argv[2]): "full" runs context-manager registration + transact +
// death-notify. Default "open-only" stops after VERSION/mmap and transact
// to handle 0 as a plain client (client mode).
//
// NOTE: context-manager registration is one-shot per device: only the first
// binder_fd in the kernel that calls BINDER_SET_CONTEXT_MGR_EXT wins; a
// second register attempt gets EBUSY. The host reports -20 (ENOSPC) for the
// host binder devices which is the same phenomenon.
//
// Protocol reference: Linux uapi linux/android/binder.h (kernel headers
// 6.12.95+deb13-common on the dev host). Transaction payload format used for
// the self-transaction is our own: 4-byte code + 4-byte value in, value+1 out.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <poll.h>
#include <sys/wait.h>

// --- binder protocol constants (from uapi linux/android/binder.h) -----------
typedef uint64_t binder_uintptr_t;
typedef uint64_t binder_size_t;

#define B_PACK_CHARS(c1,c2,c3,c4) ((((c1)<<24)) | (((c2)<<16)) | (((c3)<<8)) | (c4))
#define B_TYPE_LARGE 0x85
enum {
    BINDER_TYPE_BINDER      = B_PACK_CHARS('s','b','*',B_TYPE_LARGE),
    BINDER_TYPE_WEAK_BINDER = B_PACK_CHARS('w','b','*',B_TYPE_LARGE),
    BINDER_TYPE_HANDLE      = B_PACK_CHARS('s','h','*',B_TYPE_LARGE),
    BINDER_TYPE_WEAK_HANDLE = B_PACK_CHARS('w','h','*',B_TYPE_LARGE),
    BINDER_TYPE_FD          = B_PACK_CHARS('f','d','*',B_TYPE_LARGE),
    BINDER_TYPE_FDA         = B_PACK_CHARS('f','d','a',B_TYPE_LARGE),
    BINDER_TYPE_PTR         = B_PACK_CHARS('p','t','*',B_TYPE_LARGE),
};
#define FLAT_BINDER_FLAG_ACCEPTS_FDS 0x100

struct binder_object_header { uint32_t type; };
struct flat_binder_object {
    struct binder_object_header hdr;
    uint32_t flags;
    union { binder_uintptr_t binder; uint32_t handle; };
    binder_uintptr_t cookie;
};
struct binder_write_read {
    binder_size_t write_size, write_consumed;
    binder_uintptr_t write_buffer;
    binder_size_t read_size, read_consumed;
    binder_uintptr_t read_buffer;
};
struct binder_version { int32_t protocol_version; };
struct binder_ptr_cookie {
    binder_uintptr_t ptr, cookie;
};
struct binder_transaction_data {
    union { uint32_t handle; binder_uintptr_t ptr; } target;
    binder_uintptr_t cookie;
    uint32_t code, flags;
    int32_t sender_pid;
    uint32_t sender_euid;
    binder_size_t data_size, offsets_size;
    union {
        struct { binder_uintptr_t buffer, offsets; } ptr;
        uint8_t buf[8];
    } data;
};
struct binder_handle_cookie { uint32_t handle; binder_uintptr_t cookie; };
struct binder_pri_desc { int32_t priority; uint32_t desc; };

// ioctl request numbers (generic _IOW/_IOR/_IOWR use the kernel macros)
#define BINDER_WRITE_READ _IOWR('b', 1, struct binder_write_read)
#define BINDER_SET_CONTEXT_MGR _IOW('b', 7, int32_t)
#define BINDER_VERSION _IOWR('b', 9, struct binder_version)
#define BINDER_SET_CONTEXT_MGR_EXT _IOW('b', 13, struct flat_binder_object)

#define BR_OK _IO('r', 1)
#define BR_TRANSACTION _IOR('r', 2, struct binder_transaction_data)
#define BR_REPLY _IOR('r', 3, struct binder_transaction_data)
#define BR_ACQUIRE_RESULT _IOR('r', 4, int32_t)
#define BR_DEAD_REPLY _IO('r', 5)
#define BR_TRANSACTION_COMPLETE _IO('r', 6)
#define BR_INCREFS _IOR('r', 7, struct binder_ptr_cookie)
#define BR_ACQUIRE _IOR('r', 8, struct binder_ptr_cookie)
#define BR_RELEASE _IOR('r', 9, struct binder_ptr_cookie)
#define BR_DECREFS _IOR('r', 10, struct binder_ptr_cookie)
#define BR_NOOP _IO('r', 12)
#define BR_DEAD_BINDER _IOR('r', 15, binder_uintptr_t)
#define BR_CLEAR_DEATH_NOTIFICATION_DONE _IOR('r', 16, binder_uintptr_t)
#define BR_FAILED_REPLY _IO('r', 17)

#define BC_TRANSACTION _IOW('c', 0, struct binder_transaction_data)
#define BC_REPLY _IOW('c', 1, struct binder_transaction_data)
#define BC_INCREFS _IOW('c', 4, uint32_t)
#define BC_ACQUIRE _IOW('c', 5, uint32_t)
#define BC_RELEASE _IOW('c', 6, uint32_t)
#define BC_DECREFS _IOW('c', 7, uint32_t)
#define BC_INCREFS_DONE _IOW('c', 8, struct binder_ptr_cookie)
#define BC_ACQUIRE_DONE _IOW('c', 9, struct binder_ptr_cookie)
#define BC_ENTER_LOOPER _IO('c', 12)
#define BC_REGISTER_LOOPER _IO('c', 11)
#define BC_REQUEST_DEATH_NOTIFICATION _IOW('c', 14, struct binder_handle_cookie)
#define BC_CLEAR_DEATH_NOTIFICATION _IOW('c', 15, struct binder_handle_cookie)
#define BC_DEAD_BINDER_DONE _IOW('c', 16, binder_uintptr_t)

#ifndef BINDER_CURRENT_PROTOCOL_VERSION
#define BINDER_CURRENT_PROTOCOL_VERSION 8
#endif

// Compile-time ABI checks: these must match the kernel uapi for 64-bit
// binder (BINDER_IPC_32BIT undefined). If any fires, our struct layout is
// wrong and every transaction number below is suspect.
_Static_assert(sizeof(struct binder_write_read) == 48, "binder_write_read size");
_Static_assert(sizeof(struct binder_transaction_data) == 64, "binder_transaction_data size");
_Static_assert(sizeof(struct flat_binder_object) == 24, "flat_binder_object size");
_Static_assert(sizeof(struct binder_version) == 4, "binder_version size");
_Static_assert(sizeof(struct binder_ptr_cookie) == 16, "binder_ptr_cookie size");
_Static_assert(sizeof(struct binder_handle_cookie) == 16, "binder_handle_cookie size");

#define MMAP_SIZE (1024 * 1024)
#define CMD_READ_BUF (64 * 1024)
#define MAX_READ_POLL_MS 2000

static int g_fd = -1;
static uint8_t *g_mmap = NULL;
static uint8_t g_read_buf[256 * 1024];
static uint8_t g_write_buf[256 * 1024];

// One BINDER_WRITE_READ exchange. write_cmds are BC_* stream, read into buf.
static int bwr(int fd, const void *wbuf, size_t wlen, void *rbuf, size_t rlen,
               size_t *rconsumed, int block_ms) {
    struct binder_write_read bwr = {0};
    bwr.write_size = wlen;
    bwr.write_buffer = (binder_uintptr_t)wbuf;
    bwr.read_size = rlen;
    bwr.read_buffer = (binder_uintptr_t)rbuf;
    if (block_ms >= 0 && wlen == 0) {
        // read-only: use poll on the binder fd to get READY data
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int pr = poll(&pfd, 1, block_ms);
        if (pr == 0) return -ETIMEDOUT;
        if (pr < 0) return -errno;
    }
    int rc = ioctl(fd, BINDER_WRITE_READ, &bwr);
    if (rc < 0) return -errno;
    if (rconsumed) *rconsumed = (size_t)bwr.read_consumed;
    return (int)bwr.write_consumed;
}

// Read one driver command from the read buffer; returns size or negative errno.
static int read_one_full(uint32_t *cmd_out, ssize_t *consumed, int timeout_ms) {
    size_t rc = 0;
    int r = bwr(g_fd, NULL, 0, g_read_buf, sizeof(g_read_buf), &rc, timeout_ms);
    if (r < 0) return r;
    if (rc < 4) return -EAGAIN;
    memcpy(cmd_out, g_read_buf, 4);
    *consumed = (ssize_t)rc;
    return 0;
}

static int send_reply(uint32_t flags, const void *data, size_t dlen) {
    struct binder_transaction_data tr;
    memset(&tr, 0, sizeof(tr));
    tr.flags = flags;
    tr.data_size = dlen;
    tr.data.ptr.buffer = (binder_uintptr_t)data;
    memcpy(g_write_buf, &tr, sizeof(tr));
    if (dlen) memcpy(g_write_buf + sizeof(tr), data, dlen);
    size_t written = 0;
    return bwr(g_fd, g_write_buf, sizeof(tr) + dlen, NULL, 0, &written, -1);
}

static int respond_to_txn(struct binder_transaction_data *txn) {
    if (txn->data_size < 8) return -EINVAL;
    const uint8_t *d = (const uint8_t *)txn->data.ptr.buffer;
    uint32_t code = 0, value = 0;
    memcpy(&code, d, 4);
    memcpy(&value, d + 4, 4);
    uint32_t out_value = value + 1;
    uint8_t reply[8];
    memcpy(reply, &code, 4);
    memcpy(reply + 4, &out_value, 4);
    printf("BINDER13_TXN code=%u value=%u\n", code, value);
    fflush(stdout);
    return send_reply(0, reply, 8);
}

static int handle_driver_command(void) {
    uint32_t cmd = 0;
    ssize_t consumed = 0;
    int r = read_one_full(&cmd, &consumed, 5000);
    if (r < 0) {
        printf("BINDER13_READ_ERR errno=%d cmd=0x%x\n", -r, cmd);
        return r;
    }
    printf("BINDER13_DRV cmd=0x%x consumed=%zd\n", cmd, consumed);
    fflush(stdout);
    if (cmd == BR_NOOP || cmd == BR_OK || cmd == BR_TRANSACTION_COMPLETE) {
        return 0;
    }
    if (cmd == BR_TRANSACTION || cmd == BR_REPLY) {
        struct binder_transaction_data tr;
        if (consumed < (ssize_t)(4 + sizeof(tr))) return -EINVAL;
        memcpy(&tr, g_read_buf + 4, sizeof(tr));
        printf("BINDER13_TGThandle=%u code=%u flags=%u data_size=%zu offsets_size=%zu\n",
               tr.target.handle, tr.code, tr.flags,
               (size_t)tr.data_size, (size_t)tr.offsets_size);
        fflush(stdout);
        if (cmd == BR_REPLY) {
            const uint8_t *d = (const uint8_t *)tr.data.ptr.buffer;
            if (tr.data_size >= 8) {
                uint32_t code = 0, value = 0;
                memcpy(&code, d, 4);
                memcpy(&value, d + 4, 4);
                printf("BINDER13_REPLY code=%u value=%u\n", code, value);
            }
        } else {
            int rr = respond_to_txn(&tr);
            printf("BINDER13_REPLY_SENT rc=%d\n", rr);
        }
        fflush(stdout);
        return 0;
    }
    if (cmd == BR_INCREFS || cmd == BR_ACQUIRE || cmd == BR_RELEASE || cmd == BR_DECREFS) {
        struct binder_ptr_cookie pc;
        if (consumed < (ssize_t)(4 + sizeof(pc))) return -EINVAL;
        memcpy(&pc, g_read_buf + 4, sizeof(pc));
        uint32_t done_cmd = (cmd == BR_INCREFS)  ? BC_INCREFS_DONE
                          : (cmd == BR_ACQUIRE) ? BC_ACQUIRE_DONE : 0;
        if (done_cmd) {
            memcpy(g_write_buf, &done_cmd, 4);
            memcpy(g_write_buf + 4, &pc, sizeof(pc));
            size_t w = 0;
            int rr = bwr(g_fd, g_write_buf, 4 + sizeof(pc), NULL, 0, &w, -1);
            printf("BINDER13_REF_ACK cmd=0x%x rc=%d\n", done_cmd, rr);
        } else {
            printf("BINDER13_REF cmd=0x%x ptr=0x%lx cookie=0x%lx (no ack for release/decrefs)\n",
                   cmd, (unsigned long)pc.ptr, (unsigned long)pc.cookie);
        }
        fflush(stdout);
        return 0;
    }
    if (cmd == BR_DEAD_BINDER) {
        binder_uintptr_t cookie = 0;
        if (consumed >= (ssize_t)(4 + sizeof(cookie)))
            memcpy(&cookie, g_read_buf + 4, sizeof(cookie));
        printf("BINDER13_DEATH cookie=0x%lx\n", (unsigned long)cookie);
        fflush(stdout);
        // ack death receipt so driver can free the notification entry
        if (cookie) {
            uint32_t c = BC_DEAD_BINDER_DONE;
            memcpy(g_write_buf, &c, 4);
            memcpy(g_write_buf + 4, &cookie, sizeof(cookie));
            size_t w = 0;
            bwr(g_fd, g_write_buf, 4 + sizeof(cookie), NULL, 0, &w, -1);
        }
        return 1; // death observed
    }
    if (cmd == BR_FAILED_REPLY || cmd == BR_DEAD_REPLY) {
        printf("BINDER13_FAILED_REPLY cmd=0x%x\n", cmd);
        return 0;
    }
    printf("BINDER13_UNKNOWN_CMD cmd=0x%x consumed=%zd\n", cmd, consumed);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--consts") == 0) {
        printf("BINDER13_ABI WRITE_READ=0x%lx VERSION=0x%lx SETCTX=0x%lx "
               "SETCTX_EXT=0x%lx TRANSACTION=0x%lx REPLY=0x%lx BR_DEAD_BINDER=0x%lx\n",
               (unsigned long)BINDER_WRITE_READ, (unsigned long)BINDER_VERSION,
               (unsigned long)BINDER_SET_CONTEXT_MGR,
               (unsigned long)BINDER_SET_CONTEXT_MGR_EXT,
               (unsigned long)BC_TRANSACTION, (unsigned long)BR_REPLY,
               (unsigned long)BR_DEAD_BINDER);
        printf("BINDER13_ABI_SIZES wwr=%zu txn=%zu fbo=%zu ver=%zu\n",
               sizeof(struct binder_write_read), sizeof(struct binder_transaction_data),
               sizeof(struct flat_binder_object), sizeof(struct binder_version));
        return 0;
    }
    const char *path = (argc > 1) ? argv[1] : "/dev/binder";
    const char *mode = (argc > 2) ? argv[2] : "open-only";
    int full_mode = strcmp(mode, "full") == 0;

    printf("BINDER13_OPEN path=%s mode=%s\n", path, mode);
    fflush(stdout);
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        printf("BINDER13_OPEN_FAIL errno=%d\n", errno);
        fflush(stdout);
        return 3;
    }
    printf("BINDER13_OPEN_OK fd=%d\n", fd);
    fflush(stdout);
    g_fd = fd;

    // VERSION
    struct binder_version ver = { .protocol_version = BINDER_CURRENT_PROTOCOL_VERSION };
    int vr = ioctl(fd, BINDER_VERSION, &ver);
    if (vr < 0) {
        printf("BINDER13_VERSION_FAIL errno=%d ioctl=0x%lx\n", errno, (unsigned long)BINDER_VERSION);
        fflush(stdout);
        return 4;
    }
    printf("BINDER13_VERSION protocol=%d\n", ver.protocol_version);
    fflush(stdout);
    if (ver.protocol_version != BINDER_CURRENT_PROTOCOL_VERSION) {
        printf("BINDER13_VERSION_MISMATCH\n");
        return 5;
    }

    // mmap (binder requires mmap of the fd; driver allocates on first txn)
    void *mm = mmap(NULL, MMAP_SIZE, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mm == MAP_FAILED) {
        printf("BINDER13_MMAP_FAIL errno=%d\n", errno);
        fflush(stdout);
        return 6;
    }
    g_mmap = (uint8_t *)mm;
    printf("BINDER13_MMAP_OK\n");
    fflush(stdout);

    if (!full_mode) {
        // Client mode: transact to handle 0 (context manager) as if we were
        // a normal service client. Reply is whatever the context manager
        // returns (in the full server step this is ourselves).
        printf("BINDER13_CLIENT_MODE\n");
        // send one simple transaction to handle 0, code 7, value 41
        uint8_t payload[8];
        uint32_t code = 7, value = 41;
        memcpy(payload, &code, 4);
        memcpy(payload + 4, &value, 4);
        struct binder_transaction_data tr;
        memset(&tr, 0, sizeof(tr));
        tr.target.handle = 0;
        tr.code = code;
        tr.data_size = 8;
        tr.data.ptr.buffer = (binder_uintptr_t)payload;
        uint32_t bc = BC_TRANSACTION; memcpy(g_write_buf, &bc, 4);
        memcpy(g_write_buf + 4, &tr, sizeof(tr));
        size_t rc = 0;
        int wr = bwr(fd, g_write_buf, 4 + sizeof(tr), g_read_buf, sizeof(g_read_buf), &rc, MAX_READ_POLL_MS);
        printf("BINDER13_CLIENT_TXN wr=%d rc=%zu\n", wr, rc);
        fflush(stdout);
        if (wr >= 0 && rc >= 4) {
            uint32_t c = 0; memcpy(&c, g_read_buf, 4);
            printf("BINDER13_CLIENT_DRVRESP cmd=0x%x\n", c);
            if (c == BR_REPLY) {
                struct binder_transaction_data rt;
                memcpy(&rt, g_read_buf + 4, sizeof(rt));
                const uint8_t *d = (const uint8_t *)rt.data.ptr.buffer;
                if (rt.data_size >= 8) {
                    uint32_t rc_code = 0, rv = 0;
                    memcpy(&rc_code, d, 4); memcpy(&rv, d + 4, 4);
                    printf("BINDER13_CLIENT_REPLY code=%u value=%u\n", rc_code, rv);
                }
            }
        }
        fflush(stdout);
        printf("BINDER13_DONE_OPEN_ONLY\n");
        return 0;
    }

    // ---- full mode: become context manager, enter looper, serve ----
    struct flat_binder_object fbo;
    memset(&fbo, 0, sizeof(fbo));
    fbo.hdr.type = BINDER_TYPE_BINDER;
    fbo.flags = FLAT_BINDER_FLAG_ACCEPTS_FDS;
    fbo.binder = (binder_uintptr_t)(uintptr_t)g_mmap;
    fbo.cookie = 0xB13DULL;
    int cr = ioctl(fd, BINDER_SET_CONTEXT_MGR_EXT, &fbo);
    if (cr < 0) {
        printf("BINDER13_SETCTX_FAIL errno=%d ioctl=0x%lx\n", errno,
               (unsigned long)BINDER_SET_CONTEXT_MGR_EXT);
        fflush(stdout);
        // Fallback: many kernels also accept the legacy one; try it once
        // and record the outcome, but the extended call failing with
        // EBUSY/ENOSPC/ENOSYS means another manager already owns it.
        int32_t one = 1;
        int cr2 = ioctl(fd, BINDER_SET_CONTEXT_MGR, &one);
        printf("BINDER13_SETCTX_LEGACY errno=%d rc=%d\n", errno, cr2);
        fflush(stdout);
        if (cr2 < 0) return 7;
    } else {
        printf("BINDER13_SETCTX_OK\n");
    }
    fflush(stdout);

    // enter looper
    uint32_t enter = BC_ENTER_LOOPER;
    memcpy(g_write_buf, &enter, 4);
    size_t wrc = 0;
    int wr2 = bwr(fd, g_write_buf, 4, NULL, 0, &wrc, -1);
    printf("BINDER13_ENTER_LOOPER rc=%d\n", wr2);
    fflush(stdout);

    // Request death notification on handle 0 (ourselves) is not meaningful;
    // instead set up a *second* fd acting as client that will request death
    // on us. Simpler: we fork; child opens the same device, requests death
    // on handle 0, parent then exits -> child sees BR_DEAD_BINDER.
    // To keep the probe single-binary and fork-safe under QEMU, do the
    // parent-serves / child-client sequence in-process:
    pid_t pid = fork();
    if (pid == 0) {
        // child: client + death watcher
        close(g_fd);
        int cfd = open(path, O_RDWR | O_CLOEXEC);
        if (cfd < 0) {
            printf("BINDER13_CHILD_OPEN_FAIL errno=%d\n", errno);
            fflush(stdout);
            _exit(10);
        }
        void *cmm = mmap(NULL, MMAP_SIZE, PROT_READ, MAP_PRIVATE, cfd, 0);
        if (cmm == MAP_FAILED) {
            printf("BINDER13_CHILD_MMAP_FAIL errno=%d\n", errno);
            _exit(11);
        }
        struct binder_version cv = { .protocol_version = BINDER_CURRENT_PROTOCOL_VERSION };
        if (ioctl(cfd, BINDER_VERSION, &cv) < 0) {
            printf("BINDER13_CHILD_VERSION_FAIL errno=%d\n", errno);
            _exit(12);
        }
        printf("BINDER13_CHILD_OK pid=%d\n", (int)getpid());
        fflush(stdout);
        // request death notification on handle 0, cookie 0xDEAD
        struct binder_handle_cookie hc = { .handle = 0, .cookie = 0xDEAD001ULL };
        uint8_t wbuf[256];
        uint32_t c1 = BC_REQUEST_DEATH_NOTIFICATION;
        memcpy(wbuf, &c1, 4);
        memcpy(wbuf + 4, &hc, sizeof(hc));
        size_t rc2 = 0;
        int r1 = bwr(cfd, wbuf, 4 + sizeof(hc), NULL, 0, &rc2, -1);
        printf("BINDER13_CHILD_DEATH_REQ rc=%d\n", r1);
        fflush(stdout);
        // transaction code 7 value 41 to handle 0
        uint8_t payload[8];
        uint32_t code = 7, value = 41;
        memcpy(payload, &code, 4);
        memcpy(payload + 4, &value, 4);
        struct binder_transaction_data tr;
        memset(&tr, 0, sizeof(tr));
        tr.target.handle = 0;
        tr.code = code;
        tr.data_size = 8;
        tr.data.ptr.buffer = (binder_uintptr_t)payload;
        uint8_t wbuf2[512];
        uint32_t c2 = BC_TRANSACTION;
        memcpy(wbuf2, &c2, 4);
        memcpy(wbuf2 + 4, &tr, sizeof(tr));
        uint8_t rbuf[65536];
        size_t rc3 = 0;
        int r2 = bwr(cfd, wbuf2, 4 + sizeof(tr), rbuf, sizeof(rbuf), &rc3, MAX_READ_POLL_MS);
        printf("BINDER13_CHILD_TXN wr=%d rc=%zu\n", r2, rc3);
        fflush(stdout);
        if (r2 >= 0 && rc3 >= 4) {
            uint32_t cmd = 0; memcpy(&cmd, rbuf, 4);
            printf("BINDER13_CHILD_DRVRESP cmd=0x%x\n", cmd);
            if (cmd == BR_REPLY) {
                struct binder_transaction_data rt;
                memcpy(&rt, rbuf + 4, sizeof(rt));
                const uint8_t *d = (const uint8_t *)rt.data.ptr.buffer;
                if (rt.data_size >= 8) {
                    uint32_t rc_code = 0, rv = 0;
                    memcpy(&rc_code, d, 4); memcpy(&rv, d + 4, 4);
                    printf("BINDER13_CHILD_REPLY code=%u value=%u\n", rc_code, rv);
                }
            }
            if (cmd == BR_DEAD_REPLY) printf("BINDER13_CHILD_DEAD_REPLY\n");
            if (cmd == BR_FAILED_REPLY) printf("BINDER13_CHILD_FAILED_REPLY\n");
        }
        // now wait for death of parent (its binder node)
        for (int i = 0; i < 10; i++) {
            struct pollfd pfd = { .fd = cfd, .events = POLLIN };
            if (poll(&pfd, 1, 1000) <= 0) continue;
            uint8_t rb[4096];
            size_t rcc = 0;
            int rr = bwr(cfd, NULL, 0, rb, sizeof(rb), &rcc, 200);
            if (rr < 0) continue;
            if (rcc >= 4) {
                uint32_t cmd = 0; memcpy(&cmd, rb, 4);
                if (cmd == BR_DEAD_BINDER) {
                    binder_uintptr_t cookie = 0;
                    if (rcc >= 12) memcpy(&cookie, rb + 4, sizeof(cookie));
                    printf("BINDER13_CHILD_DEATH_NOTIFIED cookie=0x%lx\n",
                           (unsigned long)cookie);
                    fflush(stdout);
                    _exit(0);
                }
                printf("BINDER13_CHILD_WAIT cmd=0x%x\n", cmd);
                fflush(stdout);
            }
        }
        printf("BINDER13_CHILD_DEATH_TIMEOUT\n");
        fflush(stdout);
        _exit(13);
    }
    // parent: serve until we have handled at least one transaction, then die
    printf("BINDER13_PARENT_SERVING pid=%d child=%d\n", (int)getpid(), (int)pid);
    fflush(stdout);
    int handled = 0;
    for (int i = 0; i < 6 && handled < 1; i++) {
        int hr = handle_driver_command();
        if (hr > 0) { handled = 99; break; }
        if (hr == 0) {
            // count successful BINDER13_TXN echoes by scanning marker
            handled = 1; // one command processed counts; the loop exits after
        }
    }
    printf("BINDER13_PARENT_EXITING\n");
    fflush(stdout);
    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        printf("BINDER13_CHILD_EXIT code=%d\n", WEXITSTATUS(status));
    } else {
        printf("BINDER13_CHILD_SIGNAL sig=%d\n", WTERMSIG(status));
    }
    printf("BINDER13_DONE_FULL\n");
    return 0;
}

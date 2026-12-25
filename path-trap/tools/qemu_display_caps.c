/* Debian/QEMU, composer only. The host supplies a 32-byte display descriptor.
 * Never acknowledge a present, a fence, or multi-layer support here. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

struct display_caps {
    uint32_t version, flags, width, height;
    uint64_t bytes, reserved;
};
_Static_assert(sizeof(struct display_caps) == 32, "HWC capability ABI");

static struct stat device;
static int available;

__attribute__((constructor)) static void init_display(void) {
    unsetenv("LD_PRELOAD");
    available = !stat("/dev/twoyi-display", &device) && S_ISREG(device.st_mode);
}

/* ARM64 Bionic passes the ioctl argument in x2. Preserve that register even
 * for unrelated requests that take an integer or no third argument. */
int display_ioctl(int fd, unsigned op, uintptr_t arg) __asm__("ioctl");
int display_ioctl(int fd, unsigned op, uintptr_t arg) {
    struct stat st;
    if (!available || (op & 0xff00) != 0x4c00 || fstat(fd, &st) ||
        st.st_dev != device.st_dev || st.st_ino != device.st_ino)
        return syscall(SYS_ioctl, fd, op, arg);
    if (op == 0x80204c44) {
        const unsigned char *p = (const unsigned char *)arg;
        char hex[129];
        for (size_t i = 0; i < 64; ++i) snprintf(hex + i * 2, 3, "%02x", p[i]);
        hex[128] = '\0';
        dprintf(2, "display13: init ioctl=0x%x arg=0x%lx bytes=%s\n", op,
                (unsigned long)arg, hex);
        return 0;
    }
    if (op != 0x80204c40) {
        dprintf(2, "display13: unsupported ioctl=0x%x\n", op);
        errno = ENOTSUP;
        return -1;
    }
    ssize_t n = pread(fd, (void *)arg, sizeof(struct display_caps), 0);
    if (n < 0) return -1;
    if (n != sizeof(struct display_caps)) {
        errno = EIO;
        return -1;
    }
    dprintf(2, "display13: caps ioctl=0x%x bytes=%zd\n", op, n);
    return 0;
}

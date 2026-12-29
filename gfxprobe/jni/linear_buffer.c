#include "../guest/frame_protocol.h"
#include <android/hardware_buffer.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

// AHB handles are opaque, potentially multi-FD and vendor-specific. Only enable
// this direct path if a unique dma-buf aliases the linear NDK lock view at
// offset zero, including both ends of every row. Never write candidate FDs.
static uint32_t cookie(unsigned slot, unsigned row) {
    return 0xacf50000u ^ (slot << 15) ^ row;
}

static bool matches(int fd, const BufferInfo *info) {
    size_t size = info->stride * info->height * sizeof(uint32_t);
    struct stat st;
    if (fstat(fd, &st) || st.st_size < (off_t)size) return false;
    const uint32_t *map = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) return false;
    struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ};
    bool ok = ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync) == 0;
    if (ok) {
        for (unsigned y = 0; y < info->height; ++y) {
            const uint32_t *row = map + y * info->stride;
            if (row[0] != cookie(info->slot, y) || (info->width>1 && row[info->width-1] != ~row[0])) {
                ok = false;
                break;
            }
        }
        sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
        if (ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync)) ok = false;
    }
    munmap((void *)map, size);
    return ok;
}

int export_linear_buffer(AHardwareBuffer *buffer, BufferInfo *info) {
    void *bits = NULL;
    int32_t bpp, pitch;
    if (AHardwareBuffer_lockAndGetInfo(buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
                                       -1, NULL, &bits, &bpp, &pitch)) return -1;
    bool linear = bits && bpp == 4 && pitch >= (int32_t)info->width * 4 && pitch <= 65536 && !(pitch % 4);
    if (linear) {
        info->stride = pitch / 4;
        for (unsigned y = 0; y < info->height; ++y) {
            uint32_t *row = (uint32_t *)bits + y * info->stride;
            row[0] = cookie(info->slot, y);
            if (info->width>1) row[info->width-1] = ~row[0];
        }
    }
    if (AHardwareBuffer_unlock(buffer, NULL) || !linear) return -1;
    int pair[2], fds[16];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return -1;
    char opaque[4096];
    int count = -1;
    if (AHardwareBuffer_sendHandleToUnixSocket(buffer, pair[0]) == 0)
        count = receive_rights(pair[1], opaque, sizeof(opaque), 0, fds, 16);
    close(pair[0]); close(pair[1]);
    int result = -1;
    bool ambiguous = false;
    for (int i = 0; i < count; ++i) {
        if (matches(fds[i], info)) {
            if (result < 0) { result = fds[i]; continue; }
            ambiguous = true;
        }
        close(fds[i]);
    }
    if (ambiguous) { close(result); return -1; }
    return result;
}

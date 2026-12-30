// Android gralloc0 adapter for a bounded pool loaned by the display host.
// An exported window keeps its host loan until all remote copies close.
#define _GNU_SOURCE
#include <hardware/gralloc.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/dma-buf.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "window_handle.h"

static int decode(buffer_handle_t h, ClientHandle *out) {
    if (!unpack_graphic_handle(h,out)) return -EINVAL;
    BufferInfo b = out->info;
    struct stat st;
#ifdef AC_OFFLINE_SHM
    if (b.slot == UINT32_MAX && b.width <= 64 && b.width && b.height <= 64 && b.height && b.stride == b.width &&
        b.format == FORMAT_RGBA8888 && !fstat(out->fd, &st) && st.st_size == (off_t)b.width*b.height*4) return 0;
#endif
    bool base = b.slot < SLOT_COUNT;
#ifdef AC_LOCAL_WINDOW
    if (bitmap_slot(b.slot))
        return bitmap_size(b.width,b.height) && window_format(b.format) && b.stride >= b.width &&
            b.stride <= 16384 && !fstat(out->fd,&st) &&
            st.st_size >= (off_t)b.stride*b.height*4 ? 0 : -EINVAL;
    if (b.slot == PANEL_SLOT && panel_size(b.width,b.height) && b.stride == b.width &&
        window_format(b.format) && !fstat(out->fd,&st) && st.st_size == (off_t)b.width*b.height*4) return 0;
    if (window_slot(b.slot)) base = true;
    else if (!base) return -EINVAL;
#else
    if (b.slot >= POOL_SIZE) return -EINVAL;
#endif
    if ((window_slot(b.slot) ? !panel_size(b.width,b.height) :
        (b.width != (base ? WIDTH : OVERLAY_W) || b.height != (base ? HEIGHT : OVERLAY_H))) ||
        (window_slot(b.slot) ? !window_format(b.format) : b.format != FORMAT_RGBA8888) ||
        b.stride < b.width || b.stride > 16384 || fstat(out->fd, &st) ||
        st.st_size < (off_t)b.stride * b.height * 4) return -EINVAL;
    return 0;
}

static int check(const gralloc_module_t *m, buffer_handle_t h) {
    (void)m;
    ClientHandle b;
    return decode(h, &b);
}

static int transport(const gralloc_module_t *m, buffer_handle_t h, uint32_t *fds, uint32_t *ints) {
    if (!fds || !ints || check(m, h)) return -EINVAL;
    *fds = h->numFds; *ints = 5;
    return 0;
}

static int validate(const gralloc_module_t *m, buffer_handle_t h, uint32_t w, uint32_t height,
                    int32_t format, int usage, uint32_t stride) {
    (void)m;
    ClientHandle b;
    if (decode(h, &b) || (usage & GRALLOC_USAGE_PROTECTED) || w != b.info.width ||
        height != b.info.height || (unsigned)format != b.info.format || stride != b.info.stride) return -EINVAL;
    return 0;
}

// Process-local mappings never travel in the native handle.
typedef struct Mapping {
    buffer_handle_t handle;
    void *address;
    size_t size;
    unsigned slot;
    uint64_t access;
    struct Mapping *next;
} Mapping;
static Mapping *maps;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

static bool offline(void) {
#ifdef AC_OFFLINE_SHM
    return true;
#elif defined(AC_FRAME_ALLOCATOR)
    // Only the standalone fixture may opt into the explicit QEMU memfd peer.
    return getenv("AC_MEMFD_PEER") != NULL;
#else
    return false;
#endif
}

static int sync_buffer(int fd, unsigned slot, uint64_t flags) {
    if (offline() && !window_slot(slot) && !bitmap_slot(slot)) return 0;
    struct dma_buf_sync sync = {.flags = flags};
    return TEMP_FAILURE_RETRY(ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync)) ? -errno : 0;
}

static int lock_buffer(const gralloc_module_t *m, buffer_handle_t h, int usage,
                       int x, int y, int w, int height, void **out) {
    (void)m;
    ClientHandle b;
    int decoded=decode(h,&b);
    // BufferItem's empty crop means the complete image, including the
    // ImageReader used to inspect rotation screenshots.
    if (!decoded && !x && !y && !w && !height) { w=b.info.width; height=b.info.height; }
    if (!out || decoded || x < 0 || y < 0 || w <= 0 || height <= 0 ||
        x > (int)b.info.width - w || y > (int)b.info.height - height) {
        fprintf(stderr,"Container gralloc: lock rejected usage=%#x rect=%d,%d %dx%d\n",usage,x,y,w,height);
        return -EINVAL;
    }
    int prot = 0;
    uint64_t access = 0;
    if (usage & GRALLOC_USAGE_SW_READ_MASK) { prot |= PROT_READ; access |= DMA_BUF_SYNC_READ; }
    if (usage & GRALLOC_USAGE_SW_WRITE_MASK) { prot |= PROT_WRITE; access |= DMA_BUF_SYNC_WRITE; }
    if (!access || (usage & GRALLOC_USAGE_PROTECTED)) return -EINVAL;
    Mapping *map = calloc(1, sizeof(*map));
    if (!map) return -ENOMEM;
    map->handle = h;
    map->slot = b.info.slot;
    map->size = b.info.stride * b.info.height * 4;
    map->access = access;
    map->address = mmap(NULL, map->size, prot, MAP_SHARED, b.fd, 0);
    if (map->address == MAP_FAILED) { int rc = -errno; free(map); return rc; }
    int rc = sync_buffer(b.fd, b.info.slot, DMA_BUF_SYNC_START | access);
    if (rc) {
        fprintf(stderr,"Container gralloc: sync lock slot=%u usage=%#x error=%d\n",b.info.slot,usage,rc);
        munmap(map->address, map->size); free(map); return rc;
    }
    pthread_mutex_lock(&mutex);
    map->next = maps;
    maps = map;
    *out = map->address;
    pthread_mutex_unlock(&mutex);
    return 0;
}

static int unlock_buffer(const gralloc_module_t *m, buffer_handle_t h) {
    (void)m;
    pthread_mutex_lock(&mutex);
    Mapping **p = &maps;
    while (*p && (*p)->handle != h) p = &(*p)->next;
    Mapping *map = *p;
    if (map) *p = map->next;
    pthread_mutex_unlock(&mutex);
    if (!map) return -EINVAL;
    int rc = sync_buffer(h->data[0], map->slot, DMA_BUF_SYNC_END | map->access);
    munmap(map->address, map->size);
    free(map);
    return rc;
}

#ifdef AC_OFFLINE_SHM
static int private_buffer(bool panel, int w, int height, int format, buffer_handle_t *out, int *stride) {
    int fd = memfd_create(panel ? "sf-panel" : "re-private", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return -errno;
    ClientHandle *h = malloc(sizeof(*h));
    if (!h || ftruncate(fd, w*height*4) ||
        (panel && fcntl(fd,F_ADD_SEALS,F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL))) {
        close(fd); free(h); return -ENOMEM;
    }
    *h = (ClientHandle){sizeof(native_handle_t), 1, 5, fd, {panel ? PANEL_SLOT : UINT32_MAX, w, height, w, format}};
    *out = (buffer_handle_t)h;
    *stride = w;
    return 0;
}
#endif

static int allocate(alloc_device_t *dev, int w, int height, int format, int usage,
                    buffer_handle_t *out, int *stride) {
    (void)dev;
    bool supported_format = format == FORMAT_RGBA8888;
#ifdef AC_OFFLINE_SHM
#ifdef AC_LOCAL_WINDOW
    bool gpu = (usage & GRALLOC_USAGE_HW_RENDER) && !(usage & GRALLOC_USAGE_HW_FB);
    bool bitmap = (usage & GRALLOC_USAGE_HW_TEXTURE) &&
        !(usage & (GRALLOC_USAGE_SW_WRITE_MASK | GRALLOC_USAGE_HW_RENDER |
                   GRALLOC_USAGE_HW_COMPOSER | GRALLOC_USAGE_HW_FB));
    // BLAST may preallocate with consumer-only usage (HW_COMPOSER|HW_TEXTURE)
    // before EGL attaches and adds HW_RENDER. These are still producer windows.
    bool window = (gpu || (usage & (GRALLOC_USAGE_SW_WRITE_MASK | GRALLOC_USAGE_HW_COMPOSER))) &&
                  !(usage & GRALLOC_USAGE_HW_FB);
    if (window || bitmap) supported_format = window_format(format);
    bool panel = window && (w != WIDTH || height != HEIGHT) && panel_size(w,height);
#else
    bool panel = false;
    bool gpu = false;
    bool bitmap = false;
#endif
    // RenderEngine placeholder and small scene inputs are private allocations.
    // Never consume (or impersonate) a presentable slot for it.
    if (!gpu && !bitmap && (panel || (w > 0 && w <= 64 && height > 0 && height <= 64)) && supported_format && out && stride &&
        !(usage & GRALLOC_USAGE_PROTECTED)) {
        return private_buffer(panel,w,height,format,out,stride);
    }
#endif
    bool supported = w == WIDTH && height == HEIGHT;
#ifdef AC_LOCAL_WINDOW
    supported |= gpu && panel_size(w,height);
    supported |= bitmap && bitmap_size(w,height);
#endif
#ifdef AC_FRAME_ALLOCATOR
    supported |= w == OVERLAY_W && height == OVERLAY_H;
#endif
    if (!supported || !supported_format ||
        (usage & GRALLOC_USAGE_PROTECTED) || !out || !stride) return -EINVAL;
    const char *s = getenv("AC_ALLOCATOR_FD");
    if (!s || !*s) return -ENODEV;
    char *end;
    long fd = strtol(s, &end, 10);
    if (*end || fd < 0 || fd > INT_MAX) return -EINVAL;
    Packet p;
    int expected = 1;
    int fds[MAX_FDS];
#ifdef AC_LOCAL_WINDOW
    // Consumer framebuffer targets and producer windows may have identical
    // dimensions. A CPU-locked window needs a real, coherent sampled dma-buf.
    Packet request = {.type = bitmap ? ALLOC_BITMAP : window ? ALLOC_WINDOW : ALLOC_TARGET,
        .info={.width=w,.height=height,.format=format},.action=gpu};
    static pthread_mutex_t loans = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&loans);
    int count = send_packet((int)fd, &request, NULL, 0) ? receive_packet((int)fd, &p, fds) : -1;
    pthread_mutex_unlock(&loans);
    // All direct slots may still be held by live windows. Only software
    // producers may fall back to a private size-sealed buffer.
    if (window && !bitmap && !gpu && !count && p.type == ALLOC_PANEL) return private_buffer(true,w,height,format,out,stride);
    if (window || bitmap) expected = 2;
    unsigned type = window || bitmap ? BUFFER : SHARED_MEMORY;
    if (count == expected && (bitmap ? !bitmap_slot(p.info.slot) :
            window ? !window_slot(p.info.slot) : p.info.slot >= SLOT_COUNT)) {
        for (int i = 0; i < count; ++i) close(fds[i]);
        return -EINVAL;
    }
#else
    int count = receive_packet((int)fd, &p, fds);
    unsigned type = offline() ? SHARED_MEMORY : BUFFER;
#endif
    if (count != expected || p.type != type || p.info.format != (unsigned)format || p.info.width != (unsigned)w ||
        p.info.height != (unsigned)height) {
        for (int i = 0; i < count; ++i) close(fds[i]);
        return -ENOMEM;
    }
    native_handle_t *h = malloc(sizeof(*h) + count*sizeof(int) + sizeof(p.info));
    if (h) {
        h->version = sizeof(*h);
        h->numFds = count;
        h->numInts = 5;
        memcpy(h->data, fds, count*sizeof(int));
        memcpy(h->data + count, &p.info, sizeof(p.info));
    }
    if (!h || check(NULL, h)) {
        int error = h ? -EINVAL : -ENOMEM;
        for (int i = 0; i < count; ++i) close(fds[i]);
        free(h);
        return error;
    }
    *out = h;
    *stride = p.info.stride;
    return 0;
}

static int release(alloc_device_t *dev, buffer_handle_t h) {
    (void)dev;
    if (!h) return -EINVAL;
    int rc = 0;
    for (int i = 0; i < h->numFds; ++i) if (close(h->data[i])) rc = -errno;
    free((void *)h);
    return rc;
}
static int close_device(hw_device_t *dev) { free(dev); return 0; }
static int open_device(const hw_module_t *m, const char *id, hw_device_t **out) {
    if (!id || strcmp(id, GRALLOC_HARDWARE_GPU0) || !out) return -EINVAL;
    alloc_device_t *dev = calloc(1, sizeof(*dev));
    if (!dev) return -ENOMEM;
    dev->common = (hw_device_t){.tag = HARDWARE_DEVICE_TAG, .module = (hw_module_t *)m,
        .version = GRALLOC_DEVICE_API_VERSION_0_1, .close = close_device};
    dev->alloc = allocate;
    dev->free = release;
    *out = &dev->common;
    return 0;
}
static hw_module_methods_t methods = {.open = open_device};
#ifdef AC_STATIC_GRALLOC
#define GRALLOC_SYMBOL ac_gralloc
#else
#define GRALLOC_SYMBOL HAL_MODULE_INFO_SYM
#endif
__attribute__((visibility("default"))) gralloc_module_t GRALLOC_SYMBOL = {
    .common = {.tag = HARDWARE_MODULE_TAG, .module_api_version = GRALLOC_MODULE_API_VERSION_0_2,
        .hal_api_version = HARDWARE_HAL_API_VERSION, .id = GRALLOC_HARDWARE_MODULE_ID,
        .name = "AndroidContainer linear pool", .author = "AndroidContainer", .methods = &methods},
    .registerBuffer = check, .unregisterBuffer = check, .lock = lock_buffer, .unlock = unlock_buffer,
    .getTransportSize = transport, .validateBufferSize = validate,
};

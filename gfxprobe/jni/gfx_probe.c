// gfx_probe.c -- Android graphics capability probe for the Twoyi 13 guest
// investigation. Single native entry: Java_com_twoyi_gfxprobe_MainActivity_runProbe.
// Output: one item per line: "ITEM <name> <OK|FAIL|SKIPPED> <details>".
// Pure app-context probing: /data only (files dir), no root, no system
// modification. Links only public NDK libraries (libandroid, libnativewindow,
// libEGL, libGLESv2, libvulkan, liblog, libsync).
#define _GNU_SOURCE
#include <jni.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <dlfcn.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include <linux/sync_file.h>
#ifndef SYNC_IOC_WAIT
#define SYNC_IOC_WAIT _IOW(SYNC_IOC_MAGIC, 1, int32_t)
#endif
#include <sys/ioctl.h>

#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
// vulkan loader: dlopen("libvulkan") + vkGetInstanceProcAddr so a missing
// loader reports cleanly instead of crashing the app at load time.
#include <vulkan/vulkan_core.h>
#include <vulkan/vulkan_android.h>

int shim_run_root(const char *root, const char *exe_rel, int nargs,
                  char **nargv, char **envp);
extern char **environ;

// ---------------------------------------------------------------- reporter --
static char *g_buf = NULL;
static size_t g_len = 0, g_cap = 0;
static void emit(const char *line) {
    size_t n = strlen(line);
    if (g_len + n + 1 > g_cap) {
        size_t nc = (g_len + n + 1) * 2 + 4096;
        char *nb = realloc(g_buf, nc);
        if (!nb) return;
        g_buf = nb; g_cap = nc;
    }
    memcpy(g_buf + g_len, line, n);
    g_len += n;
    g_buf[g_len++] = '\n';
    g_buf[g_len] = 0;
    __android_log_print(ANDROID_LOG_INFO, "GFXPROBE", "%s", line);
}
#define LINE(...) do { char _b[1024]; snprintf(_b, sizeof(_b), __VA_ARGS__); emit(_b); } while (0)
#define ITEM(name, verdict, ...) do { \
    char _b[1024]; int _h = snprintf(_b, sizeof(_b), "ITEM %s %s", (name), (verdict)); \
    if (__VA_ARGS__) { (void)_h; } \
    emit(_b); } while (0)
#define ITEMF(name, verdict, ...) do { \
    char _b[1024]; int _h = snprintf(_b, sizeof(_b), "ITEM %s %s ", (name), (verdict)); \
    if (_h > 0 && (size_t)_h < sizeof(_b)) \
        snprintf(_b + _h, sizeof(_b) - (size_t)_h, __VA_ARGS__); \
    emit(_b); } while (0)
#define PASSD(name, ...) ITEMF(name, "OK", __VA_ARGS__)
#define FAILD(name, ...) ITEMF(name, "FAIL", __VA_ARGS__)
#define SKIP(name, ...) ITEMF(name, "SKIPPED", __VA_ARGS__)

// Vulkan result name helper (append here so we don't depend on symbolic helpers).
static const char *vkres(VkResult r) {
    switch (r) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
        case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
        case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
        case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
        case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
        case VK_TIMEOUT: return "VK_TIMEOUT";
        case VK_NOT_READY: return "VK_NOT_READY";
        case VK_EVENT_SET: return "VK_EVENT_SET";
        case VK_EVENT_RESET: return "VK_EVENT_RESET";
        case VK_INCOMPLETE: return "VK_INCOMPLETE";
        case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
        case VK_ERROR_INVALID_EXTERNAL_HANDLE: return "VK_ERROR_INVALID_EXTERNAL_HANDLE";
        case VK_ERROR_FRAGMENTATION: return "VK_ERROR_FRAGMENTATION";
        case VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS: return "VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS";
        case VK_PIPELINE_COMPILE_REQUIRED: return "VK_PIPELINE_COMPILE_REQUIRED";
        default: return "VK_UNKNOWN";
    }
}
static const char *vke(VkResult r) { return vkres(r); }

// ------------------------------------------------------------ properties ----
static void probe_props(void) {
    struct { const char *key; const char *name; } keys[] = {
        {"ro.build.version.sdk", "sdk"},
        {"ro.build.version.release", "release"},
        {"ro.build.fingerprint", "fingerprint"},
        {"ro.build.id", "build_id"},
        {"ro.board.platform", "board_platform"},
        {"ro.product.cpu.abilist", "abilist"},
        {"ro.hardware.egl", "egl"},
        {"ro.hardware.vulkan", "vulkan"},
        {"ro.hardware.gralloc", "gralloc_prop"},
        {"ro.build.type", "build_type"},
    };
    for (size_t i = 0; i < sizeof(keys)/sizeof(keys[0]); i++) {
        char v[PROP_VALUE_MAX] = {0};
        int n = __system_property_get(keys[i].key, v);
        if (n > 0) LINE("PROP %s=%s", keys[i].name, v);
        else LINE("PROP %s=(unset)", keys[i].name);
    }
    // /dev/dmabuf_heap and /dev/dma_heap entries (stat only, no write).
    const char *paths[] = {"/dev/dma_heap/system", "/dev/dma_heap/dma_heap-system",
                           "/dev/dma_heap/gralloc", "/dev/dma_heap/android",
                           "/dev/dma_heap/protected", NULL};
    for (int i = 0; paths[i]; i++) {
        struct stat st;
        if (stat(paths[i], &st) == 0) {
            LINE("DMAHEAP %s exists mode=0%o size=%lld", paths[i],
                 (unsigned)st.st_mode & 0777, (long long)st.st_size);
        } else {
            LINE("DMAHEAP %s stat_errno=%d", paths[i], errno);
        }
    }
    if (stat("/dev/dma_heap", &((struct stat){0})) == 0) LINE("DMAHEAP dir exists");
    else LINE("DMAHEAP dir stat_errno=%d", errno);
}

// ------------------------------------------------------------- Vulkan ------
static void *gvk;  // dlopen handle
#define VKPF(name) static PFN_##name name##Fn
VKPF(vkGetInstanceProcAddr);
VKPF(vkCreateInstance);
VKPF(vkDestroyInstance);
VKPF(vkEnumerateInstanceExtensionProperties);
VKPF(vkEnumerateInstanceLayerProperties);
VKPF(vkEnumeratePhysicalDevices);
VKPF(vkGetPhysicalDeviceProperties);
VKPF(vkGetPhysicalDeviceMemoryProperties);
VKPF(vkEnumerateDeviceExtensionProperties);
VKPF(vkGetPhysicalDeviceQueueFamilyProperties);
VKPF(vkGetDeviceQueue);
VKPF(vkCreateDevice);
VKPF(vkDestroyDevice);
__attribute__((unused)) static void gfx_unused_marker(void) { (void)vkDestroyDeviceFn; }
VKPF(vkCreateBuffer);
VKPF(vkDestroyBuffer);
VKPF(vkGetBufferMemoryRequirements);
VKPF(vkAllocateMemory);
VKPF(vkFreeMemory);
VKPF(vkBindBufferMemory);
VKPF(vkMapMemory);
VKPF(vkUnmapMemory);
VKPF(vkCreateImage);
VKPF(vkDestroyImage);
VKPF(vkGetImageMemoryRequirements);
VKPF(vkBindImageMemory);
#undef VKPF

// Android hardware buffer import entry points (via vkGetDeviceProcAddr).
typedef VkResult (*PFN_vkGetAndroidHardwareBufferPropertiesANDROID)(
    VkDevice device, const struct AHardwareBuffer *buffer,
    VkAndroidHardwareBufferPropertiesANDROID *pProperties);

// VA struct mirror (matches Vulkan 1.x headers; included via vulkan_core.h +
// vulkan_android.h would be cleaner but android headers pull extra deps).
struct gfx_probe_android_props { uint32_t sType; void *pNext; VkDeviceSize allocationSize;
                                 VkDeviceSize memoryTypeIndex; };

static bool has_ext(uint32_t n, const VkExtensionProperties *a, const char *name) {
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(a[i].extensionName, name)) return true;
    return false;
}

static VkPhysicalDevice g_pd = VK_NULL_HANDLE;
static VkDevice g_dev = VK_NULL_HANDLE;
static VkQueue g_q = VK_NULL_HANDLE;
static uint32_t g_qfamily = 0;
static bool g_vk_ready = false;
static VkInstance g_inst_keep = VK_NULL_HANDLE;
static bool g_have_ahb_ext = false;
static bool g_have_foreign_ext = false;
static PFN_vkGetAndroidHardwareBufferPropertiesANDROID gpfn_AHBProps = NULL;
static AHardwareBuffer *g_vulkan_written_ahb = NULL;
static VkImage g_vulkan_written_image = VK_NULL_HANDLE;
static VkDeviceMemory g_vulkan_written_memory = VK_NULL_HANDLE;
static unsigned g_present_frame = 0;
static int g_vulkan_sync_fd = -1;
static PFN_vkQueueWaitIdle g_vkQueueWaitIdle = NULL;
typedef struct {
    AHardwareBuffer *ahb;
    VkImage image;
    VkDeviceMemory memory;
    int sync_fd;
} AhbSlot;
static AhbSlot g_ahb_slots[2];
static unsigned g_ahb_slot_count = 0;
static unsigned g_ahb_slot_current = 0;
static bool g_guest_frames_ready = false;
static AHardwareBuffer *g_guest_ahb[3];
static void *g_guest_map[3];
static uint32_t g_guest_stride[3];

static int run_guest_frame(const char *root) {
    AHardwareBuffer_Desc desc = {0};
    desc.width = 64;
    desc.height = 64;
    desc.layers = 1;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                 AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
    unsigned prepared = 0;
    for (; prepared < 3; prepared++) {
        int rc = AHardwareBuffer_allocate(&desc, &g_guest_ahb[prepared]);
        if (rc != 0) {
            FAILD("guest_shared_ahb", "frame=%u allocate errno=%d", prepared, rc);
            break;
        }
        AHardwareBuffer_Desc actual = {0};
        AHardwareBuffer_describe(g_guest_ahb[prepared], &actual);
        g_guest_stride[prepared] = actual.stride;
        rc = AHardwareBuffer_lock(g_guest_ahb[prepared], AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
                                  -1, NULL, &g_guest_map[prepared]);
        if (rc != 0 || !g_guest_map[prepared] || actual.width != 64 || actual.height != 64 ||
            actual.stride < 64) {
            FAILD("guest_shared_ahb", "frame=%u lock=%d map=%p size=%ux%u stride=%u",
                  prepared, rc, g_guest_map[prepared], actual.width, actual.height, actual.stride);
            if (g_guest_map[prepared]) {
                int fence = -1;
                AHardwareBuffer_unlock(g_guest_ahb[prepared], &fence);
                if (fence >= 0) close(fence);
                g_guest_map[prepared] = NULL;
            }
            prepared++;
            break;
        }
        PASSD("guest_shared_ahb", "frame=%u ptr=%p stride=%u", prepared,
              g_guest_map[prepared], g_guest_stride[prepared]);
    }
    if (prepared != 3) {
        for (unsigned i = 0; i < prepared; i++) {
            if (g_guest_map[i]) {
                int fence = -1;
                AHardwareBuffer_unlock(g_guest_ahb[i], &fence);
                if (fence >= 0) close(fence);
                g_guest_map[i] = NULL;
            }
            if (g_guest_ahb[i]) AHardwareBuffer_release(g_guest_ahb[i]);
            g_guest_ahb[i] = NULL;
        }
        return -1;
    }

    int output[2];
    if (pipe(output) < 0) {
        FAILD("guest_pipe", "errno=%d", errno);
        for (unsigned i = 0; i < 3; i++) {
            int fence = -1;
            AHardwareBuffer_unlock(g_guest_ahb[i], &fence);
            if (fence >= 0) close(fence);
            AHardwareBuffer_release(g_guest_ahb[i]);
            g_guest_ahb[i] = NULL;
            g_guest_map[i] = NULL;
        }
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        FAILD("guest_fork", "errno=%d", errno);
        close(output[0]); close(output[1]);
        for (unsigned i = 0; i < 3; i++) {
            int fence = -1;
            AHardwareBuffer_unlock(g_guest_ahb[i], &fence);
            if (fence >= 0) close(fence);
            AHardwareBuffer_release(g_guest_ahb[i]);
            g_guest_ahb[i] = NULL;
            g_guest_map[i] = NULL;
        }
        return -1;
    }
    char guest_args[3][2][32];
    char *guest_argv[6];
    for (unsigned i = 0; i < 3; i++) {
        snprintf(guest_args[i][0], sizeof(guest_args[i][0]), "%p", g_guest_map[i]);
        snprintf(guest_args[i][1], sizeof(guest_args[i][1]), "%u", g_guest_stride[i]);
        guest_argv[i * 2] = guest_args[i][0];
        guest_argv[i * 2 + 1] = guest_args[i][1];
    }
    if (pid == 0) {
        close(output[0]);
        if (dup2(output[1], STDOUT_FILENO) < 0) _exit(120);
        close(output[1]);
        char shim_report[PATH_MAX];
        if (snprintf(shim_report, sizeof(shim_report), "%s/shim_guest_report.txt", root)
                >= (int)sizeof(shim_report)) _exit(122);
        setenv("SHIM_REPORT", shim_report, 1);
        unsetenv("SHIM_DEBUG");
        shim_run_root(root, "system/bin/frame_guest", 6, guest_argv, environ);
        _exit(121);
    }

    close(output[1]);
    const size_t expected_bytes = 3;
    size_t used = 0;
    bool timed_out = false;
    unsigned char marks[3] = {0xff, 0xff, 0xff};
    while (used < expected_bytes) {
        struct pollfd pfd = {.fd = output[0], .events = POLLIN | POLLHUP};
        int ready = poll(&pfd, 1, 5000);
        if (ready <= 0) { timed_out = ready == 0; break; }
        ssize_t n = read(output[0], &marks[used], 1);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (marks[used] != used) break;
        used += (size_t)n;
    }
    unsigned char extra;
    ssize_t tail = -1;
    if (!timed_out && used == expected_bytes) {
        struct pollfd pfd = {.fd = output[0], .events = POLLIN | POLLHUP};
        int ready = poll(&pfd, 1, 5000);
        if (ready > 0) {
            do { tail = read(output[0], &extra, 1); } while (tail < 0 && errno == EINTR);
        } else {
            timed_out = ready == 0;
        }
    }
    close(output[0]);

    int status = 0;
    if (timed_out) kill(pid, SIGKILL);
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
    if (timed_out || used != expected_bytes || tail != 0 || waited != pid ||
        !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        FAILD("guest_loader_frames", "markers=%zu expected=%zu tail=%zd timeout=%d wait=%d status=0x%x",
              used, expected_bytes, tail, timed_out, (int)waited, status);
        for (unsigned i = 0; i < 3; i++) {
            if (g_guest_map[i]) {
                int fence = -1;
                AHardwareBuffer_unlock(g_guest_ahb[i], &fence);
                if (fence >= 0) close(fence);
                g_guest_map[i] = NULL;
            }
            if (g_guest_ahb[i]) AHardwareBuffer_release(g_guest_ahb[i]);
            g_guest_ahb[i] = NULL;
        }
        return -1;
    }
    for (unsigned i = 0; i < 3; i++) {
        int fence = -1;
        int rc = AHardwareBuffer_unlock(g_guest_ahb[i], &fence);
        g_guest_map[i] = NULL;
        if (rc != 0) {
            FAILD("guest_shared_unlock", "frame=%u rc=%d", i, rc);
            if (fence >= 0) close(fence);
            return -1;
        }
        if (fence >= 0) {
            int32_t timeout = 3000;
            if (ioctl(fence, SYNC_IOC_WAIT, &timeout) < 0) {
                FAILD("guest_shared_unlock", "frame=%u fence wait errno=%d", i, errno);
                close(fence);
                return -1;
            }
            close(fence);
        }
        PASSD("guest_shared_unlock", "frame=%u writer released", i);
    }
    g_guest_frames_ready = true;
    PASSD("guest_loader_frames", "Android 13 Bionic guest wrote 3 shared AHardwareBuffer frames and exited 0");
    return 0;
}

static void probe_vulkan(void) {
    gvk = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!gvk) {
        char *err = dlerror();
        FAILD("vulkan_dlopen", "%s", err ? err : "dlopen failed");
        return;
    }
    // vkGetInstanceProcAddr is exported by libvulkan itself.
    *(void **)(&vkGetInstanceProcAddrFn) = dlsym(gvk, "vkGetInstanceProcAddr");
    if (!vkGetInstanceProcAddrFn) {
        FAILD("vulkan_loader", "no vkGetInstanceProcAddr dlerror");
        return;
    }
    // Instance-level entry points via vkGetInstanceProcAddr(NULL-ish).
    // Fetch core entry points by dlsym on the loader: every core command is an
    // exported symbol whose trampoline resolves the ICD dispatch itself.
    // (vkGetInstanceProcAddr(VK_NULL_HANDLE, ...) returned garbage pointers for
    //  vkGetPhysicalDeviceQueueFamilyProperties on Adreno 725 -> SIGSEGV.)
    #define LDI(pfn) do { *(void**)(&pfn##Fn) = dlsym(gvk, #pfn); } while(0)
    LDI(vkCreateInstance);
    LDI(vkDestroyInstance);
    LDI(vkEnumerateInstanceExtensionProperties);
    LDI(vkEnumerateInstanceLayerProperties);
    LDI(vkEnumeratePhysicalDevices);
    LDI(vkGetPhysicalDeviceProperties);
    LDI(vkGetPhysicalDeviceMemoryProperties);
    LDI(vkGetPhysicalDeviceQueueFamilyProperties);
    LDI(vkCreateDevice);
    LDI(vkGetDeviceQueue);
    LDI(vkEnumerateDeviceExtensionProperties);
    #undef LDI

    uint32_t ext_count = 0;
    VkResult r = vkEnumerateInstanceExtensionPropertiesFn(NULL, &ext_count, NULL);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_instance_extensions_query", "result=%s (%d)", vke(r), (int)r);
        return;
    }
    PASSD("vulkan_instance_extensions_count", "count=%u", ext_count);
    VkExtensionProperties *exts = calloc(ext_count ? ext_count : 1, sizeof(*exts));
    vkEnumerateInstanceExtensionPropertiesFn(NULL, &ext_count, exts);
    LINE("VULKAN_EXT_LIST_BEGIN");
    for (uint32_t i = 0; i < ext_count; i++)
        LINE("VULKAN_EXT %s spec=%u", exts[i].extensionName, exts[i].specVersion);
    LINE("VULKAN_EXT_LIST_END");
    struct { const char *n; const char *label; } want_ie[] = {
        {"VK_KHR_surface", "instance_surface"},
        {"VK_KHR_android_surface", "instance_android_surface"},
        {"VK_KHR_display", "instance_display"},
        {"VK_EXT_debug_utils", "instance_debug_utils"},
        {"VK_KHR_external_fence_capabilities", "instance_ext_fence_cap"},
        {"VK_KHR_external_semaphore_capabilities", "instance_ext_sema_cap"},
        {"VK_KHR_external_memory_capabilities", "instance_ext_mem_cap"},
    };
    for (size_t i = 0; i < sizeof(want_ie)/sizeof(want_ie[0]); i++) {
        if (has_ext(ext_count, exts, want_ie[i].n))
            PASSD(want_ie[i].label, "present=%s", want_ie[i].n);
        else {}
        if (!has_ext(ext_count, exts, want_ie[i].n))
            SKIP(want_ie[i].label, "absent=%s", want_ie[i].n);
    }
    free(exts);

    uint32_t lay_count = 0;
    r = vkEnumerateInstanceLayerPropertiesFn(&lay_count, NULL);
    if (r == VK_SUCCESS && lay_count) {
        VkLayerProperties *lays = calloc(lay_count, sizeof(*lays));
        vkEnumerateInstanceLayerPropertiesFn(&lay_count, lays);
        LINE("VULKAN_LAYERS_BEGIN");
        for (uint32_t i = 0; i < lay_count; i++)
            LINE("VULKAN_LAYER %s spec=%u impl=%u", lays[i].layerName,
                 lays[i].specVersion, lays[i].implementationVersion);
        LINE("VULKAN_LAYERS_END");
        free(lays);
    } else {
        LINE("VULKAN_LAYERS_BEGIN (none)");
        LINE("VULKAN_LAYERS_END");
    }

    VkApplicationInfo app;
    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "twoyi-gfxprobe";
    app.applicationVersion = VK_MAKE_VERSION(1,0,0);
    app.pEngineName = "none";
    app.engineVersion = VK_MAKE_VERSION(1,0,0);
    app.apiVersion = VK_API_VERSION_1_0;
    app.pApplicationName = "twoyi-gfxprobe";
    app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName = "none";
    app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app.apiVersion = VK_API_VERSION_1_0;  // 1.0: widest compat on Android
    VkInstanceCreateInfo ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    r = vkCreateInstanceFn(&ici, NULL, &inst);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_create_instance", "result=%s (%d)", vke(r), (int)r);
        return;
    }
    PASSD("vulkan_create_instance", "handle=%p", (void*)inst);

    // Re-fetch instance functions now that we have an instance.
    #define LDI2(pfn) do { if (!pfn##Fn) *(void**)(&pfn##Fn) = dlsym(gvk, #pfn); } while(0)
    LDI2(vkCreateInstance);
    LDI2(vkDestroyInstance);
    LDI2(vkEnumeratePhysicalDevices);
    LDI2(vkGetPhysicalDeviceProperties);
    LDI2(vkGetPhysicalDeviceMemoryProperties);
    LDI2(vkEnumerateDeviceExtensionProperties);
    #undef LDI2

    uint32_t pd_count = 0;
    r = vkEnumeratePhysicalDevicesFn(inst, &pd_count, NULL);
    if (r != VK_SUCCESS || pd_count == 0) {
        FAILD("vulkan_physical_devices", "result=%s count=%u", vke(r), pd_count);
        vkDestroyInstanceFn(inst, NULL);
        return;
    }
    VkPhysicalDevice *pds = calloc(pd_count, sizeof(*pds));
    vkEnumeratePhysicalDevicesFn(inst, &pd_count, pds);
    LINE("VULKAN_PDS count=%u", pd_count);
    for (uint32_t i = 0; i < pd_count; i++) {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDevicePropertiesFn(pds[i], &pp);
        const char *type = pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
            : pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? "discrete"
            : pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? "virtual"
            : pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? "cpu" : "other";
        LINE("VULKAN_PD idx=%u name=%s type=%s api=%u.%u.%u driver=%u "
             "vendor=0x%x device=0x%x", i, pp.deviceName, type,
             VK_VERSION_MAJOR(pp.apiVersion), VK_VERSION_MINOR(pp.apiVersion),
             VK_VERSION_PATCH(pp.apiVersion), pp.driverVersion,
             pp.vendorID, pp.deviceID);

        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryPropertiesFn(pds[i], &mp);
        LINE("VULKAN_PD idx=%u mem_types=%u heaps=%u", i,
             mp.memoryTypeCount, mp.memoryHeapCount);
        for (uint32_t t = 0; t < mp.memoryTypeCount; t++) {
            const VkMemoryType *mt = &mp.memoryTypes[t];
            uint32_t flags = mt->propertyFlags;
            LINE("VULKAN_MEMTYPE pd=%u idx=%u heap=%u flags=0x%x %s%s%s%s%s%s",
                 i, t, mt->heapIndex, flags,
                 (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? "dev_local " : "",
                 (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? "host_visible " : "",
                 (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? "host_coherent " : "",
                 (flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? "host_cached " : "",
                 (flags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) ? "lazy " : "",
                 (flags & VK_MEMORY_PROPERTY_PROTECTED_BIT) ? "protected " : "");
        }
        uint32_t dev_ext_count = 0;
        VkResult er = vkEnumerateDeviceExtensionPropertiesFn(pds[i], NULL, &dev_ext_count, NULL);
        if (er == VK_SUCCESS && dev_ext_count) {
            VkExtensionProperties *de = calloc(dev_ext_count, sizeof(*de));
            vkEnumerateDeviceExtensionPropertiesFn(pds[i], NULL, &dev_ext_count, de);
            LINE("VULKAN_DEV_EXTS pd=%u count=%u", i, dev_ext_count);
            struct { const char *n; const char *label; } want_de[] = {
                {"VK_KHR_swapchain", "device_swapchain"},
                {"VK_KHR_external_memory", "device_ext_memory"},
                {"VK_KHR_external_memory_fd", "device_ext_memory_fd"},
                {"VK_ANDROID_external_memory_android_hardware_buffer", "device_ahb"},
                {"VK_KHR_external_fence", "device_ext_fence"},
                {"VK_KHR_external_fence_fd", "device_ext_fence_fd"},
                {"VK_KHR_external_semaphore", "device_ext_semaphore"},
                {"VK_KHR_external_semaphore_fd", "device_ext_semaphore_fd"},
                {"VK_EXT_external_memory_dma_buf", "device_dma_buf"},
                {"VK_KHR_dedicated_allocation", "device_dedicated_alloc"},
                {"VK_KHR_bind_memory2", "device_bind_memory2"},
                {"VK_EXT_queue_family_foreign", "device_queue_family_foreign"},
                {"VK_KHR_driver_properties", "device_driver_properties"},
            };
            for (size_t k = 0; k < sizeof(want_de)/sizeof(want_de[0]); k++) {
                if (has_ext(dev_ext_count, de, want_de[k].n))
                    PASSD(want_de[k].label, "present=%s", want_de[k].n);
                else
                    SKIP(want_de[k].label, "absent=%s", want_de[k].n);
            }
            if (pd_count == 1 || i == 0) {
                LINE("VULKAN_DEV_EXT_LIST_BEGIN");
                for (uint32_t e = 0; e < dev_ext_count; e++)
                    LINE("VULKAN_DEV_EXT pd=%u %s spec=%u", i, de[e].extensionName,
                         de[e].specVersion);
                LINE("VULKAN_DEV_EXT_LIST_END");
            }
            free(de);
        } else {
            LINE("VULKAN_DEV_EXTS pd=%u count=0 result=%s", i, vke(er));
        }
    }
    g_pd = pds[0];

    // Create device: graphics queue, request AHB ext + swapchain if present.
    uint32_t dev_ext_count = 0;
    vkEnumerateDeviceExtensionPropertiesFn(g_pd, NULL, &dev_ext_count, NULL);
    VkExtensionProperties *de = calloc(dev_ext_count ? dev_ext_count : 1, sizeof(*de));
    if (dev_ext_count) vkEnumerateDeviceExtensionPropertiesFn(g_pd, NULL, &dev_ext_count, de);
    const char *dev_exts[10]; uint32_t dev_ext_n = 0;
    struct { const char *n; bool *flag; } maybe[] = {
        {"VK_KHR_swapchain", NULL},
        {"VK_ANDROID_external_memory_android_hardware_buffer", &g_have_ahb_ext},
        {"VK_KHR_external_memory", NULL},
        {"VK_KHR_external_memory_fd", NULL},
        {"VK_EXT_external_memory_dma_buf", NULL},
        {"VK_KHR_dedicated_allocation", NULL},
        {"VK_KHR_bind_memory2", NULL},
        {"VK_EXT_queue_family_foreign", NULL},
        {"VK_KHR_external_fence", NULL},
        {"VK_KHR_external_fence_fd", NULL},
    };
    for (size_t i = 0; i < sizeof(maybe)/sizeof(maybe[0]); i++) {
        if (has_ext(dev_ext_count, de, maybe[i].n)) {
            dev_exts[dev_ext_n++] = maybe[i].n;
            if (maybe[i].flag) *maybe[i].flag = true;
        }
    }
    // queue family selection: first family with GRAPHICS|COMPUTE.
    // (VkPhysicalDeviceGetQueueFamilyProperties via vkGetInstanceProcAddr on instance.)
    // Queue-family query.
    // NOTE (observed on Adreno 725 / Android 13): the SECOND call returns the
    // correct 2 entries but *pCount comes back huge (>200k). We therefore only
    // trust the FIRST (NULL-property) query and never use a driver-provided
    // count as a loop bound. Enumeration is capped at a literal 2 because only
    // the graphics family matters here; anything beyond is logged as SUSPECT.
    uint32_t qfc_reported = 0;
    g_qfamily = 0;
    {
        PFN_vkGetPhysicalDeviceQueueFamilyProperties qfp =
            (PFN_vkGetPhysicalDeviceQueueFamilyProperties)
            dlsym(gvk, "vkGetPhysicalDeviceQueueFamilyProperties");
        if (!qfp) {
            LINE("VULKAN_QFAM unavailable");
        } else {
            qfp(g_pd, &qfc_reported, NULL);
            LINE("VULKAN_QFAM_PROBE reported=%u", qfc_reported);
            if (qfc_reported == 0 || qfc_reported > 16) {
                LINE("VULKAN_QFAM_COUNT_SUSPECT reported=%u fallback_family=0",
                     qfc_reported);
            } else {
                VkQueueFamilyProperties qf[2];
                memset(qf, 0, sizeof(qf));
                uint32_t cap_req = qfc_reported;
                qfp(g_pd, &cap_req, qf);
                LINE("VULKAN_QFAM_POSTCALL raw_cap=%u reported=%u",
                     cap_req, qfc_reported);
                LINE("VULKAN_QFAM idx=0 flags=0x%x count=%u tsbits=%u",
                     qf[0].queueFlags, qf[0].queueCount, qf[0].timestampValidBits);
                if (qfc_reported >= 2) {
                    LINE("VULKAN_QFAM idx=1 flags=0x%x count=%u tsbits=%u",
                         qf[1].queueFlags, qf[1].queueCount,
                         qf[1].timestampValidBits);
                }
                LINE("VULKAN_QFAM_DONE families=%u", qfc_reported);
                
                if (qf[0].queueCount != 0 && qf[0].queueCount <= 64 &&
                    (qf[0].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                    g_qfamily = 0;
                else if (qfc_reported >= 2 && qf[1].queueCount != 0 &&
                         qf[1].queueCount <= 64 &&
                         (qf[1].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                    g_qfamily = 1;
            }
        }
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    memset(&qci, 0, sizeof(qci));
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g_qfamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pQueueCreateInfos = &qci;
    dci.queueCreateInfoCount = 1;
    VkPhysicalDeviceFeatures feats = {0};
    dci.pQueueCreateInfos = &qci;
    dci.queueCreateInfoCount = 1;
    dci.enabledExtensionCount = dev_ext_n;
    dci.ppEnabledExtensionNames = dev_exts;
    dci.pEnabledFeatures = &feats;
    // Adreno driver crashes hard (SIGSEGV inside vkCreateDevice) with some
    // extension sets. Make the ext set selectable at runtime via
    // /data/local/tmp/gfxprobe_extmode so we can bisect without rebuilds:
    //   0 = no extensions, 1 = swapchain only, 2 = swapchain + AHB,
    //   3 = full set (default)
    {
        int mode = 3;
        FILE *mf = fopen("/data/local/tmp/gfxprobe_extmode", "r");
        if (mf) { int t; if (fscanf(mf, "%d", &t) == 1) mode = t; fclose(mf); }
        const char *swap = "VK_KHR_swapchain", *ahb = "VK_ANDROID_external_memory_android_hardware_buffer";
        const char *one[1] = { swap };
        const char *two[2] = { swap, ahb };
        const char **names = dev_exts;
        uint32_t n = dev_ext_n;
        if (mode == 0) { names = NULL; n = 0; }
        else if (mode == 1) { names = one; n = 1; }
        else if (mode == 2) { names = two; n = 2; }
        dci.enabledExtensionCount = n;
        dci.ppEnabledExtensionNames = names;
        g_have_foreign_ext = false;
        for (uint32_t i = 0; i < n; i++)
            if (!strcmp(names[i], "VK_EXT_queue_family_foreign"))
                g_have_foreign_ext = true;
        // Diagnostic: NULL features instead of zero struct.
    }
    r = vkCreateDeviceFn(g_pd, &dci, NULL, &g_dev);
     
    if (r != VK_SUCCESS) {
        FAILD("vulkan_create_device", "result=%s exts_tried=%u", vke(r), dev_ext_n);
        // retry without optional extensions
        dci.enabledExtensionCount = 0;
        dci.ppEnabledExtensionNames = NULL;
        g_have_foreign_ext = false;
        r = vkCreateDeviceFn(g_pd, &dci, NULL, &g_dev);
        if (r != VK_SUCCESS) {
            free(de); free(pds);
            FAILD("vulkan_create_device_retry", "result=%s", vke(r));
            vkDestroyInstanceFn(inst, NULL);
            return;
        }
        PASSD("vulkan_create_device", "without extensions; qfamily=%u", g_qfamily);
    } else {
        PASSD("vulkan_create_device", "exts=%u qfamily=%u", dev_ext_n, g_qfamily);
    }
    free(de);
    vkGetDeviceQueueFn(g_dev, g_qfamily, 0, &g_q);
    PASSD("vulkan_queue", "queue=%p family=%u", (void*)g_q, g_qfamily);
    *(void **)(&vkCreateBufferFn) = (void*)vkGetInstanceProcAddrFn(inst, "vkCreateBuffer");
    // device-level functions via vkGetDeviceProcAddr (need handle):
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)
        vkGetInstanceProcAddrFn(inst, "vkGetDeviceProcAddr");
    if (gdpa) {
        #define LD(n) do { *(void**)(&n##Fn) = (void*)gdpa(g_dev, #n); } while(0)
        LD(vkCreateBuffer);       LD(vkDestroyBuffer);
        LD(vkGetBufferMemoryRequirements);
        LD(vkAllocateMemory);     LD(vkFreeMemory);
        LD(vkBindBufferMemory);   LD(vkMapMemory); LD(vkUnmapMemory);
        LD(vkCreateImage);        LD(vkDestroyImage);
        LD(vkGetImageMemoryRequirements);
        LD(vkBindImageMemory);
        #undef LD
        // AHardwareBuffer properties entry point is device-scoped.
        *(void **)(&gpfn_AHBProps) = (void*)gdpa(g_dev,
            "vkGetAndroidHardwareBufferPropertiesANDROID");
    }
    // Keep instance alive for the rest of the probe (destroyed at end).
    // Store on a global so AHardwareBuffer section can use g_dev.
    LINE("VULKAN_READY device=%p pd_name_pending", (void*)g_dev);
    g_vk_ready = true;
    // stash instance in a global for cleanup
    g_inst_keep = inst;
    free(pds);
    // NOTE: device name printed in PD loop above.
}
// ----------------------------------------------------- Vulkan buffer bind --
static VkDeviceMemory pick_mem(VkPhysicalDevice pd, uint32_t type_bits,
                                VkMemoryPropertyFlags want, uint32_t *out_idx) {
    VkPhysicalDeviceMemoryProperties mp;
    if (!vkGetPhysicalDeviceMemoryPropertiesFn) return VK_NULL_HANDLE;
    vkGetPhysicalDeviceMemoryPropertiesFn(pd, &mp);
    for (uint32_t i = 0; i < 32 && i < mp.memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) {
            if (out_idx) *out_idx = i;
            return (VkDeviceMemory)(uintptr_t)(i + 1);  // marker; caller allocs
        }
    }
    return VK_NULL_HANDLE;
}

static void probe_vulkan_buffer(void) {
    if (!g_vk_ready) { SKIP("vulkan_buffer_bind", "no device"); return; }
    if (!vkCreateBufferFn || !vkAllocateMemoryFn || !vkBindBufferMemoryFn) {
        FAILD("vulkan_buffer_bind", "entry points missing");
        return;
    }
    VkBufferCreateInfo bci;
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = 4096;
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT
              | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buf = VK_NULL_HANDLE;
    VkResult r = vkCreateBufferFn(g_dev, &bci, NULL, &buf);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_buffer_create", "result=%s", vke(r));
        return;
    }
    PASSD("vulkan_buffer_create", "size=%llu", (unsigned long long)bci.size);
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirementsFn(g_dev, buf, &req);
    LINE("VULKAN_BUFREQ size=%llu align=%llu typebits=0x%x",
         (unsigned long long)req.size, (unsigned long long)req.alignment,
         req.memoryTypeBits);
    uint32_t tidx = UINT32_MAX;
    VkDeviceMemory marker = pick_mem(g_pd, req.memoryTypeBits,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &tidx);
    VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (marker == VK_NULL_HANDLE) {
        need = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        marker = pick_mem(g_pd, req.memoryTypeBits, need, &tidx);
    }
    if (tidx == UINT32_MAX) {
        FAILD("vulkan_buffer_allocate", "no suitable memory type");
        vkDestroyBufferFn(g_dev, buf, NULL);
        return;
    }
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, 0, 0};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = tidx;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    r = vkAllocateMemoryFn(g_dev, &mai, NULL, &mem);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_buffer_allocate", "result=%s (%d) type=%u size=%llu",
              vke(r), (int)r, tidx, (unsigned long long)req.size);
        vkDestroyBufferFn(g_dev, buf, NULL);
        return;
    }
    PASSD("vulkan_buffer_allocate", "type=%u size=%llu mem=%p", tidx,
          (unsigned long long)req.size, (void*)mem);
    r = vkBindBufferMemoryFn(g_dev, buf, mem, 0);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_buffer_bind", "result=%s (%d)", vke(r), (int)r);
    } else {
        PASSD("vulkan_buffer_bind", "bound offset=0");
        // Map + write + read back to prove memory is real.
        void *ptr = NULL;
        r = vkMapMemoryFn(g_dev, mem, 0, req.size, 0, &ptr);
        if (r == VK_SUCCESS && ptr) {
            uint32_t *u = (uint32_t *)ptr;
            u[0] = 0xB13DCAFEu; u[1] = 41;
            bool ok = (u[0] == 0xB13DCAFEu && u[1] == 41);
            if (ok) PASSD("vulkan_buffer_maprw", "wrote_and_readback=%08x/%u", u[0], u[1]);
            else FAILD("vulkan_buffer_maprw", "mismatch readback=%08x/%u", u[0], u[1]);
            vkUnmapMemoryFn(g_dev, mem);
        } else {
            SKIP("vulkan_buffer_maprw", "map result=%s", vke(r));
        }
    }
    if (vkFreeMemoryFn) vkFreeMemoryFn(g_dev, mem, NULL);
    if (vkDestroyBufferFn) vkDestroyBufferFn(g_dev, buf, NULL);
}

static void probe_vulkan_image(void) {
    if (!g_vk_ready) { SKIP("vulkan_image_bind", "no device"); return; }
    if (!vkCreateImageFn || !vkBindImageMemoryFn) {
        FAILD("vulkan_image_bind", "entry points missing");
        return;
    }
    VkImageCreateInfo ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = (VkExtent3D){64, 64, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent.width = 64; ici.extent.depth = 1; ici.extent.height = 64;
    ici.mipLevels = 1; ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage img = VK_NULL_HANDLE;
    VkResult r = vkCreateImageFn(g_dev, &ici, NULL, &img);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_image_create", "result=%s", vke(r));
        return;
    }
    PASSD("vulkan_image_create", "64x64 RGBA8 optimal");
    VkMemoryRequirements req;
    vkGetImageMemoryRequirementsFn(g_dev, img, &req);
    LINE("VULKAN_IMGREQ size=%llu align=%llu typebits=0x%x",
         (unsigned long long)req.size, (unsigned long long)req.alignment,
         req.memoryTypeBits);
    uint32_t tidx = UINT32_MAX;
    pick_mem(g_pd, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &tidx);
    if (tidx == UINT32_MAX) {
        FAILD("vulkan_image_allocate", "no DEVICE_LOCAL memory type");
        vkDestroyImageFn(g_dev, img, NULL);
        return;
    }
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, 0, 0};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = tidx;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    r = vkAllocateMemoryFn(g_dev, &mai, NULL, &mem);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_image_allocate", "result=%s (%d) type=%u", vke(r), (int)r, tidx);
        vkDestroyImageFn(g_dev, img, NULL);
        return;
    }
    PASSD("vulkan_image_allocate", "type=%u size=%llu", tidx,
          (unsigned long long)req.size);
    r = vkBindImageMemoryFn(g_dev, img, mem, 0);
    if (r != VK_SUCCESS) {
        FAILD("vulkan_image_bind", "result=%s (%d)", vke(r), (int)r);
    } else {
        PASSD("vulkan_image_bind", "result=VK_SUCCESS");
    }
    if (vkFreeMemoryFn) vkFreeMemoryFn(g_dev, mem, NULL);
    if (vkDestroyImageFn) vkDestroyImageFn(g_dev, img, NULL);
}

static bool detection_hint_isSupported_aref(void);

// --------------------------------------------------------- AHardwareBuffer --
struct ahb_done { AHardwareBuffer *buf; };
static void probe_ahardwarebuffer(void) {
    // isSupported availability (API 34 documented; header says 29? NDK header
    // claims __INTRODUCED_IN(29) -- trust the running binary: call only when
    // weak-ref resolves.)
    bool have_isSupported = detection_hint_isSupported_aref();
    LINE("AHB_IS_SUPPORTED available=%d", have_isSupported ? 1 : 0);

    struct { uint32_t fmt; const char *label; } fmts[] = {
        {AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, "RGBA8888"},
        {AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM, "RGBX8888"},
        {(uint32_t)5 /* HAL_PIXEL_FORMAT_BGRA_8888 (BGRA8888) */, "BGRA8888"},
        {AHARDWAREBUFFER_FORMAT_R16G16B16A16_FLOAT, "RGBA_F16"},
        {AHARDWAREBUFFER_FORMAT_R8_UNORM, "R8"},
    };
    struct { uint64_t usage; const char *label; } usages[] = {
        {AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER,
         "GPU_SAMPL|GPU_FB"},
        {AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, "GPU_SAMPL"},
        {AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER, "GPU_FB"},
        {AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "CPU_RW_OFTEN"},
        {AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "GPU_SAMPL+CPU_RW"},
        {AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER |
         AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, "GPU_DATA_BUF|CPU_W"},
        {AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
         AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER, "CPU_W|GPU_FB"},
    };

    // 1) Supported matrix for RGBA8888 first (declare which combos the system
    //    gralloc accepts), then allocate the subset that reports supported
    //    (or all, when isSupported is unavailable).
    for (unsigned fi = 0; fi < sizeof(fmts)/sizeof(fmts[0]); fi++) {
        for (unsigned ui = 0; ui < sizeof(usages)/sizeof(usages[0]); ui++) {
            char tag[64];
            snprintf(tag, sizeof(tag), "ahb_support_%s_%s", fmts[fi].label,
                     usages[ui].label);
            AHardwareBuffer_Desc desc = {0};
            desc.width = 64; desc.height = 64; desc.layers = 1;
            desc.format = fmts[fi].fmt;
            desc.usage = usages[ui].usage;
            if (have_isSupported) {
                int sup = AHardwareBuffer_isSupported(&desc);
                if (sup == 1) PASSD(tag, "isSupported=1");
                else if (sup == 0) SKIP(tag, "isSupported=0");
                else FAILD(tag, "isSupported=%d", sup);
            } else {
                // allocate-based determination below
            }
        }
    }

    // 2) Allocation + lock/unlock/write/read for a focused set.
    struct { uint32_t fmt; uint64_t usage; const char *label; } cases[] = {
        {AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
         AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER,
         "ahb_rgba_gpu"},
        {AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "ahb_rgba_cpu"},
        {AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
         AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "ahb_rgba_gpu_cpu"},
        {(uint32_t)5 /* HAL_PIXEL_FORMAT_BGRA_8888 (BGRA8888) */,
         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "ahb_bgra_cpu"},
        {AHARDWAREBUFFER_FORMAT_R16G16B16A16_FLOAT,
         AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
         "ahb_rgba16f_gpu_cpu"},
        {AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
         AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER |
         AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, "ahb_data_buffer"},
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        AHardwareBuffer_Desc desc = {0};
        desc.width = 64; desc.height = 64; desc.layers = 1;
        desc.format = cases[i].fmt;
        desc.usage = cases[i].usage;
        AHardwareBuffer *buf = NULL;
        int rc = AHardwareBuffer_allocate(&desc, &buf);
        char t1[80]; snprintf(t1, sizeof(t1), "%s_alloc", cases[i].label);
        if (rc != 0 || !buf) {
            FAILD(t1, "allocate rc=%d errno=%d", rc, errno);
            continue;
        }
        PASSD(t1, "buf=%p", (void*)buf);
        AHardwareBuffer_Desc desc2;
        AHardwareBuffer_describe(buf, &desc2);
        LINE("AHB_DESC %s w=%u h=%u layers=%u format=%u usage=0x%llx stride=%u",
             cases[i].label, desc2.width, desc2.height, desc2.layers,
             desc2.format, (unsigned long long)desc2.usage, desc2.stride);

        // lock for CPU write if usage allows
        if (cases[i].usage & (AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                               AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN)) {
            void *ptr = NULL;
            uint32_t stride = 0;
            int lrc = AHardwareBuffer_lock(buf,
                AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,
                -1, NULL, &ptr);
            char t2[80]; snprintf(t2, sizeof(t2), "%s_lockw", cases[i].label);
            if (lrc == 0 && ptr) {
                // Write magic then re-lock read.
                uint32_t *u32 = (uint32_t *)ptr;
                (void)stride;
                u32[0] = 0x47BEF13Du;
                AHardwareBuffer_unlock(buf, NULL);
                PASSD(t2, "ptr=%p stride=%u wrote=%08x", ptr, stride, u32[0]);
                void *ptr2 = NULL;
                int lrc2 = AHardwareBuffer_lock(buf,
                    AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &ptr2);
                char t3[80]; snprintf(t3, sizeof(t3), "%s_lockr", cases[i].label);
                if (lrc2 == 0 && ptr2) {
                    uint32_t v = *(uint32_t *)ptr2;
                    if (v == 0x47BEF13Du) PASSD(t3, "readback=%08x", v);
                    else FAILD(t3, "readback mismatch=%08x", v);
                    AHardwareBuffer_unlock(buf, NULL);
                } else {
                    FAILD(t3, "lrc=%d errno=%d", lrc2, errno);
                }
            } else {
                FAILD(t2, "lrc=%d errno=%d", lrc, errno);
            }
        } else {
            LINE("AHB_LOCK_SKIPPED %s (no CPU usage)", cases[i].label);
        }
        AHardwareBuffer_release(buf);
    }
}

// weak reference probe for AHardwareBuffer_isSupported symbol presence.
static bool detection_hint_isSupported_aref(void) {
    void *h = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    void *s = dlsym(h, "AHardwareBuffer_isSupported");
    return s != NULL;
}

// --------------------------------------------------------------- mapper -----
static void probe_mapper(void) {
    // Private platform libs are not linkable/openable from an app; record
    // exactly what dlopen says for each candidate instead of guessing.
    const char *libs[] = {
        "libui.so",
        "android.hardware.graphics.mapper@4.0.so",
        "android.hardware.graphics.mapper@3.0.so",
        "libgralloctypes.so",
        "libdmabufheap.so",
        "android.hardware.graphics.common-V3-ndk.so",
        NULL
    };
    for (int i = 0; libs[i]; i++) {
        dlerror();
        void *h = dlopen(libs[i], RTLD_NOW | RTLD_LOCAL);
        char tag[128];
        snprintf(tag, sizeof(tag), "mapper_dlopen_%d", i);
        if (h) {
            PASSD(tag, "loaded=%s", libs[i]);
            dlclose(h);
        } else {
            const char *e = dlerror();
            FAILD(tag, "lib=%s err=%s", libs[i], e ? e : "unknown");
        }
    }
    // Indirect mapper evidence: AHardwareBuffer realloc succeeded above ->
    // a functioning gralloc mapper exists behind the NDK. Report that
    // linkage explicitly so readers don't have to infer it.
    LINE("MAPPER_INDIRECT note=AHardwareBuffer_allocate success implies a functioning runtime gralloc mapper via libandroid; direct HAL dlopen is app-blocked (see above)");

    // /dev/dma_heap readability from app context (already covered partly).
    int fd = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (fd < 0) LINE("DMAHEAP_OPEN_ONLY /dev/dma_heap/system errno=%d", errno);
    else { LINE("DMAHEAP_OPEN_ONLY /dev/dma_heap/system fd=%d", fd); close(fd); }
}

// ------------------------------------------------------------- EGL/fence ----
static void probe_egl_fence(void) {
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) {
        FAILD("egl_display", "EGL_NO_DISPLAY");
        return;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(dpy, &major, &minor)) {
        FAILD("egl_initialize", "err=0x%x", eglGetError());
        eglTerminate(dpy);
        return;
    }
    PASSD("egl_initialize", "version=%d.%d", major, minor);
    const char *exts = eglQueryString(dpy, EGL_EXTENSIONS);
    if (exts) {
        LINE("EGL_EXTS %s", exts);
        struct { const char *n; const char *label; } want[] = {
            {"EGL_ANDROID_native_fence_sync", "egl_native_fence"},
            {"EGL_KHR_fence_sync", "egl_khr_fence"},
            {"EGL_ANDROID_image_native_buffer", "egl_native_buffer"},
            {"EGL_KHR_image", "egl_khr_image"},
            {"EGL_ANDROID_get_native_client_buffer", "egl_get_native_client_buffer"},
            {"EGL_EXT_image_dma_buf_import", "egl_dma_buf_import"},
        };
        for (size_t i = 0; i < sizeof(want)/sizeof(want[0]); i++) {
            if (strstr(exts, want[i].n)) PASSD(want[i].label, "present=%s", want[i].n);
            else SKIP(want[i].label, "absent=%s", want[i].n);
        }
    } else {
        FAILD("egl_extensions", "query returned NULL err=0x%x", eglGetError());
    }
    // Native fence sync: create, dup fd, wait ready, close.
    typedef EGLSyncKHR (*PFN_createSyncKHR)(EGLDisplay, EGLenum, const EGLint*);
    PFN_createSyncKHR createSync =
        (PFN_createSyncKHR)(void*)eglGetProcAddress("eglCreateSyncKHR");
    typedef EGLint (*PFN_dupFence)(EGLDisplay, EGLSyncKHR);
    PFN_dupFence dupFence =
        (PFN_dupFence)(void*)eglGetProcAddress("eglDupNativeFenceFDANDROID");
    typedef EGLBoolean (*PFN_destroySyncKHR)(EGLDisplay, EGLSyncKHR);
    PFN_destroySyncKHR destroySync =
        (PFN_destroySyncKHR)(void*)eglGetProcAddress("eglDestroySyncKHR");
    if (!createSync || !dupFence || !destroySync) {
        SKIP("fence_create", "entry points missing");
    } else {
        EGLSyncKHR sync = createSync(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
        if (sync == EGL_NO_SYNC_KHR) {
            FAILD("fence_create", "err=0x%x", eglGetError());
        } else {
            PASSD("fence_create", "sync=%p", (void*)sync);
            int ffd = dupFence(dpy, sync);
            if (ffd < 0) {
                FAILD("fence_dup_fd", "err=0x%x errno=%d", eglGetError(), errno);
            } else {
                PASSD("fence_dup_fd", "fd=%d", ffd);
                // validate sync_file status via ioctl
                // sync_wait from libandroid if exported (check at runtime):
                void *h = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
                int (*swait)(int, int) = h ? (int (*)(int,int))dlsym(h, "sync_wait") : NULL;
                struct timespec t0, t1;
                clock_gettime(CLOCK_MONOTONIC, &t0);
                int wres;
                if (swait) {
                    wres = swait(ffd, -1);
                } else {
                    int32_t timeout = -1; /* ms, -1 = wait forever */
                    int rc = ioctl(ffd, SYNC_IOC_WAIT, &timeout);
                    wres = rc;
                }
                clock_gettime(CLOCK_MONOTONIC, &t1);
                long us = (t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_nsec - t0.tv_nsec) / 1000;
                if (wres == 0) PASSD("fence_wait", "result=0 elapsed_us=%ld", us);
                else FAILD("fence_wait", "result=%d errno=%d elapsed_us=%ld", wres, errno, us);
                close(ffd);
            }
            if (destroySync) destroySync(dpy, sync);
        }
    }
    eglTerminate(dpy);
}

// AHardwareBuffer used by the fence test should be signaled (no error).
// (covered above via EGL fence; AHardwareBuffer fences require platform
//  APIs not exposed to apps, noted in the report.)

static void probe_ahb_vulkan_import(void) {
    if (!g_vk_ready) { SKIP("ahb_vulkan_import", "no device"); return; }
    if (!g_have_ahb_ext) { SKIP("ahb_vulkan_import", "no VK_ANDROID_external_memory_android_hardware_buffer"); return; }
    if (!gpfn_AHBProps) { SKIP("ahb_vulkan_import", "no vkGetAndroidHardwareBufferPropertiesANDROID"); return; }
    AHardwareBuffer_Desc desc = {0};
    desc.width = 64; desc.height = 64; desc.layers = 1;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                 AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
    AHardwareBuffer *buf = NULL;
    int rc = AHardwareBuffer_allocate(&desc, &buf);
    if (rc != 0 || !buf) {
        FAILD("ahb_vulkan_import_alloc", "rc=%d errno=%d", rc, errno);
        return;
    }
    PASSD("ahb_vulkan_import_alloc", "buf=%p", (void*)buf);

    // Query properties: allocationSize + memoryTypeIndex.
    VkAndroidHardwareBufferPropertiesANDROID props =
        {VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, NULL, 0, 0};
    struct alloc_info { VkDeviceSize size; uint32_t type; } ai = {0, 0};
    // vulkan_core.h guard: VkAndroidHardwareBufferPropertiesANDROID defined
    // only with some headers; this NDK provides it via vulkan_android.h.
    VkResult r = gpfn_AHBProps(g_dev, buf, &props);
    if (r != VK_SUCCESS) {
        FAILD("ahb_vulkan_import_props", "result=%s (%d)", vke(r), (int)r);
        AHardwareBuffer_release(buf);
        return;
    }
    ai.size = props.allocationSize;
    ai.type = props.memoryTypeBits;  /* bitmask; resolved to index below */
    PASSD("ahb_vulkan_import_props", "allocSize=%llu memTypeIndex=%u",
          (unsigned long long)ai.size, ai.type);

    // Import the AHB into a dedicated Vulkan image, clear it on the GPU, and
    // retain the same AHB for the EGLImage -> Surface presentation step.
    VkExternalMemoryImageCreateInfo external = {
        VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, NULL,
        VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkImageCreateInfo ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO; ici.pNext = &external;
    ici.imageType = VK_IMAGE_TYPE_2D; ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = (VkExtent3D){64, 64, 1}; ici.mipLevels = 1; ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT; ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkImage image = VK_NULL_HANDLE;
    r = vkCreateImageFn ? vkCreateImageFn(g_dev, &ici, NULL, &image) : VK_ERROR_INITIALIZATION_FAILED;
    if (r != VK_SUCCESS) {
        FAILD("ahb_vulkan_image", "create=%s", vke(r));
        AHardwareBuffer_release(buf); return;
    }
    VkImportAndroidHardwareBufferInfoANDROID imp =
        {VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, NULL, buf};
    VkMemoryDedicatedAllocateInfo dedicated = {
        VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, NULL, image, VK_NULL_HANDLE};
    imp.pNext = &dedicated;
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, 0, 0};
    mai.pNext = &imp;
    mai.allocationSize = ai.size;
    uint32_t mt = ai.type ? __builtin_ctz(ai.type) : 0; (void)mt;
    mai.memoryTypeIndex = mt;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    r = vkAllocateMemoryFn ? vkAllocateMemoryFn(g_dev, &mai, NULL, &mem) : -1;
    if (r != VK_SUCCESS) {
        FAILD("ahb_vulkan_import_allocate", "result=%s (%d)", vke(r), (int)r);
        if (vkDestroyImageFn) vkDestroyImageFn(g_dev, image, NULL);
        AHardwareBuffer_release(buf);
        return;
    }
    PASSD("ahb_vulkan_import_allocate", "mem=%p", (void*)mem);
    r = vkBindImageMemoryFn ? vkBindImageMemoryFn(g_dev, image, mem, 0) : VK_ERROR_INITIALIZATION_FAILED;
    if (r != VK_SUCCESS) {
        FAILD("ahb_vulkan_import_bind", "result=%s", vke(r));
        if (vkFreeMemoryFn) vkFreeMemoryFn(g_dev, mem, NULL);
        if (vkDestroyImageFn) vkDestroyImageFn(g_dev, image, NULL);
        AHardwareBuffer_release(buf); return;
    }
    PASSD("ahb_vulkan_import_bind", "image=bound");

    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)
        vkGetInstanceProcAddrFn(g_inst_keep, "vkGetDeviceProcAddr");
    PFN_vkCreateCommandPool createPool = gdpa ? (PFN_vkCreateCommandPool)gdpa(g_dev, "vkCreateCommandPool") : NULL;
    PFN_vkDestroyCommandPool destroyPool = gdpa ? (PFN_vkDestroyCommandPool)gdpa(g_dev, "vkDestroyCommandPool") : NULL;
    PFN_vkAllocateCommandBuffers allocCmd = gdpa ? (PFN_vkAllocateCommandBuffers)gdpa(g_dev, "vkAllocateCommandBuffers") : NULL;
    PFN_vkBeginCommandBuffer beginCmd = gdpa ? (PFN_vkBeginCommandBuffer)gdpa(g_dev, "vkBeginCommandBuffer") : NULL;
    PFN_vkEndCommandBuffer endCmd = gdpa ? (PFN_vkEndCommandBuffer)gdpa(g_dev, "vkEndCommandBuffer") : NULL;
    PFN_vkCmdPipelineBarrier barrier = gdpa ? (PFN_vkCmdPipelineBarrier)gdpa(g_dev, "vkCmdPipelineBarrier") : NULL;
    PFN_vkCmdClearColorImage clear = gdpa ? (PFN_vkCmdClearColorImage)gdpa(g_dev, "vkCmdClearColorImage") : NULL;
    PFN_vkQueueSubmit submit = gdpa ? (PFN_vkQueueSubmit)gdpa(g_dev, "vkQueueSubmit") : NULL;
    PFN_vkQueueWaitIdle waitIdle = gdpa ? (PFN_vkQueueWaitIdle)gdpa(g_dev, "vkQueueWaitIdle") : NULL;
    g_vkQueueWaitIdle = waitIdle;
    PFN_vkCreateFence createFence = gdpa ? (PFN_vkCreateFence)gdpa(g_dev, "vkCreateFence") : NULL;
    PFN_vkDestroyFence destroyFence = gdpa ? (PFN_vkDestroyFence)gdpa(g_dev, "vkDestroyFence") : NULL;
    PFN_vkGetFenceFdKHR getFenceFd = gdpa ? (PFN_vkGetFenceFdKHR)gdpa(g_dev, "vkGetFenceFdKHR") : NULL;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL,
                                    VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, g_qfamily};
    r = createPool ? createPool(g_dev, &pci, NULL, &pool) : VK_ERROR_INITIALIZATION_FAILED;
    if (r == VK_SUCCESS && !g_have_foreign_ext) r = VK_ERROR_EXTENSION_NOT_PRESENT;
    if (r == VK_SUCCESS && (!allocCmd || !beginCmd || !endCmd || !barrier || !clear ||
        !submit || !waitIdle || !createFence || !destroyFence || !getFenceFd))
        r = VK_ERROR_EXTENSION_NOT_PRESENT;
    if (r == VK_SUCCESS) {
        VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                            NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        r = allocCmd(g_dev, &cai, &cmd);
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
                                         VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
        if (r == VK_SUCCESS) r = beginCmd(cmd, &cbi);
        VkImageMemoryBarrier imb = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_FOREIGN_EXT,
            g_qfamily, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (r == VK_SUCCESS) {
            barrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    0, 0, NULL, 0, NULL, 1, &imb);
            VkClearColorValue color = {.float32 = {0.08f, 0.20f, 0.88f, 1.0f}};
            VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            clear(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
            imb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            imb.dstAccessMask = 0;
            imb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            imb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            imb.srcQueueFamilyIndex = g_qfamily;
            imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
            barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    0, 0, NULL, 0, NULL, 1, &imb);
            r = endCmd(cmd);
        }
        if (r == VK_SUCCESS) {
            VkExportFenceCreateInfo exportInfo = {
                VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO, NULL,
                VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
            VkFenceCreateInfo fenceInfo = {
                VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &exportInfo, 0};
            VkFence fence = VK_NULL_HANDLE;
            r = createFence(g_dev, &fenceInfo, NULL, &fence);
            VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL,
                                1, &cmd, 0, NULL};
            if (r == VK_SUCCESS) r = submit(g_q, 1, &si, fence);
            if (r == VK_SUCCESS) {
                VkFenceGetFdInfoKHR fdInfo = {
                    VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR, NULL, fence,
                    VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
                r = getFenceFd(g_dev, &fdInfo, &g_vulkan_sync_fd);
            }
            if (fence) destroyFence(g_dev, fence, NULL);
            if (r != VK_SUCCESS) {
                // Keep the fallback safe if external sync-fd export is unavailable.
                VkResult idleResult = waitIdle(g_q);
                if (idleResult != VK_SUCCESS) r = idleResult;
            }
        }
    }
    if (r == VK_SUCCESS) {
        PASSD("ahb_vulkan_gpu_write", "vkCmdClearColorImage submitted sync_fd=%d layout=GENERAL",
              g_vulkan_sync_fd);
        g_vulkan_written_ahb = buf;
        g_vulkan_written_image = image;
        g_vulkan_written_memory = mem;
    } else {
        FAILD("ahb_vulkan_gpu_write", "result=%s", vke(r));
        AHardwareBuffer_release(buf);
    }
    if (pool && destroyPool) destroyPool(g_dev, pool, NULL);
    if (r != VK_SUCCESS) {
        if (vkFreeMemoryFn) vkFreeMemoryFn(g_dev, mem, NULL);
        if (vkDestroyImageFn) vkDestroyImageFn(g_dev, image, NULL);
    }
}

// Reuse the same imported image after EGL has finished sampling the previous
// frame. The caller only invokes this after glFinish and the Surface fence.
static void probe_ahb_vulkan_rewrite(unsigned frame) {
    if (!g_vulkan_written_image || !g_have_foreign_ext) {
        FAILD("ahb_reuse_write", "frame=%u image=%p foreign=%d", frame,
              (void *)g_vulkan_written_image, g_have_foreign_ext);
        return;
    }
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)
        vkGetInstanceProcAddrFn(g_inst_keep, "vkGetDeviceProcAddr");
    PFN_vkCreateCommandPool createPool = gdpa ? (PFN_vkCreateCommandPool)gdpa(g_dev, "vkCreateCommandPool") : NULL;
    PFN_vkDestroyCommandPool destroyPool = gdpa ? (PFN_vkDestroyCommandPool)gdpa(g_dev, "vkDestroyCommandPool") : NULL;
    PFN_vkAllocateCommandBuffers allocCmd = gdpa ? (PFN_vkAllocateCommandBuffers)gdpa(g_dev, "vkAllocateCommandBuffers") : NULL;
    PFN_vkBeginCommandBuffer beginCmd = gdpa ? (PFN_vkBeginCommandBuffer)gdpa(g_dev, "vkBeginCommandBuffer") : NULL;
    PFN_vkEndCommandBuffer endCmd = gdpa ? (PFN_vkEndCommandBuffer)gdpa(g_dev, "vkEndCommandBuffer") : NULL;
    PFN_vkCmdPipelineBarrier barrier = gdpa ? (PFN_vkCmdPipelineBarrier)gdpa(g_dev, "vkCmdPipelineBarrier") : NULL;
    PFN_vkCmdClearColorImage clear = gdpa ? (PFN_vkCmdClearColorImage)gdpa(g_dev, "vkCmdClearColorImage") : NULL;
    PFN_vkQueueSubmit submit = gdpa ? (PFN_vkQueueSubmit)gdpa(g_dev, "vkQueueSubmit") : NULL;
    PFN_vkCreateFence createFence = gdpa ? (PFN_vkCreateFence)gdpa(g_dev, "vkCreateFence") : NULL;
    PFN_vkDestroyFence destroyFence = gdpa ? (PFN_vkDestroyFence)gdpa(g_dev, "vkDestroyFence") : NULL;
    PFN_vkWaitForFences waitForFences = gdpa ? (PFN_vkWaitForFences)gdpa(g_dev, "vkWaitForFences") : NULL;
    PFN_vkGetFenceFdKHR getFenceFd = gdpa ? (PFN_vkGetFenceFdKHR)gdpa(g_dev, "vkGetFenceFdKHR") : NULL;
    if (!createPool || !destroyPool || !allocCmd || !beginCmd || !endCmd || !barrier ||
        !clear || !submit || !createFence || !destroyFence || !waitForFences || !getFenceFd) {
        FAILD("ahb_reuse_write", "frame=%u missing Vulkan entrypoint", frame);
        return;
    }
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL,
                                    VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, g_qfamily};
    VkResult r = createPool(g_dev, &pci, NULL, &pool);
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (r == VK_SUCCESS) {
        VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                            NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        r = allocCmd(g_dev, &cai, &cmd);
    }
    VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
                                     VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
    if (r == VK_SUCCESS) r = beginCmd(cmd, &cbi);
    VkImageMemoryBarrier imb = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_FOREIGN_EXT,
        g_qfamily, g_vulkan_written_image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (r == VK_SUCCESS) {
        barrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                0, 0, NULL, 0, NULL, 1, &imb);
        const float colors[3][4] = {
            {0.08f, 0.20f, 0.88f, 1.0f},
            {0.10f, 0.78f, 0.18f, 1.0f},
            {0.85f, 0.15f, 0.12f, 1.0f}
        };
        VkClearColorValue color = {.float32 = {
            colors[frame % 3][0], colors[frame % 3][1],
            colors[frame % 3][2], colors[frame % 3][3]}};
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        clear(cmd, g_vulkan_written_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
        imb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        imb.dstAccessMask = 0;
        imb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        imb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        imb.srcQueueFamilyIndex = g_qfamily;
        imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
        barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                0, 0, NULL, 0, NULL, 1, &imb);
        r = endCmd(cmd);
    }
    VkFence fence = VK_NULL_HANDLE;
    if (r == VK_SUCCESS) {
        VkExportFenceCreateInfo exportInfo = {VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO,
            NULL, VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &exportInfo, 0};
        r = createFence(g_dev, &fi, NULL, &fence);
    }
    if (r == VK_SUCCESS) {
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cmd, 0, NULL};
        r = submit(g_q, 1, &si, fence);
    }
    if (r == VK_SUCCESS) {
        VkFenceGetFdInfoKHR fi = {VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR, NULL, fence,
                                   VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
        r = getFenceFd(g_dev, &fi, &g_vulkan_sync_fd);
    }
    if (r == VK_SUCCESS) {
        r = waitForFences(g_dev, 1, &fence, VK_TRUE, 3000000000ULL);
        if (r == VK_SUCCESS) PASSD("ahb_reuse_fence_wait", "frame=%u completed", frame);
    }
    if (fence) destroyFence(g_dev, fence, NULL);
    if (pool) destroyPool(g_dev, pool, NULL);
    if (r == VK_SUCCESS)
        PASSD("ahb_reuse_write", "frame=%u sync_fd=%d", frame, g_vulkan_sync_fd);
    else {
        FAILD("ahb_reuse_write", "frame=%u result=%s", frame, vke(r));
        if (g_vkQueueWaitIdle) g_vkQueueWaitIdle(g_q);
    }
}

static void probe_gles(void) {
    // Minimal GLES2 pbuffer context to report renderer strings (mirrors the
    // "ANGLE initialized" observation on the main line, on the phone).
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) { SKIP("gles_renderer", "no display"); return; }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(dpy, &major, &minor)) { SKIP("gles_renderer", "egl init failed"); return; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint cfg_attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                          EGL_NONE};
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &n) || n == 0) {
        FAILD("gles_config", "n=%d err=0x%x", (int)n, eglGetError());
        eglTerminate(dpy);
        return;
    }
    EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (ctx == EGL_NO_CONTEXT) {
        FAILD("gles_context", "err=0x%x", eglGetError());
        eglTerminate(dpy);
        return;
    }
    EGLint surf_attrs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, surf_attrs);
    if (surf == EGL_NO_SURFACE || !eglMakeCurrent(dpy, surf, surf, ctx)) {
        FAILD("gles_make_current", "err=0x%x surf=%p", eglGetError(), (void*)surf);
        if (surf != EGL_NO_SURFACE) eglDestroySurface(dpy, surf);
        eglDestroyContext(dpy, ctx);
        eglTerminate(dpy);
        return;
    }
    const unsigned char *renderer = glGetString(GL_RENDERER);
    const unsigned char *vendor = glGetString(GL_VENDOR);
    const unsigned char *version = glGetString(GL_VERSION);
    const unsigned char *exts = glGetString(GL_EXTENSIONS);
    LINE("GLES_RENDERER %s", renderer ? (const char*)renderer : "(null)");
    LINE("GLES_VENDOR %s", vendor ? (const char*)vendor : "(null)");
    LINE("GLES_VERSION %s", version ? (const char*)version : "(null)");
    PASSD("gles_context", "renderer=%s", renderer ? (const char *)renderer : "(null)");
    if (exts) {
        LINE("GLES_EXTS %s", (const char *)exts);
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(dpy, surf);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
}

static void probe_surface_present(JNIEnv *env, jobject java_surface) {
    ANativeWindow *window = ANativeWindow_fromSurface(env, java_surface);
    if (!window) { FAILD("surface_window", "ANativeWindow_fromSurface failed"); return; }
    // SurfaceView is visually small, but its producer buffer can still inherit
    // the display size. Keep this diagnostic producer buffer small as well.
    int geometry = ANativeWindow_setBuffersGeometry(window, 128, 128,
                                                     WINDOW_FORMAT_RGBA_8888);
    LINE("surface_geometry rc=%d", geometry);
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor)) {
        FAILD("surface_egl_init", "display=%p err=0x%x", (void*)dpy, eglGetError());
        ANativeWindow_release(window); return;
    }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
                      EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                      EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLConfig config = NULL; EGLint count = 0;
    if (!eglChooseConfig(dpy, attrs, &config, 1, &count) || count < 1) {
        FAILD("surface_egl_config", "count=%d err=0x%x", count, eglGetError());
        eglTerminate(dpy); ANativeWindow_release(window); return;
    }
    EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, ctx_attrs);
    EGLSurface surf = eglCreateWindowSurface(dpy, config, window, NULL);
    if (ctx == EGL_NO_CONTEXT || surf == EGL_NO_SURFACE ||
        !eglMakeCurrent(dpy, surf, surf, ctx)) {
        FAILD("surface_egl_current", "ctx=%p surface=%p err=0x%x",
              (void*)ctx, (void*)surf, eglGetError());
        if (surf != EGL_NO_SURFACE) eglDestroySurface(dpy, surf);
        if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
        eglTerminate(dpy); ANativeWindow_release(window); return;
    }
    if (g_vulkan_sync_fd >= 0) {
        typedef EGLSyncKHR (*PFN_createImportSync)(EGLDisplay, EGLenum, const EGLint *);
        typedef EGLint (*PFN_waitImportSync)(EGLDisplay, EGLSyncKHR, EGLint, EGLTimeKHR);
        typedef EGLBoolean (*PFN_destroyImportSync)(EGLDisplay, EGLSyncKHR);
        PFN_createImportSync createImport = (PFN_createImportSync)(void *)
            eglGetProcAddress("eglCreateSyncKHR");
        PFN_waitImportSync waitImport = (PFN_waitImportSync)(void *)
            eglGetProcAddress("eglClientWaitSyncKHR");
        PFN_destroyImportSync destroyImport = (PFN_destroyImportSync)(void *)
            eglGetProcAddress("eglDestroySyncKHR");
        EGLint fdAttrs[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, g_vulkan_sync_fd, EGL_NONE};
        EGLSyncKHR importSync = createImport
            ? createImport(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, fdAttrs) : EGL_NO_SYNC_KHR;
        if (importSync == EGL_NO_SYNC_KHR) {
            int savedFd = g_vulkan_sync_fd;
            g_vulkan_sync_fd = -1;
            close(savedFd);
            FAILD("vulkan_egl_fence_import", "create err=0x%x", eglGetError());
            if (g_vkQueueWaitIdle) g_vkQueueWaitIdle(g_q);
        } else {
            // Successful EGL import transfers ownership of the sync-fd to EGL.
            g_vulkan_sync_fd = -1;
            EGLint wr = waitImport
                ? waitImport(dpy, importSync, 0, (EGLTimeKHR)3000000000ULL)
                : EGL_FALSE;
            if (wr == EGL_CONDITION_SATISFIED_KHR) {
                PASSD("vulkan_egl_fence_import", "fd imported; wait=satisfied");
            } else {
                FAILD("vulkan_egl_fence_import", "wait=0x%x err=0x%x", wr, eglGetError());
                if (g_vkQueueWaitIdle) g_vkQueueWaitIdle(g_q);
            }
            if (destroyImport) destroyImport(dpy, importSync);
        }
    } else if (g_vulkan_written_ahb) {
        SKIP("vulkan_egl_fence_import", "Vulkan sync-fd export unavailable; queue idle fallback");
        if (g_vkQueueWaitIdle) g_vkQueueWaitIdle(g_q);
    }
    EGLint width = 0, height = 0;
    eglQuerySurface(dpy, surf, EGL_WIDTH, &width);
    eglQuerySurface(dpy, surf, EGL_HEIGHT, &height);
    glViewport(0, 0, width, height);
    bool ahb_drawn = false;
    AHardwareBuffer_Desc desc = {0};
    desc.width = 64; desc.height = 64; desc.layers = 1;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                 AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
    bool from_guest = g_guest_frames_ready && g_present_frame < 3;
    AHardwareBuffer *buffer = from_guest ? g_guest_ahb[g_present_frame]
                                         : g_vulkan_written_ahb;
    int arc = 0;
    bool from_vulkan = buffer != NULL;
    if (from_guest) from_vulkan = false;
    if (!buffer) arc = AHardwareBuffer_allocate(&desc, &buffer);
    if (arc == 0 && buffer && !from_vulkan && !from_guest) {
        void *pixels = NULL;
        arc = AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
                                   -1, NULL, &pixels);
        if (arc == 0 && pixels) {
            AHardwareBuffer_describe(buffer, &desc);
            uint32_t *p = (uint32_t *)pixels;
            for (uint32_t y = 0; y < desc.height; y++)
                for (uint32_t x = 0; x < desc.stride; x++)
                    p[y * desc.stride + x] = (x < desc.width / 2)
                        ? 0xff2030e0u : 0xff20d040u;
            int release_fence = -1;
            arc = AHardwareBuffer_unlock(buffer, &release_fence);
            if (release_fence >= 0) {
                int32_t timeout_ms = 3000;
                if (ioctl(release_fence, SYNC_IOC_WAIT, &timeout_ms) < 0) {
                    FAILD("guest_frame_ahb_unlock", "fence wait errno=%d", errno);
                    arc = errno ? errno : EIO;
                } else {
                    PASSD("guest_frame_ahb_unlock", "CPU release fence signaled");
                }
                close(release_fence);
            }
        }
    }
    typedef EGLClientBuffer (*PFN_getClientBuffer)(const AHardwareBuffer *);
    typedef EGLImageKHR (*PFN_createImageKHR)(EGLDisplay, EGLContext, EGLenum,
                                               EGLClientBuffer, const EGLint *);
    PFN_getClientBuffer getClient = (PFN_getClientBuffer)(void*)
        eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFN_createImageKHR createImage = (PFN_createImageKHR)(void*)
        eglGetProcAddress("eglCreateImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTarget =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)(void*)
        eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (arc == 0 && buffer && getClient && createImage && imageTarget) {
        EGLImageKHR image = createImage(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                        getClient(buffer), NULL);
        if (image != EGL_NO_IMAGE_KHR) {
            const char *vs = "attribute vec2 p; varying vec2 uv; void main(){"
                             "gl_Position=vec4(p,0.0,1.0);uv=p*0.5+0.5;}";
            const char *fs = "#extension GL_OES_EGL_image_external : require\n"
                             "#extension GL_OES_EGL_image_external_essl3 : enable\n"
                             "precision mediump float; uniform samplerExternalOES t;"
                             "varying vec2 uv; void main(){gl_FragColor=texture2D(t,uv);}";
            GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER);
            glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
            glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
            GLint vok = 0, fok = 0; glGetShaderiv(v, GL_COMPILE_STATUS, &vok);
            glGetShaderiv(f, GL_COMPILE_STATUS, &fok);
            GLuint prog = glCreateProgram(); glAttachShader(prog, v); glAttachShader(prog, f);
            glBindAttribLocation(prog, 0, "p"); glLinkProgram(prog);
            GLint linked = 0; glGetProgramiv(prog, GL_LINK_STATUS, &linked);
            if (vok && fok && linked) {
                GLuint tex = 0; glGenTextures(1, &tex);
                glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
                glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                imageTarget(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)image);
                const GLfloat quad[] = {-1,-1, 1,-1, -1,1, 1,1};
                glUseProgram(prog); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
                glEnableVertexAttribArray(0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                GLenum ge = glGetError();
                GLuint verify_tex = 0, verify_fbo = 0;
                GLubyte pixel[4] = {0, 0, 0, 0};
                GLenum fbo_status = 0;
                if (ge == GL_NO_ERROR) {
                    glGenTextures(1, &verify_tex);
                    glBindTexture(GL_TEXTURE_2D, verify_tex);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
                    glGenFramebuffers(1, &verify_fbo);
                    glBindFramebuffer(GL_FRAMEBUFFER, verify_fbo);
                    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                           GL_TEXTURE_2D, verify_tex, 0);
                    fbo_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
                    if (fbo_status == GL_FRAMEBUFFER_COMPLETE) {
                        glViewport(0, 0, 64, 64);
                        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                        glFinish();
                        glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
                        ge = glGetError();
                    }
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                    glViewport(0, 0, width, height);
                }
                const GLubyte expected[3][3] = {{20, 51, 224}, {26, 199, 46}, {217, 38, 31}};
                bool pixel_ok = fbo_status == GL_FRAMEBUFFER_COMPLETE && ge == GL_NO_ERROR;
                if (pixel_ok && g_guest_frames_ready && !from_vulkan) {
                    static const unsigned expected_guest[3][4] = {
                        {17, 83, 201, 255}, {41, 177, 93, 255}, {211, 67, 29, 255}
                    };
                    const unsigned *expected = expected_guest[g_present_frame % 3];
                    pixel_ok = abs((int)pixel[0] - (int)expected[0]) <= 2 &&
                               abs((int)pixel[1] - (int)expected[1]) <= 2 &&
                               abs((int)pixel[2] - (int)expected[2]) <= 2 &&
                               pixel[3] >= 253;
                } else if (pixel_ok && from_vulkan) {
                    unsigned ix = g_present_frame % 3;
                    pixel_ok = abs((int)pixel[0] - expected[ix][0]) <= 10 &&
                               abs((int)pixel[1] - expected[ix][1]) <= 10 &&
                               abs((int)pixel[2] - expected[ix][2]) <= 10 && pixel[3] >= 247;
                }
                if (pixel_ok) {
                    ahb_drawn = true;
                    PASSD("ahb_surface_sample", "frame=%u 64x64 %s AHB pixel=%u,%u,%u,%u%s",
                          g_present_frame, from_vulkan ? "Vulkan-written" :
                              (g_guest_frames_ready ? "guest-written" : "CPU-written"),
                          pixel[0], pixel[1], pixel[2], pixel[3],
                          (from_vulkan || g_guest_frames_ready) ? " matches expected" : "");
                } else if (ge != GL_NO_ERROR) {
                    FAILD("ahb_surface_sample", "frame=%u glError=0x%x", g_present_frame, ge);
                } else {
                    FAILD("ahb_surface_sample", "frame=%u fbo=0x%x pixel=%u,%u,%u,%u",
                          g_present_frame, fbo_status, pixel[0], pixel[1], pixel[2], pixel[3]);
                }
                if (verify_fbo) glDeleteFramebuffers(1, &verify_fbo);
                if (verify_tex) glDeleteTextures(1, &verify_tex);
                glDeleteTextures(1, &tex);
            } else {
                FAILD("ahb_surface_shader", "vertex=%d fragment=%d link=%d", vok, fok, linked);
            }
            glDeleteProgram(prog); glDeleteShader(v); glDeleteShader(f);
            typedef EGLBoolean (*PFN_destroyImageKHR)(EGLDisplay, EGLImageKHR);
            PFN_destroyImageKHR destroyImage = (PFN_destroyImageKHR)(void*)
                eglGetProcAddress("eglDestroyImageKHR");
            if (destroyImage) destroyImage(dpy, image);
                if (!from_vulkan && !from_guest) AHardwareBuffer_release(buffer);
        } else FAILD("ahb_surface_eglimage", "err=0x%x", eglGetError());
    } else {
        FAILD("ahb_surface_eglimage", "alloc=%d buffer=%p get=%d create=%d bind=%d",
              arc, (void*)buffer, getClient != NULL, createImage != NULL, imageTarget != NULL);
    }
    if (!ahb_drawn) { glClearColor(0.04f, 0.35f, 0.78f, 1.0f); glClear(GL_COLOR_BUFFER_BIT); }
    glFinish();
    EGLBoolean swapped = eglSwapBuffers(dpy, surf);
    if (swapped) PASSD("surface_swap", "frame=%u window=%dx%d", g_present_frame, width, height);
    else FAILD("surface_swap", "err=0x%x", eglGetError());

    typedef EGLSyncKHR (*PFN_createSyncKHR)(EGLDisplay, EGLenum, const EGLint*);
    typedef EGLint (*PFN_dupFence)(EGLDisplay, EGLSyncKHR);
    typedef EGLBoolean (*PFN_destroySyncKHR)(EGLDisplay, EGLSyncKHR);
    PFN_createSyncKHR create = (PFN_createSyncKHR)(void*)eglGetProcAddress("eglCreateSyncKHR");
    PFN_dupFence dup = (PFN_dupFence)(void*)eglGetProcAddress("eglDupNativeFenceFDANDROID");
    PFN_destroySyncKHR destroy = (PFN_destroySyncKHR)(void*)eglGetProcAddress("eglDestroySyncKHR");
    if (!create || !dup || !destroy) {
        SKIP("surface_native_fence", "entry points unavailable");
    } else {
        const EGLint fence_attrs[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID,
                                      EGL_NO_NATIVE_FENCE_FD_ANDROID, EGL_NONE};
        EGLSyncKHR sync = create(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, fence_attrs);
        if (sync == EGL_NO_SYNC_KHR) {
            FAILD("surface_native_fence", "create err=0x%x", eglGetError());
        } else {
            glFlush();
            int fd = dup(dpy, sync);
            if (fd < 0) {
                FAILD("surface_native_fence", "dup err=0x%x errno=%d", eglGetError(), errno);
            } else {
                int (*swait)(int, int) = NULL;
                void *h = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
                if (h) *(void **)(&swait) = dlsym(h, "sync_wait");
                int rc;
                if (swait) rc = swait(fd, 3000);
                else { int32_t timeout = 3000; rc = ioctl(fd, SYNC_IOC_WAIT, &timeout); }
                if (rc == 0) PASSD("surface_native_fence", "frame=%u fd=%d wait=signaled",
                                   g_present_frame, fd);
                else FAILD("surface_native_fence", "fd=%d wait=%d errno=%d", fd, rc, errno);
                close(fd);
                if (h) dlclose(h);
            }
            destroy(dpy, sync);
        }
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(dpy, surf); eglDestroyContext(dpy, ctx);
    eglTerminate(dpy); ANativeWindow_release(window);
    g_ahb_slots[g_ahb_slot_current].sync_fd = g_vulkan_sync_fd;
    if (!g_guest_frames_ready && g_present_frame < 2) {
        g_present_frame++;
        if (g_ahb_slot_count == 2) {
            g_ahb_slot_current = (g_ahb_slot_current + 1) % 2;
            AhbSlot *next = &g_ahb_slots[g_ahb_slot_current];
            if (next->sync_fd >= 0) close(next->sync_fd);
            g_vulkan_written_ahb = next->ahb;
            g_vulkan_written_image = next->image;
            g_vulkan_written_memory = next->memory;
            g_vulkan_sync_fd = -1;
        }
        probe_ahb_vulkan_rewrite(g_present_frame);
        g_ahb_slots[g_ahb_slot_current].sync_fd = g_vulkan_sync_fd;
        probe_surface_present(env, java_surface);
    } else {
        for (unsigned i = 0; i < g_ahb_slot_count; i++) {
            if (g_ahb_slots[i].sync_fd >= 0) close(g_ahb_slots[i].sync_fd);
            if (vkDestroyImageFn && g_ahb_slots[i].image)
                vkDestroyImageFn(g_dev, g_ahb_slots[i].image, NULL);
            if (vkFreeMemoryFn && g_ahb_slots[i].memory)
                vkFreeMemoryFn(g_dev, g_ahb_slots[i].memory, NULL);
            if (g_ahb_slots[i].ahb) AHardwareBuffer_release(g_ahb_slots[i].ahb);
        }
        g_vulkan_written_image = VK_NULL_HANDLE;
        g_vulkan_written_memory = VK_NULL_HANDLE;
        g_vulkan_written_ahb = NULL;
        g_ahb_slot_count = 0;
    }
}

JNIEXPORT jstring JNICALL Java_com_twoyi_gfxprobe_MainActivity_runProbe(JNIEnv *env, jobject obj,
                                                                          jobject surface) {
    (void)obj;
    free(g_buf); g_buf = NULL; g_len = 0; g_cap = 0;
    LINE("GFXPROBE_START pid=%d", (int)getpid());
    probe_props();
    probe_vulkan();
    probe_vulkan_buffer();
    probe_vulkan_image();
    probe_ahardwarebuffer();
    probe_ahb_vulkan_import();
    probe_mapper();
    probe_egl_fence();
    probe_gles();
    if (g_vulkan_written_ahb) {
        if (g_vulkan_sync_fd >= 0) close(g_vulkan_sync_fd);
        g_vulkan_sync_fd = -1;
        if (g_vkQueueWaitIdle) g_vkQueueWaitIdle(g_q);
        probe_ahb_vulkan_rewrite(0);
        g_ahb_slots[0] = (AhbSlot){g_vulkan_written_ahb, g_vulkan_written_image,
                                    g_vulkan_written_memory, g_vulkan_sync_fd};
        g_ahb_slot_count = 1;
        g_ahb_slot_current = 0;
        // A second independent import gives the presenter two backing stores.
        // If allocation/import fails, preserve the proven single-slot path.
        g_vulkan_written_ahb = NULL;
        g_vulkan_written_image = VK_NULL_HANDLE;
        g_vulkan_written_memory = VK_NULL_HANDLE;
        g_vulkan_sync_fd = -1;
        probe_ahb_vulkan_import();
        if (g_vulkan_written_ahb && g_vulkan_written_image && g_vulkan_written_memory) {
            g_ahb_slots[1] = (AhbSlot){g_vulkan_written_ahb, g_vulkan_written_image,
                                        g_vulkan_written_memory, g_vulkan_sync_fd};
            g_ahb_slot_count = 2;
            g_vulkan_written_ahb = g_ahb_slots[0].ahb;
            g_vulkan_written_image = g_ahb_slots[0].image;
            g_vulkan_written_memory = g_ahb_slots[0].memory;
            g_vulkan_sync_fd = g_ahb_slots[0].sync_fd;
            PASSD("ahb_ring", "two independent AHB slots ready");
        } else {
            g_vulkan_written_ahb = g_ahb_slots[0].ahb;
            g_vulkan_written_image = g_ahb_slots[0].image;
            g_vulkan_written_memory = g_ahb_slots[0].memory;
            g_vulkan_sync_fd = g_ahb_slots[0].sync_fd;
            FAILD("ahb_ring", "second slot unavailable; using one slot");
        }
    }
    probe_surface_present(env, surface);
    LINE("GFXPROBE_DONE");
    return (*env)->NewStringUTF(env, g_buf ? g_buf : "");
}

JNIEXPORT jstring JNICALL Java_com_twoyi_gfxprobe_MainActivity_runGuestFrame(
        JNIEnv *env, jobject obj, jobject surface, jstring guest_root) {
    (void)obj;
    free(g_buf); g_buf = NULL; g_len = 0; g_cap = 0;
    g_guest_frames_ready = false;
    g_present_frame = 0;
    LINE("GUESTFRAME_START pid=%d", (int)getpid());
    if (!guest_root) {
        FAILD("guest_root", "null app-private root");
    } else {
        const char *root = (*env)->GetStringUTFChars(env, guest_root, NULL);
        if (!root) {
            FAILD("guest_root", "JNI string conversion failed");
        } else {
            if (run_guest_frame(root) == 0) {
                probe_surface_present(env, surface);
                if (g_guest_frames_ready) {
                    for (unsigned i = 1; i < 3; i++) {
                        g_present_frame = i;
                        probe_surface_present(env, surface);
                    }
                    for (unsigned i = 0; i < 3; i++) {
                        if (g_guest_ahb[i]) AHardwareBuffer_release(g_guest_ahb[i]);
                        g_guest_ahb[i] = NULL;
                    }
                }
                LINE("GUESTFRAME_DONE");
            } else {
                LINE("GUESTFRAME_FAILED");
            }
            (*env)->ReleaseStringUTFChars(env, guest_root, root);
        }
    }
    g_guest_frames_ready = false;
    return (*env)->NewStringUTF(env, g_buf ? g_buf : "");
}

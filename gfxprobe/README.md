# gfxprobe — 真机图形能力探测（独立、不碰 system 分区）

只在目标手机 `/data` 范围内运行的能力探测 APK，回答"这台手机上，真实的图形栈能给什么"：
Android/API 级别、Vulkan 实例/设备扩展、AHardwareBuffer 分配/锁定、
`AHardwareBuffer_isSupported`、mapper 可达性、native fence。

**它不等于 M5 全链路**：不装两仪 APK，不启动 guest，不做重定位/绑定到 guest surface。
M5 是否成功是另一条线（Debian/QEMU + init/Zygote/Vulkan 的日志证据），这里只是真机能力边界。

## 运行方式（只写 /data）

- 构建： `./build.sh`（NDK clang API35 + aapt2/d8/apksigner，产物 `out/gfxprobe.apk`）
- 安装/启动：普通 `adb install` + `am start -n com.twoyi.gfxprobe/.MainActivity`
- 输出：logcat 标签 `GFXPROBE`，报告写入 app 私有目录 `gfx_report.txt`
- 不需要：root、remount、改 SELinux、改系统属性

可选：`/data/local/tmp/gfxprobe_extmode` 写一个数字（0/1/2/3）选择 `vkCreateDevice`
启用的扩展集，以隔离"哪个扩展触发驱动问题"：0=无扩展，1=swapchain，2=swapchain+AHB，
3=默认全集。无此文件即为 3。

## marble（Redmi, Android 13 / API 33）实测结论（2026-12-15）

原始日志：`evidence/2026-12-15-marble-gfx-report.txt`（268 行，logcat `GFXPROBE` 一并保留）。

- **API 层**：SDK 33，fingerprint `Redmi/marble/marble:13/TKQ1.221114.001/
  V14.0.27.0.TMRCNXM:user/release-keys`，HWC=`adreno`，`/dev/dma_heap/system` 存在，
  其余 dma-heap/ gralloc decl 名不存在。
- **Vulkan 实例（13 个）**：`VK_KHR_surface`、`VK_KHR_android_surface`、
  `VK_EXT_debug_utils`、以及 external memory/fence/semaphore 能力齐全；
  `VK_KHR_display` 缺失。
- **设备 Adreno (TM) 725**（integrated，API 1.1.128，vendor 0x5143 device 0x7030002，
  9 memory types / 2 heaps，89 设备扩展）：`VK_KHR_swapchain`、
  `VK_ANDROID_external_memory_android_hardware_buffer`、
  `VK_KHR_external_memory_fd`、`VK_KHR_external_fence_fd`/`semaphore_fd`、
  `VK_EXT_queue_family_foreign`、`VK_KHR_bind_memory2`、`VK_KHR_dedicated_allocation`
  全在；仅 `VK_EXT_external_memory_dma_buf` 缺失。队列族报告 2 个
  （idx0 flags=0x1b count=3，idx1 flags=0x8 count=1，tsbits=48）。
- **真实分配/绑定**：`vkAllocateMemory`/`vkBindBufferMemory` 成功，buffer 可 map 写读
  回（`b13dcafe`）；64x64 RGBA8 image 创建/分配/绑定成功。memory type 0 命中。
- **AHardwareBuffer**：`AHardwareBuffer_isSupported` 符号存在且工作（文档标注 API34 引入，
  本机 API33 上仍返回）。RGBA8888/RGBX8888/BGRA8888/RGBA_F16 在 GPU_SAMPLED|GPU_FB、
  GPU_SAMPLED、GPU_FB、CPU_READ_OFTEN、GPU+CPU_RW 组合上 `isSupported=1`；
  `GPU_DATA_BUFFER|CPU_WRITE` 组合四格式全 0；R8 全 0。分配后 `AHardwareBuffer_lock`
  (CPU_WRITE) 可写、可解锁回读（`47bef13d`)，stride=0（未提供）。
- **AHB→Vulkan 导入**：`vkGetAndroidHardwareBufferPropertiesANDROID` 给出的
  `allocationSize=16384, memoryTypeBits=0x4`（type index 2），可用该类型成功分配
  并 `vkBindImageMemory`/buffer 绑定 `VK_SUCCESS`。
- **负结果**：
  - `ahb_data_buffer_alloc` FAIL `allocate rc=1 errno=2`（数据缓冲用法组合被拒）；
  - mapper HAL 六个名字（`libui.so`、mapper@3/4、libgralloctypes、libdmabufheap、
    common-V3-ndk）普通 dlopen 全 `not found`——app 进程无该命名空间（已知）
    mapper 需要 vendor 服务侧协议，不是 app 内直接可用；
  - EGL 扩展 `EGL_ANDROID_native_fence_sync`/`EGL_KHR_fence_sync`/
    `EGL_ANDROID_image_native_buffer`/`EGL_KHR_image`/`EGL_ANDROID_get_native_client_buffer`
    在，但创建 native fence 同步对象在当前流程返回 `err=0x3009 (EGL_BAD_MATCH)`；
  - `VK_EXT_external_memory_dma_buf` 缺失（无 dma-buf 导入路径）。

## 过程中发现的工具链/驱动怪癖（写进坑清单）

1. **队列族查询的第二次调用不可信**：`vkGetPhysicalDeviceQueueFamilyProperties`
   第一次（NULL 属性）返回正确的 2；第二次写入后 `*pCount` 在本驱动上曾出现
   200k+ 的垃圾值，并且本机还曾把后续数组项写成 ASCII 片段
   （例如 flags 出现 `0x646e6962`="bind"，字符串表泄漏进队列数组）。
   本探测器因此只信第一次查询的计数，并只取前 2 个元素。
2. **`vkCreateDevice`/`vkGetDeviceQueue` 的 dlsym 容易漏加载**：
   函数指针若没赋值就是 NULL，调用即 SIGSEGV；排查时 `MARK_DIAG createFn=0x0`
   一眼可见。与"LD()"宏漏加的纯属同类错误。
3. **Instance-level 分发拿 PD/设备函数的风险**：应直接 `dlsym(libvulkan.so)`
   取 loader 导出的主干符号（trampoline 自带正确分发），不要依赖
   `vkGetInstanceProcAddr(NULL, ...)`.

## 源码结构

- `jni/gfx_probe.c`：主探测（单文件，JNI 入口 `runProbe`；输出 `ITEM <name> <OK|FAIL|SKIPPED> <details>`）
- `src/com/twoyi/gfxprobe/MainActivity.java`：宿主，`System.loadLibrary("gfxprobe")`，
  后台线程执行，结果写 `filesDir/gfx_report.txt` 并显示到 UI
- `AndroidManifest.xml`、`build.sh`
- `evidence/`：设备实测报告

## 重新验证

```bash
cd gfxprobe && ./build.sh
adb install -r out/gfxprobe.apk
adb shell am force-stop com.twoyi.gfxprobe && adb logcat -c
adb shell am start -n com.twoyi.gfxprobe/.MainActivity
sleep 8
adb logcat -d -s GFXPROBE:I | grep -E "^.*ITEM|GFXPROBE_DONE"
adb shell cat /data/data/com.twoyi.gfxprobe/files/gfx_report.txt
```

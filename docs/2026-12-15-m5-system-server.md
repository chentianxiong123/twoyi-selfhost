# M5 · 从 Zygote fork 到 SurfaceFlinger 枚举 Vulkan 设备

> 12 月 16 日进展：[gralloc 与 Vulkan image 导入已打通到 1×1 buffer 注册](2026-12-16-m5-gralloc-image-import.md)，并分配两个 480×800 buffer；首帧/呈现仍未闭环。下文保留早期采集的边界。

Debian x86_64、QEMU user 10.0.13、cortex-a76。两仪 iOS 1.5.1 的 Android 13 原始 `init` 启动了 `app_process64`，Zygote fork 的子进程进入 Java SystemServer。ActivityManager 和 PowerManager 启动阶段返回，DisplayManager 仍在等 SurfaceFlinger。引入可选的显示诊断后，原版 composer 注册成功，原版 SurfaceFlinger 通过 ANGLE 请求创建 Vulkan 实例并枚举出一个 Mesa 软件设备。当前停在 `vkGetPhysicalDeviceProperties`。没有默认显示、首帧、桌面或手机 M5 运行证据。

## 日志和判据

Debian `~/twoyi-work/selfhost-research/display13.BJEehL66/` 下 `full.trace.d` 为完整树，`slice.trace.d` 为切片，`caps.trace.d` 开启显示查询，`devices.trace.d` 再接入 gfxstream 诊断。最后一组使用从清单重建的 `replay`。摘录省略了地址和部分前缀。

```text
27 clone(CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|0x11,...) = 82
82 openat(-100,"/system/framework/services.jar",O_RDONLY) = 39
82 openat(-100,"/system/lib64/libandroid_servers.so",O_RDONLY) = 45
Zygote System server process 82 has been created
SystemServerTiming StartActivityManager took to complete: 435ms
SystemServerTiming StartPowerManager took to complete: 35ms
SystemServerTiming StartDisplayManager
ServiceManager Waited one second for SurfaceFlinger

Registered android.hardware.configstore@1.1::ISurfaceFlingerConfigs/default
Registered android.hardware.graphics.allocator@2.0::IAllocator/default
display13: caps ioctl=0x80204c40 bytes=32
display13: unsupported ioctl=0x80204c44
Registered android.hardware.graphics.composer@2.1::IComposer/default

TWYIGFXQ 1.6 bytes=112 features=0x63 sequence=1
TWYIGFXA bytes=96 features=0x23 client_flags=0x0
vkEnumerateInstanceExtensionProperties count=19 capacity=19 bytes=4940 result=0 request=4972
vkEnumerateInstanceVersion version=0x404135
vkCreateInstance app=b'surfaceflinger' engine=b'ANGLE' api=0x401000 extensions=3 result=0
vkEnumeratePhysicalDevices count=1 capacity=0 handles=0 result=0
vkEnumeratePhysicalDevices count=1 capacity=1 handles=1 result=0
unhandled opcode=20006 length=820
FATAL: Could not read back 4 bytes
```

`devices.trace.d` 的 SHA-256 可用于定位原始采集。PID、地址和时间会随运行变化。

| 文件 | SHA-256 |
|---|---|
| app_process64.27.trace | `2017b30638a1f4bb8f7cdce3093b6e6ce880c41c8c8c8dfb7f3ad2559873c4ab` |
| logdw | `fce25647d151b88f1d621d2d8b0a44c71b5e14e954a00b864dfca25011cb4690` |
| android.hardware.graphics.composer@2.1-service.39.trace | `d74d58aabab645e520237b08b25780055a3f76cd17d5a84ccd579f91af25a9bc` |
| surfaceflinger.42.trace | `cc53be63d3c2f9dab61c389d9a59928c86e3814d7ac3c2e731a2de880fd7b61f` |
| gfxstream | `ed45d10e447e6b0fb30429dc915213e8aefc88d4dcb77226028a1089407b5c3f` |

## 诊断边界

- `--qemu-zygote` 在 bwrap 私有 user namespace 内加 `CAP_SETPCAP`。只给 app_process64 载入进程内身份适配和 QEMU 线程过滤。ART 启动前只在唯一额外线程名为 qemu 时记下 inode，枚举同一进程同一 task 目录时忽略它。原始 DEX 和 FD 校验照常执行。直接跳 linker 不触发 CLOEXEC，shim 在无路径拦截的诊断模式主动关闭两个根目录 FD 和报告 FD。
- init 按原 RC 启动 hwservicemanager 和图形服务。QEMU 的 `/proc/self/exe` 指向 shim，vendor 服务用 `/data/local/tests/vendor/diagnostic-shim` 匹配镜像的 `[vendor]`。原来 allocator 找不到依赖，改后载入 `gralloc.twoyi.so` 并注册。切片补齐三个原分区别名下的文件，解决 `libhwminijail.so` 和 composer resources 在 `/vendor` 搜索失败。892 项按路径累计 533,375,297 B，包括硬链接重复项。清单同时包含入口、classpath 和 trace 文件，不能视为全部已加载。
- 不加显示诊断时，原 HWC 打开 `/dev/twoyi-display` 报 ENOENT。`--display-caps` 根据 `system/build.prop` 的 480×800 创建临时能力描述，仅 composer 进程对该文件处理 `0x80204c40`。布局依据 `hwcomposer.twoyi.so` 的 `0x2484` 至 `0x2500`。返回版本 1、标志 1、宽高、RGBA 容量和零保留位。这是诊断参数，未实现多图层、present、buffer 或 fence。服务注册仅说明初始化通过。
- `--gfx-capture` 通过私有 Unix socket 校验[已分析的 1.6 布局](2026-12-10-Android13移植依赖与自主底座开工门槛.md)，仅协商基础传输。诊断端只声明 `ANDROID_EMU_vulkan`，renderer version 返回 0。实例扩展、API 版本、实例创建和物理设备枚举实际调用 Debian `libvulkan.so.1`，限定 Lavapipe。实现只处理本次观测的无 layer、无 pNext 请求，句柄限单连接，断开时销毁实例。对照 [gfxstream RenderControl](https://github.com/google/gfxstream/blob/edc72aa34253491a0dda2589a183b62824985bd2/host/renderControl_dec/renderControl_dec.cpp) 和 [Vulkan 操作码](https://github.com/google/gfxstream/blob/edc72aa34253491a0dda2589a183b62824985bd2/host/vulkan/cereal/common/goldfish_vk_marshaling.h)。遇到未实现命令记录并断开，当前导致 SurfaceFlinger 读回失败。下一步需按 wire 布局编码物理设备属性，不能直接把宿主结构体连同对齐填充发回。
- `installd` 在 `/data/misc/user/0` 设置属主 1000、9997 时收到 EINVAL。跨 exec 身份、文件属主和 Binder 业务未闭环。`--capture-logdw` 占用日志 socket。服务启动阶段返回也不能证明业务可用。

## 复现

从本机仓库根目录执行。Debian 已安装 bwrap、QEMU、Vulkan loader 和 Mesa Lavapipe。每轮用新目录，外层 124 表示采集窗口结束，需检查 `.trace.d` 内的进程日志。

```bash
cc13=/usr/local/android-sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang
build13=$(mktemp -d)
run13=$(ssh debian 'mktemp -d ~/twoyi-work/selfhost-research/display13.XXXXXXXX')
flags13=(-O2 -Wall -Wextra -Werror)
"$cc13" "${flags13[@]}" -static -o "$build13/shim" path-trap/loader-shim/loader_shim.c
"$cc13" "${flags13[@]}" -shared -fPIC -o "$build13/init.so" path-trap/loader-shim/guest_init_ids.c
"$cc13" "${flags13[@]}" -shared -fPIC -DGUEST_IDS_ONLY -o "$build13/zygote.so" path-trap/loader-shim/guest_init_ids.c path-trap/tools/qemu_proc_task_filter.c
"$cc13" "${flags13[@]}" -shared -fPIC -o "$build13/display.so" path-trap/tools/qemu_display_caps.c
scp "$build13"/{shim,init.so,zygote.so,display.so} path-trap/guest13-system-server.manifest path-trap/tools/{make_guest13_min,trace_guest13_init,qemu_gfxstream}.py "debian:$run13/"
ssh debian "python3 $run13/make_guest13_min.py ~/twoyi-work/extract/ios/erofs_out $run13/replay --early-init --partition-aliases --extra-manifest $run13/guest13-system-server.manifest"
ssh debian "cmp $run13/replay.manifest $run13/guest13-system-server.manifest"
ssh debian "VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json python3 $run13/trace_guest13_init.py $run13/replay $run13/shim $run13/devices.trace --ids $run13/init.so --qemu-zygote $run13/zygote.so --display-caps $run13/display.so --gfx-capture --capture-logdw --cpu cortex-a76 --seconds 10"
ssh debian "cat $run13/devices.trace.d/gfxstream"
```

[清单](../path-trap/guest13-system-server.manifest) SHA-256 为 `26b2b4c2a3a561d8e4768314da06aba86e9d18a782dfc0cc164fcb06161ed357`。从完整树重新采集时去掉 `--display-caps` 和 `--gfx-capture`，用 `--zygote-trace <采集目录>` 替换 `--extra-manifest`。并发与采集时长会影响文件集合。固定清单重建已通过 `cmp`，旧 447 项清单不带 `--partition-aliases` 也已通过。

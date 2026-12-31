# 客体切换标准 ART、平台 JNI 和自研显示配置（2026-12-31）

[上一阶段](2026-12-31-m5-sdk33-runtime.md)留下的 `app_process64` 相机链接错误已解。默认 `--system` 桌面改用同一份 Google SDK default arm64 API 33 r02（TE1A.220922.034/10940250）的平台 JNI、ART 和关联组件。仓库只提供源码、构建脚本和哈希，**仍需原 Android 13 QPR3 兼容样本**，不包含可分发的完整系统。

## 版本配对

- [提取器](../gfxprobe/tests/local_sf/runtime33.py)校验整包 SHA-256，只读提取 SDK 的 system、vendor、ART CAPEX 中的 `original_apex`、AppSearch 和 VNDK APEX。[增量清单](../gfxprobe/tests/local_sf/sdk33.sha256)固定各产物和 NOTICE。`app_process64` 输入与原样本字节相同，打包时只在输出副本增加 Binder 和 DNS 依赖。93 个客体路径逐一从解包会话校验，不把修改过依赖的入口计入。
- `libandroid_runtime.so`、`libcamera_client.so`、`libstagefright.so` 必须成组切换。原 QPR3 的 Camera JNI 和 C++ 参数均多出布尔值；只换相机客户端会使旧媒体库链接失败。整换 TE1A `framework.jar` 则在 phase 100 出现 `AbstractMethodError: IDisplayManager.getDisplayIds()`，还存在 TaskInfo、ActivityOptions 等接口差异。
- [CameraDex.java](../gfxprobe/tests/local_sf/CameraDex.java)从校验过的 SDK `framework.jar` 只提取 `android.hardware.Camera` 及内部类共 17 个，生成固定时间戳的 `container-camera.jar`。客体启动类路径中紧邻原 `framework.jar` 之前，检查顺序和哈希。没有改原样本，没有提供真实相机服务，也没有验证拍摄。
- 本切片打包的 ART 模块共 22 个 ELF 和 6 个 JAR；两份 `libminijail` 分别取自 SDK system 和 VNDK。自研 Zygote 仍管理普通应用域的 fork 和客体身份，宿主 UID 不变。运行 SDK 预制件不等于所有组件均由本仓库从源码编译。
- [自研 ConfigStore](../gfxprobe/tests/local_sf/configstore.cpp)在原角色 4 位置服务 HIDL 1.1/1.0。独立观察进程检查三个真实返回值：竖屏、SDR、独立分配器。未指定的时序和缓冲限制由 SurfaceFlinger 选择。

## 从应用侧验证服务

- AppSearch 的两个 JAR 和 `libicing.so` 都来自 SDK。此客体以 `SYSTEMSERVERCLASSPATH` 装载服务，单在 APEX 路径保留 JNI 或链接 APEX namespace 均报找不到库。现在将该库放在客体 `system/lib64`，列入客体 `public.libraries.txt`，复用平台 C++ 和 protobuf，不改宿主。缺少 ContactsProvider，故新建会话的配置种子只禁用可选通讯录索引。保留既有数据的会话不会重写旧设置。测试开启索引时已能创建引擎，但获取联系人提供方失败，不能算通讯录可用。
- [自研 Alarm JNI](../gfxprobe/tests/local_sf/server/alarm.c)按 [AOSP 13 AlarmManagerService](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r1/apex/jobscheduler/service/java/com/android/server/alarm/AlarmManagerService.java) 的七个 JNI 接口提供普通 `timerfd`。在宿主无唤醒权限时，旧库申请 `CLOCK_REALTIME_ALARM` 失败，退到 Java Handler。现在按类型独立计时，使用普通 `CLOCK_REALTIME`、`CLOCK_BOOTTIME` 和 `CLOCK_MONOTONIC`，不申请唤醒设备，不执行内核时间和时区写入。只承诺容器进程运行期间的定时，未验证设备休眠与时钟跳变。
- 仅 `system.py --home` 在新建的 `files/b-test` 放置检查标记。[客体 HOME](../gfxprobe/tests/local_sf/home/BootReceiver.java) 收到 `BOOT_COMPLETED` 后，通过 Android API 打开独立 AppSearch 空库，查询第一页，并设置 5.5 秒后的普通闹钟。验证返回空列表与定时回调，未验证写入、全文索引、精确闹钟。常规桌面不执行这两个测试。
- 图形部分还替换 44 个 SDK 动态库：system 22、VNDK 18、vendor 4，包括 ConfigStore、图形 HIDL/AIDL、Composer 资源和两个 HWC 适配器。`vendor.img` 在固定 SDK 包内独立分区，离线读取并保留 NOTICE。正常显示仍走自研 HWC2；旧 HWC1 适配库被替换不意味着运行了 HWC1。Composer 2.1 和 Allocator 2.0 服务入口仍来自兼容样本。

## 复现

沿用[平台 Binder 构建依赖](2026-12-31-m5-platform-binder.md)和[SDK 缓存](2026-12-31-m5-sdk33-runtime.md)。额外需要 JDK、dexlib2 2.5.2 和 Guava（本机 Debian `libsmali-java`、`libguava-java`；其他位置用 `DEXLIB2_CP` 指定绝对路径）。下列命令在 `gfxprobe/` 下执行，假定宿主 APK 和客体应用已按[构建说明](../gfxprobe/README.md)准备好，浏览器使用既有的私有 WebMonkey 导入。

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build_activity.sh home
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py "$serial" --legacy
python3 tests/local_sf/resolver_ui.py "$serial"
```

## 真机结果与剩余依赖

2026-12-31，marble / Android 13，宿主普通应用 `io.androidcontainer.localsf`，Linux UID 10227。只更新宿主私有目录下的客体 ZIP 和隔离测试会话，未重装宿主。所有日志和截图留在忽略目录 `gfxprobe/out/`。

| 场景 | 结果 | 本地记录 |
|---|---|---|
| 默认包冷启 35 秒 | 9 个角色、6 项 HAL、独立显示查询、权限 8 项、HOME、SystemUI 单次启动、phase 1000 和开机广播通过；57 帧、2803 命令。AppSearch 查询成功，普通闹钟实测晚 3 ms（单次值）。 | `runtime33/graphics-boot.log` |
| 显式旧 Binder 和 DNS | WebMonkey PID 24211，4 条地址，20 个客体 PID 全部退出。 | `local/resolver-20261231-151629/` |
| 恢复默认公开 Binder 和自研 DNS | WebMonkey PID 26004，4 条地址，旧监听关闭，20 个客体 PID 全部退出。 | `local/resolver-20261231-151714/` |

三次均核对解包后的 93 条路径和 Camera 顺序；旧模式按旧 Bionic 摘要核验。浏览器截图可见 `https://example.org/` 的中英法正文和三键导航，部分其他文字仍缺字。没有重新验证全部桌面交互和多任务。

**仍非独立系统镜像。** 下一步优先去掉定制 `libinputreader.so`：直接替换成 SDK 版本会在 EventHub 因缺少 `CAP_BLOCK_SUSPEND` 退出，应当用自有输入源接入公开实现，保持普通应用权限。`libandroid_servers.so` 仍含电源和网络适配，`framework.jar`、`services.jar`、SystemUI、部分网络模块和 HAL 仍依赖原样本。启动日志还有 KeyChainService、DownloadsProvider 缺失以及客体 `com.android.shell` 启动失败。93 是核验路径数，不是清除私有依赖的百分比。

# Android 启动优化、虚拟机快照与 AVF 边界

核对日期：2026-12-11。只用 Google Android Developers / AOSP 官方文档和 Android 13 AOSP 源码。此证据用于区分容器冷启、常驻返回、VM 状态恢复；不代表本项目运行实测。

## 一手来源

| 来源 | 本次核对内容 | 能证明什么 | 不能证明什么 |
|---|---|---|---|
| [Android Emulator snapshots](https://developer.android.com/studio/run/emulator-snapshots) | Quick Boot 保存并恢复 AVD 的整机状态，包含 OS 设置、应用状态、用户数据；首次仍冷启；页面称后续可快至冷启的 10 倍；system image、配置或 Emulator 改动会使快照失效 | Emulator 快启是整机快照恢复，语义类似从睡眠恢复，不是重新跑一次完整开机 | 不能把这个倍数外推到两仪或普通 Android App；也不能证明 Twoyi 使用同一快照机制 |
| [Android Emulator command-line](https://developer.android.com/studio/run/emulator-commandline) | `-snapshot` 恢复先前运行状态；`-no-snapshot-load` 强制冷启；加载时系统、用户数据、SD 卡会回到快照时的内容 | 快照恢复会恢复运行态与数据态，并有状态回滚语义 | 不能证明 app-hosted 同内核 guest 可用相同接口做进程树 checkpoint |
| [AOSP Android 13 `SystemServer.java`](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android13-platform-release/services/java/com/android/server/SystemServer.java) | 初始化 `SystemServerInitThreadPool`；`WaitForDisplay` / `PHASE_WAIT_FOR_DEFAULT_DISPLAY` 位于 PackageManager 启动之前；源码含 `StartPackageManagerService`；Zygote preload 等特定工作提交到线程池 | SystemServer 已有选择性并发路径；默认显示器是 PackageManager 启动前置条件 | 不能据此把所有 framework 工作并行化；更不能直接证明两仪旧版的私有改动 |
| [AOSP Android 13 `SystemServiceManager.java`](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android13-platform-release/services/core/java/com/android/server/SystemServiceManager.java) | `startBootPhase()` 按服务列表逐个调用 `onBootPhase()`，并记录各项用时 | boot phase 回调存在有序串行路径，服务间依赖需保留；可以逐项计时找慢项 | 不能说 system_server 所有启动工作都单线程；SystemServer 另有明确的 init thread pool |
| [AOSP boot time optimization](https://source.android.com/docs/core/perf/boot-times) 与 [AOSP init README (Android 13)](https://android.googlesource.com/platform/system/core/+/refs/heads/android13-platform-release/init/README.md) | 官方建议先分析 I/O / wait，並行化无依赖工作，尽早启动关键服务，将非关键工作延后；提供 bootchart、systrace、`ro.boottime.*` 计时信息 | 可复用的优化流程是 trace → 找关键路径 → 只并行无依赖项/延后非关键项 → 重测 | 文档中的旧设备毫秒收益不能直接移植到当前 guest 或当前设备 |
| [AVF app API README](https://android.googlesource.com/platform/packages/modules/Virtualization/+/refs/heads/main/libs/framework-virtualization/README.md) 与 [Microdroid](https://source.android.com/docs/core/virtualization/microdroid) | App API 用于配置 Microdroid VM 和运行 app payload；API 是 `@SystemApi`，需受限的 `MANAGE_VIRTUAL_MACHINE` 权限；Microdroid 不包含 SystemServer、Zygote、Graphics/UI、HAL | AVF 当前不是普通第三方 App 可直接交付的完整 Android 容器/桌面路径 | 不证明所有 OEM 或未来平台都永远不会提供更宽能力；也不排除预装/特权产品形态，但那超出本项目约束 |

## 对自研快启的结论

- 【已证，公开官方实现语义】Quick Boot 把“极快”建立在保存并恢复整台 AVD 的运行状态上；第一次冷启动和后续恢复是不同路径。
- 【已证，Android 13 AOSP】guest 需要尽早提供默认 display；SystemServer 在 PackageManager 启动前显式等待这个 boot phase。对本项目来说，renderer/display endpoint 的就绪可能是 guest framework 的硬门槛，不能仅优化 launcher 或 Agent。
- 【已证，Android 13 AOSP】系统服务 boot phase 回调按列表串行执行；SystemServer 确有另行选择的后台初始化线程池。可借鉴的是测出耗时与依赖后，把已证明独立的任务并行化，而不是全局并发启动服务。
- 【已证，AVF 官方 API 范围】普通发行 App 没有可据此启动完整 Android 13 并恢复其整机快照的现成 AVF 路径：AVF app API 权限受限，Microdroid 也不是完整 Android framework。
- 【推断，结合旧 Twoyi 0.5.4 App 源码】在现有“不 root、不提供 su、不做宿主深度 hook、普通 App 外壳”约束下，最现实的快路径仍是 guest 与宿主 runner/renderer 进程未退出时只重绑 Surface；进程被回收后的冷重启必须另计，不能承诺同一速度。
- 【未验证】App 内冻结/恢复包含 Binder、Unix socket、eventfd、Surface/GPU 和多进程依赖的 guest 进程树是否可行、是否安全，现有材料没有实现或验证证据。不能把“保存内存页”简单等同于 Quick Boot。

## 下一步测量设计

用宿主 `CLOCK_MONOTONIC` 或等价单调时钟记录 runner 进入、guest init/属性服务、Binder ready、默认 display ready、zygote、system_server 关键 boot phase、Home 首帧、输入响应和 Agent 首次成功操作。Android `ro.boottime.*` 以宿主内核启动以来的 `CLOCK_BOOTTIME` 为时间基准；在容器中不能直接当作“本次 guest 启动耗时”。每个 trace 同时记录 rootfs 是否已解包、页缓存冷热、guest PID/宿主进程是否驻留、renderer 是新建还是 Surface rebind。

旧源码显示 renderer 和输入端点先异步启动，随后直接 spawn init，没有等待 ready 的屏障；这证明动作有重叠，不证明它们实际并行耗时或一定无竞态。需用启动 trace 验证瓶颈，并确认 guest 的默认 display 等待没有吞掉 renderer 端启动时间。

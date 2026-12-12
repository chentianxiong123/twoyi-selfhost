# Android 13 guest 依赖分级与替换边界

> 2026-12-11。离线核对记录。
> 证据来自本机保存的静态候选清单、Android 13 启动记录和 AOSP 对照；清单本身注明不是完整源码修改列表。凡是由字符串/NEEDED 推出的结论，都只写成候选或推断。

## 1. 结论

【已证，静态】现有两仪 Android 13 guest 的启动闭包至少包含四类接口：

1. ELF/linker 早期加载和 guest 路径视图；
2. virtual Binder 和服务管理；
3. display/input/gralloc/HWC/Vulkan 的宿主端点；
4. framework 的 bringup-minimal、无 mount namespace、无网络和控制服务分支。

【已证，静态】这些接口分别出现在 init、bootstrap libc、libbinder、libinputreader、Twoyi gralloc/HWC/Vulkan 和 framework/services.jar 中；不能把它们都归入“图形”或“Binder”。

【推断】自有 runner 首个目标不是替换所有 Twoyi 二进制，而是先满足 P0/P1 的 linker/路径/exec，再把这些 guest 端点逐个接到自己的宿主服务。没有必要在第一刀同时重写相机、网络、音频和 Agent 控制。

【未验证】候选清单没有证明每一个字符串对应的分支都会在启动中执行；下面的“必需”表示启动闭包候选，仍需 init 日志和服务 ready 证据确认。

## 2. 分级表

| 级别 | 组件/证据 | 为什么列在这里 | 自研替换策略 | 状态 |
|---|---|---|---|---|
| P0 | system/bin/init、bootstrap libc/linker、/system/lib64 基础依赖 | init 是 guest 入口；13 linker/libc 直接执行 AArch64 syscall，并建立自己的 TLS | 自有 runner 先承接；guest 端先保留 | 入口静态已证；承接未验证 |
| P0 | virtual Binder：libbinder 的 virtual_binder_*、/dev/vbinder、servicemanager/hwservicemanager | zygote、system_server 和 HAL 的服务发现/事务前置 | 第一阶段保留 guest virtual Binder；宿主端点另写 | guest 端静态已证；事务未验证 |
| P0/P4 | 默认 display：init 中的 /dev/twoyi-display、HWC/gralloc、libinputreader | AOSP 13 SystemServer 在 PMS 前等待默认 display；输入服务也读取 Twoyi socket | 先做可测的共享缓冲/输入端点；再对齐完整 HWC/GFX | 端点候选已证；首帧未验证 |
| P1/P2 | 路径与 HAL socket：bootstrap libc 的 kTwoyiHalSocket、APEX/system 软链、/data 与 /vendor | linker 早期打开路径和 HAL 通道不能走宿主根 | rootfd/软链解析和 exec-state 优先；保留 guest 路径布局 | 结构候选已证；完整路径未验证 |
| P4 | framework.jar/services.jar 的 bringup-minimal、no-mount-namespace、no-network 字符串和 TwoyiBootCompletionPolicy | framework 已预留容器能力缺口与启动策略；可能决定哪些服务等待/跳过 | 保留现有 framework，逐项记录 ready；不要由字符串直接删服务 | 静态候选已证；执行分支未验证 |
| P4/P5 | TwoyiControlService、TwoyiDisplayCutout、TwoyiOfflineNetwork* | 控制、显示适配和网络策略是两仪定制面，不是完整 Android 通用底座 | 首先写兼容对端，后续再定义自己的 Agent API | 类/字符串静态已证；协议闭环未验证 |
| P5 | audio.primary.twoyi、camera.twoyi、camera.twoyi.jpeg、sensors.twoyi | 真实硬件缺失时的可选 HAL；相机/音频并非桌面最小闭环的第一证明 | 初期允许禁用或 stub，但必须确认 system_server 不等待其 ready | 文件/依赖静态已证；可延后性未验证 |
| P5 | vulkan.twoyi、libandroidemu、libtwoyi_gralloc、/dev/socket/twoyi-gfx-buffer | GPU/gfxstream 和 buffer/fence 传输；已有 0.7.5 minor/指纹差异 | 共享 RGBA CPU buffer 先验显示；之后做 gfxstream 版本契约 | 依赖/端点静态已证；协议未验证 |

这里的“可自写”不等于已经有可运行实现；它只表示现有证据没有要求继续依赖两仪私有代码。真正的依赖必须在 P0–P5 逐层证明。

## 3. 逐项证据与限制

### 3.1 init、Binder 与 display

【已证，静态候选清单】system/bin/init 的依赖和字符串包含 /dev/twoyi-display 及 twoyi-restorecon-app-data；servicemanager 依赖 libbinder；system/bin/vold 的字符串明确说明 guest 没有 netlink uevent socket。它们证明镜像为宿主能力受限环境做过定制，不证明启动顺序已经完整恢复。

【已证，AOSP 静态对照】Android 13 SystemServer 在 PackageManager 之前等待默认 display；因此 P4 不能只看 system_server 日志，必须记录 display ready 的时间点和来源。

【推断】第一枚显示实验可以只验证 guest 写一帧到宿主 Surface，但只有 SurfaceFlinger/HWC/BufferQueue 真实跑通后，才算 P4 的默认 display 通过。

### 3.2 Framework 的 bringup-minimal

【已证，静态候选清单】services.jar 中有 bringup-minimal: enabled、peripheral services unavailable、no-mount-namespace、no-network、webview-relro-deferred 等明文；同时有“保留 real SensorService 用于 WMS/Display native sensor lookup”的说明。

【推断】不能见到 unavailable 就统一返回成功或删除服务：SensorService 可能仍是 WMS/Display 的启动依赖；网络不可用也不代表所有非网络任务可跳过。应把每个分支对应到 init 服务、system_server boot phase 和实际阻塞点。

### 3.3 输入、相机和 GPU

【已证，静态候选清单】libinputreader 含 Twoyi input socket 的 partial event/read failure 字符串；hwcomposer.twoyi 依赖 libtwoyi_gralloc 并引用 /dev/twoyi-display；vulkan.twoyi 依赖 libandroidemu，libtwoyi_gralloc 还引用 /dev/socket/twoyi-gfx-buffer。

【推断】输入端点和默认 display 属于 P4/P5 的硬依赖；相机和音频可在桌面首帧之后按需接入，但必须以服务不阻塞为通过条件。GPU 不能仅凭 libandroidemu 存在就认为宿主可直接复用，尤其已知 0.7.5 host 与 13 客户端 minor/指纹不同。

## 4. 替换顺序

    自有 runner
      → 13 bootstrap/runtime linker + rootfs 路径
      → init second_stage / virtual Binder / servicemanager
      → 可测的默认 display + input
      → zygote / system_server / bringup-minimal 分支
      → TwoyiControlService 兼容对端
      → gfxstream、camera、audio、network 的逐项替换

【推断】如果 P1/P2 的路径和 exec 未通过，分析 HAL 没有判别力；如果 P4 的默认 display 或 Binder 未通过，控制协议和 Agent API 也不能证明完整 guest 可用。

## 5. 证据索引

- 候选清单：loader-evidence/graphics-control/guest13-custom-boundaries-selected.txt。
- 13 启动依赖：2026-12-10-Android13移植依赖与自主底座开工门槛.md、web-evidence/2026-12-11/aosp13-SystemServer.java。
- P0–P5 接口表：2026-12-11-自研运行层接口契约矩阵与P0验收表.md。


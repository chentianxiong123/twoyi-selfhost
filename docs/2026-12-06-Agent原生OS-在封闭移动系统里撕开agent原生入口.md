# Agent 原生 OS：在封闭移动系统里撕开 agent 原生入口

> 定位文档 · 2026-12-06
> 一句话：**不做 App，做入口层。手机厂商把系统封死了，我在里面撕开一个自己能控制的系统，让 AI agent 原生地跑在这个新入口里。**

---

## 一、命题

### 1.1 我真正要做的东西

不是"一个能跑安卓的 App"，是 **Agent 原生操作系统**——一个运行在封闭移动系统内部、以 AI agent 为第一类居民的新入口层。

| 层 | 是什么 | 谁做的 |
|---|---|---|
| 外壳（合规） | 一个中性的"安卓环境/沙箱"，能上架、能发行 | 我 |
| 底座（容器） | 撕开封闭系统的手段，轻量、秒开 | 两仪已验证，引擎现成 |
| **内核（原创）** | **agent 原生：agent 能原生感知/操作/调度这个系统** | **我，两仪没做** |
| 入口价值 | 谁掌握 agent 原生入口，谁掌握下一代自动化分发 | 我 |

### 1.2 为什么是现在

- 手机系统封闭、闭源、锁权限 → 自动化被厂家卡死。
- 直接做 AI 产品碰红线、发不出去；做"虚拟机/沙箱"是中性工具，**能光明正大发行**。
- 表里两层：外壳中性合规（能上架），内核 agent 原生（成平台）。这是唯一能同时满足"可发行"和"平台级"的结构。

### 1.3 梦想

Agent 原生 OS 是新时代的流量入口、自动化入口。完整虚拟机是最差解（重、慢、秒开不了、还要编译），容器才是对的底座。

---

## 二、可行性底座（两仪三版调研结论）

> 详细分析数据见同目录 `2026-12-05-两仪Twoyi项目参考-三版本解包与混淆分析.md`。这里只留决策相关的结论。

### 2.1 三版产物（都在 win11 桌面）

| 版本 | 系统 | 引擎 libtwoyi | 关键 |
|---|---|---|---|
| 0.5.4（2022 冻结，开源壳） | 8.1 | **541 KB** | 壳层源码全在，可自编 |
| 0.7.5（2026 最新 Android） | 8.1 | **9.8 MB** | 内含 AOSP13 gfxstream Vulkan 栈 |
| 1.5.0（iOS） | **13** | Mach-O 478 MB | 自带 TwoyiBrowser；system.erofs 1.07 GB |

### 2.2 机制（已读透源码 + 二进制，2026-12-06 修正）

```
Render2Activity → RomManager.extractRootfs（7z 解到 dataDir）
  → createLoaderSymlink: dataDir/loader64 → 软链到 libloader.so
  → Renderer.init → lib.rs: Command::new("./init")
        .current_dir("rootfs").env("TYLOADER", loader_path).spawn()
图形：goldfish GLES(8.1) / gfxstream vulkan-cereal(13)
输入：自建 evdev 节点 rootfs/dev/input/{touch,key0}（不是 uinput！名字 vtouch/vkey）
IPC：abstract LocalSocket "TWOYI_SOCK" (SEQPACKET) + TwoyiStatusManager
装App：容器内 adbd + libadb.so connect localhost:22122 → adb install
```

**★ 隔离机制真相（分析 libloader.so 导入符号确认）**：
- **不是 namespace**（无 unshare/clone syscall）
- **不是 chroot/pivot_root**（无 chroot/pivot_root syscall）
- **不是 proot ptrace**（无 ptrace）
- libloader.so 只导入 17 个 libc 函数：dlopen/dlsym/open/read/mmap/mprotect/memcpy...
- **真相 = ELF 解释器劫持（改 PT_INTERP 指向定制 ld.so）+ 库加载路径重定向**
- guest 进程共享宿主内核/根/网络/uid，唯一"隔离"是库/文件从哪加载被 loader 改写
- 源码全程 `FLAG_NON_ROOT_SHELL`，仅需 INTERNET 权限——**无 root，所以不可能有 namespace/chroot，你的直觉完全正确**

### 2.5 技术学名（调研确认）

两仪这种技术有正式学名：**Fakechroot / ELF interpreter hijacking（ELF 解释器劫持 + 库路径 interposition）**。

- GNU Guix 2020 工程博客即用此技术（fakechroot engine）：改 ELF 的 PT_INTERP 段 → 预加载库 → 劫持 libc open/stat → 翻译路径
- 搜 `fakechroot` / `PT_INTERP` / `ld.so interposition` 有成熟开源实现可抄
- 比纯 fakechroot(LD_PRELOAD) 更底层：两仪用 TYLOADER 传定制 ld.so，在 linker 层劫持

**技术谱系（慢→快）**：
| 学名 | 机制 | 代表 | 性能 |
|---|---|---|---|
| ptrace FS virtualization | ptrace 拦所有 syscall | proot | 最慢 |
| Fakechroot/LD_PRELOAD | 劫持 libc 函数 | fakechroot | 中 |
| **ELF interp hijacking（两仪）** | 改 PT_INTERP 定制 ld.so | **两仪 libloader** | 快 |
| user ns + pivot_root | 内核 namespace | bubblewrap | 快(需内核) |
| chroot | 内核 syscall | 传统 | 快(需root) |

### 2.6 控制方式 × 三版（agent 对接用）

| 方式 | 0.5.4(2023) | 0.7.5(2026) | 13(iOS) |
|---|---|---|---|
| ADB(adbd) | ✅ | ✅(30处twoyi) | ❌ |
| su | ✅真root | ❌删 | ❌ |
| UiAutomator | ✅ | ✅ | ✅ |
| app_process64 | ✅ | ✅ | ✅ |

- 作者演进：2023给root → 2026去root走受控接口(TwoyiControlService+UiClient+seccomp+虚拟uid)
- **我选无su路线**：合规、可上架、agent 用 UiAutomator+ADB+ControlService 足够
- 深度hook/su 碰都别碰（上架红线）

### 2.7 AOSP 改动范围（外科手术式，非魔改）

- **0.5.4(2023) framework twoyi类=0**（几乎原版AOSP 8.1，适合复刻起点）
- **0.7.5(2026) framework twoyi类=14**（TwoyiControlService/TwoyiNativeDaemonConnector/TwoyiHostNetworkMirror/TwoyiWifiClient/NetdService$TwoyiNetdService...）
- 13 services.jar=78处（TwoyiControlService/TwoyiOfflineNetworkManagementService/TwoyiBootCompletionPolicy）
- 改动都是可读dex，非native黑盒；agent原生层可直接改这些类
- **共享内核确认**：TwoyiHostNetworkMirror/TwoyiWifiClient$HostCellularListener 直接监听宿主网络

**作者几乎零防护**：无加壳、无字符串加密（13098 条明文）、无控制流平坦化、无反调试；连编译路径 `/data/twoyi-13/device/generic/vulkan-cereal/` 都原样留着。唯一"加固"是 0.7.5 把 6 个 JNI 入口改成运行时 RegisterNatives——跟一遍注册表即可拿到全部入口。

### 2.4 三版差异要点

| 维度 | 0.5.4 | 0.7.5 | 1.5.0 iOS |
|---|---|---|---|
| 系统 | 8.1 user | 8.1 user | **13 userdebug/test-keys（可改）** |
| init | TYLOADER+loader64 | +seccomp broker+虚拟UID/GID | 标准两阶段+虚拟身份+`init.twoyi.rc` |
| 图形 HAL | hwcomposer.twoyi | hwcomposer.twoyi | **vulkan+gralloc+hwcomposer 三个 twoyi HAL** |
| 秒开 | — | — | **3 秒（AOT 预翻译）** |

---

## 三、我的技术选型（结论）

| 决策 | 选择 | 理由 |
|---|---|---|
| 底座 | **容器（两仪路线），不用完整虚拟机** | 轻、秒开、免编译；完整 VM 是最差解 |
| 引擎 | **用现成 0.7.5，不自研** | 我发行的是入口层，不是引擎 |
| 系统 | **13 rootfs（已在手，userdebug 可改）** | 现代安卓是 agent 跑 app 的前提 |
| 秒开 | **重点打磨，命门** | agent 反复起停，入口体验靠这个 |
| agent 原生层 | **我原创，核心护城河** | 两仪只做通用容器，没做 agent 原生 |
| 合规 | **外壳中性（沙箱/环境），内核 agent 原生** | 唯一能上架 + 成平台的结构 |

### 3.2 启动流程取证（init.twoyi.rc，决定能不能跑起来）

```
# 文件头注释（作者原话）：
# Independent twoyi userspace. Real guest services; no Android-host broker.
# Boot sequence directly migrated from the hash-locked working RC reference.

on early-init:
    mkdir /dev/hwbinder /dev/vbinder
    chown system /dev/twoyi-display
    setprop debug.sf.nobootanimation 1     # 关开机动画=秒开关键
    setprop ro.twoyi.ui_profile core       # 真 SystemUI，非替身
    pm.dexopt.* = verify                   # 解释器优先，不做假 dexopt

服务启动顺序（全部真 AOSP 服务）：
    twoyi-binder-manager  = servicemanager /dev/vbinder   ← 虚拟binder先起
    twoyi-hwservicemanager = hwservicemanager
    twoyi-system-server   = app_process64 --start-system-server
    twoyi-surfaceflinger / twoyi-composer / twoyi-allocator
    vold / twoyi-installd / logd
    HAL: gnss/vibrator/camera/keymint/audio/codec2/sensors（各自 vendor .rc）
```

**关键结论**：13 的 twoyi 是**真 guest 服务栈**（作者强调 no host broker），所有系统服务都是标准 AOSP，只是把 binder 换成 `/dev/vbinder`（虚拟驱动）、显示换成 `/dev/twoyi-display`。这意味着复刻/组装时**不需要重写任何系统服务**。

### 3.3 明确不做（省 80% 工作量）

- ❌ 不复刻引擎（binder / gfxstream / 秒开定制都是两仪的私有资产，不是我的活）
- ❌ 不编译 AOSP（13 rootfs 现成，改文件 + 打包即可）
- ❌ 不追作者的其他方向（iOS-on-Android、Web/WASM 与我无关）

---

## 四、下一步行动（开机即做）

### 第一优先：验证底座能不能拼起来（2 天出结论）

```
用 0.7.5 Android APK 的引擎 + 手上的 13 rootfs，
看能否直接导入并跑起来。
```
- 通了 → 底座成立，全力做 agent 原生层。
- 不通 → 再评估要不要碰 binder（最后一道 gate）。

### 之后：agent 原生层设计（我的原创部分）

- agent 控制面：起停容器 / 注入操作 / 读屏 / 循环
- 秒开优化
- 合规产品外壳

---

## 五、未解之谜

- [x] ~~**binder 通道**~~ **已解（2026-12-06）**：作者没手撸 binder，直接用 **AOSP 自带虚拟 binder 驱动**。`libbinder.so` 导出 `virtual_binder_open/ioctl/mmap/setup_polling/driver_main`；`servicemanager` 跑在 `/dev/vbinder` 上（`service twoyi-binder-manager /system/bin/servicemanager /dev/vbinder`），system_server 无感。**binder 是 AOSP 开源组件，不是私有黑盒——最后一道 gate 消失。**
- [ ] 0.7.5 引擎能否吃 13 rootfs（第一优先验证项）。
- [ ] `ro.boot.init_rc=/system/etc/init/hw/init.twoyi.rc` 内容未读。
- [ ] 秒开在 13 上能否复现（8.1 的 1 秒是深度定制，13 无此定制）。

---

## 六、一句话收尾

两仪证明了"在封闭系统里撕开一个新系统入口"可行，还把技术底座（引擎 + rootfs + 没设防的实现）留给了我。我要做的不是复刻它，是在它撕开的口子里，长出 **agent 原生** 这一层——那是两仪没做、而属于我的东西。

---

## 七、性能与路径（2026-12-06 补充）

### 7.1 性能比较【未验证，无同设备基准】
不列绝对性能排序，也不把“两仪比 proot 快 5–20 倍”写成结论。机制层面，动态 linker 路径劫持可以避免 proot 对部分系统调用做 ptrace 跟踪；两者处理范围不同，不能单由此推出 Android 启动端到端速度。
- 纯 Termux（bash/git/python）运行的是宿主 Android ELF，与启动完整 guest Android 的负载不同，不直接作同负载性能比较
- 定位不同：Termux 给命令行，两仪给完整 Android GUI 系统

### 7.2 路径纯净化（agent 可移植性关键）

现状：guest 路径带前缀 `/data/data/io.twoyi/rootfs/system/...`，暴露宿主包名。

**能变纯路径（`/system/bin/sh`），且两仪天然适合**：
因为它就是伪造文件系统视图，改 loader 重定向表即可：
1. libloader.so：路径重定向表（`/system`→rootfs相对路径）—核心，闭源需逆/重编
2. lib.rs/input.rs：硬编码 `/data/data/io.twoyi/rootfs/...` 改纯路径
3. 打包：rootfs 固定挂载点

**对 agent 的意义**：agent 脚本写 `cd /data/local/tmp` 就能跑，不依赖宿主包名 → 可移植。Termux 给不了这个（它没伪造层）。

### 7.3 更优解：两仪思路的 proot

用 ELF 劫持重做 proot = "只劫持动态链接库路径的快速容器"：
- 【推断，未测】动态链接 guest 路径视图可能减少通用 ptrace 跟踪的部分开销；端到端收益尚未测量，静态链接、直接 syscall 与 exec 需分别验证
- 能力窄：只管动态库加载，静态链接程序劫持不到
- 对 bash/python 等动态链接程序是否够用，取决于 syscalls、TLS、exec 和共享库 ABI，尚未验证
- **可能是比两仪还轻的 agent 底座**：不要完整 Android，用 fakechroot+ELF劫持做快速 Linux 用户态容器

关键词：`fakechroot` + `PT_INTERP` + `ld.so interposition`，有 GNU Guix 现成实现。

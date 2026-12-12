# 不编译 AOSP 的独立 Android 13 底座与启动适配

> 目标：做自己的免 Root Android 运行环境与 Agent 原生入口。本文最初建立于 Debian 关闭时；现已恢复 SSH，并完成已有两仪 13 镜像的静态清点与原包核对，见 §12。Waydroid OTA 仍未下载；未启动 Android guest。各节“未 SSH”等描述保留为当时批次的范围记录。
> 【已证】限定为实际保存并读取的代码/元数据；项目设备自述另注明“第三方报告，未独立复现”。设计选择为【推断】，未运行的能力为【未验证】。

## 1. 当前判断

【已证，官方元数据】Waydroid 有 LineageOS 20 / Android 13 的 `waydroid_arm64_only` VANILLA system 与 MAINLINE vendor 预制镜像，来源不依赖两仪的 APK、ROM 或私有握手。

【已证，公开实现与第三方报告】固定 Wayondroid 提交含 rootless 专用的 rootfs 准备、用户态运行层、Binder broker、Wayland/音频服务和少量 guest shim；其文档报告启动 Waydroid Android 13 到锁屏、Launcher 和 Settings。报告使用 debuggable 空包的 `run-as` 环境，不是本项目复现，也不是普通 non-debuggable 发行 APK 已通过的证明。

【推断，值得优先验证的独立路线】我们可以使用上游已经适配过容器的 Android 13 预制用户空间，再做自己的运行层、宿主能力桥与有限 guest overlay，不需要自己编译整套 AOSP，也不需要继续追两仪全部私有 ABI。这里复用的是公开 Android 发行基础；我们仍要实现进程/路径语义、Binder、显示和 Agent 控制面。

【未验证】所选镜像与运行层的实际组合、完整 Bionic/Framework 启动、普通 App 发行条件、图形稳定性、Agent 操作、冷启动耗时。当前只能说独立 guest 的公开来源与适配参照找到了，不能说成品底座已跑通。

## 2. 资源拓扑与固定版本

| 对象 | 固定版本 / 保存位置 | 能证明什么 |
|---|---|---|
| 官方 OTA | `web-evidence/2026-12-11/waydroid-arm64-only-{system,vendor}-ota.json` | 公开预制产物及 URL、长度、摘要字段存在 |
| 官方下载器 | Waydroid `a1a1936a7ed74e1537deeb3420302997869d8a4d`；`waydroid-ota-images.py` | OTA `id` 用作 ZIP 的 SHA-256 对比 |
| 官方容器补丁 | vendor `4dced17d9528ba07f6a6eab11b78a8ed38a36067`；`source-evidence/waydroid-vendor-4dced17d/` | Android 13 init/Zygote 的上游容器适配方向 |
| rootless 参照 | Wayondroid `99f64b19a62500f03ee3b82175fe06ebcf54299c` | rootfs 准备、运行层/服务组合和设备自述 |
| Framework 超时 | AOSP `android-13.0.0_r1`，保存的 `aosp13-ProcessList.java` / `aosp13-LmkdConnection.java` | 缺少 lmkd 连接时有最长 3000 ms 的等待调用 |

源码阅读范围与哈希分别在 vendor 的 `selected-source-index.json`、Wayondroid 的 `rootless-guest-source-review.json`、`aosp13-lmkd-source-index.json` 和 `waydroid-ota-downloader-source.json`。没有全仓审计。

### 2.1 产物候选冻结

【已证，获取到的频道元数据】

| 用途 | 文件 | ZIP 长度 / SHA-256（来自频道，未下载复算） |
|---|---|---|
| 最新列出的 system | `lineage-20.0-20260927-VANILLA-waydroid_arm64_only-system.zip` | 733009660 字节；`a7806741ea8ca5be917d0c66b031d97a60abb7a95031ca5b35c40620b6273ccd` |
| 最新列出的 vendor | `lineage-20.0-20261022-MAINLINE-waydroid_arm64_only-vendor.zip` | 77356908 字节；`b634f6376cd20accfa835a78381e16f076057f8ca9a538a17282f25af04b44cc` |
| 同日期实验候选 vendor | `lineage-20.0-20260927-MAINLINE-waydroid_arm64_only-vendor.zip` | 77357342 字节；`bd502c53ada5019e0fad3beb6feb248ce45c9ea500870f4725e0d12624baef0a` |

频道：[system](https://ota.waydro.id/system/lineage/waydroid_arm64_only/VANILLA.json)、[vendor](https://ota.waydro.id/vendor/waydroid_arm64_only/MAINLINE.json)。下载 URL 原样存在本地 JSON。官方固定下载器 `sha256sum` 与 `get/validate` 明确把 ZIP SHA-256 和 `id` 比较；这里没有执行下载器，也没有验证 ZIP 内容。

【推断】首次独立 guest 实验可先冻结同日期 system/vendor 组合，减少变量；日期相同不能证明 ABI 匹配，也不知道它是否与外部报告使用的镜像完全相同。候选和这些限制均写入 `waydroid-arm64-only-candidate-lock.json`。

## 3. 不编译 AOSP 如何成立

【已证，官方保存补丁全文】官方 vendor 的 `waydroid-patches/base-patches-33/` 已有以下适配：

| 补丁范围 | 实际改动 | 对自己的实现意味着什么 |
|---|---|---|
| `system/core/0001` | init 跳过多项内核挂载/SELinux 建立与转换；修改容器启动入口及属性检查 | guest 不是任意原厂手机的 system.img；上游已经改过关键原生程序 |
| `system/core/0002` | mount_all 跳过实际 fstab 挂载，推进已挂载的非加密状态 | 不要求普通 App 完成真实分区挂载 |
| `system/core/0008` | 建 process group 失败不再使对应启动路径 fatal | guest 与宿主 cgroup 特权分离 |
| `system/core/0015,0016` | 最后导入 `/vendor/waydroid.prop`；不自行挂 binderfs | 有可覆盖配置入口，Binder 由承载端提供 |
| `frameworks/base/0001` | 注释 guest SELinux setcontext、system_server setcon、seapp 初始化 | 不是在宿主设置 permissive；普通 App 的真实宿主边界仍在 |
| `frameworks/base/0004` | 关闭一部分按 SELinux 隔离 app 数据目录的路径，保留 JIT profile 处理 | guest 内隔离语义需要另行核对，不能称等价原厂 Android |
| `frameworks/base/0024` | 修复 capability 掩码 Java int→long 扩展 | Linux 容器适配也包含 Zygote 细节 |

【已证，范围限制】固定 vendor 源码提交晚于上述 OTA 产物日期。已读补丁能证明公开的上游适配方案，尚不能证明每个补丁逐项进入某枚 OTA；需镜像 build provenance 或二进制对照。`BoardConfigExtra.mk` 只有额外目录/策略配置，不能用它单独证明镜像 APEX 展平；后续 §9 已在官方 device 固定源码 `BoardConfig.mk:25` 找到 `TARGET_FLATTEN_APEX := true`，补上配置证据，指定 OTA 的目录和有效属性仍未核对。

【推断】“不编译 AOSP”在此路线中的含义是消费这些预制用户空间产物，另用 NDK 等工具编译少量自有 runner/bridge/shim，并在提取树上生成 rc/prop/链接。它不意味着把任意 ROM 改几个设备路径就能启动。

## 4. rootless 适配的具体账单

【已证，固定源码】主要入口为 `app/src/main/cpp/rootless/rootless_prep.cpp`，编排在 `rootless_instance.cpp`。

| 项目 | 代码与处理 | 边界 |
|---|---|---|
| 镜像部署 | `rootless_prep.cpp:390` 起，提取 system/vendor ext4；stamp 命中不重提取 | stamp 是大小/mtime，非内容摘要；镜像变化会删除候选的 data，不能照搬该更新行为 |
| APEX 与会话 | `:416` 起把已展平 `/system/apex` 连到 `/apex`；清理上次 properties/socket/会话状态 | 尚未核对实际所选镜像目录与链接内容 |
| ARM64-only | `:451` 起处理 abilist、zygote64、32 位专属服务/VINTF；缺实际 IOmx 服务时删除声明 | 删除声明不提供对应媒体/相机能力 |
| lmkd | `:480`、rc override；自有小服务接优先级/计数，按预算与内存压力回收 guest App | `statm` 的 resident-shared 只是近似统计；没有获得宿主 lmkd/cgroup 特权 |
| 共享存储 | guest vold 专用 LD_PRELOAD shim 配合逻辑 bind 视图 | FUSE_INIT/挂载兼容处理不是完整 FUSE/MediaProvider 存储权限实现；不修改宿主 vold |
| 图形缓冲 | 包装原 gralloc，按 16 行补齐分配高度；可选 gfxstream Vulkan HAL | 软件渲染溢出规避不等于 GPU 产品性能完成 |
| HAL/服务等待 | 覆盖 statsd、bugreport keychord；传感器 stub；按镜像处理音频/媒体声明 | 必须逐项核对 Framework 是否依赖，不能广泛返回成功 |
| 首次数据与网络 | 首次 appops seed 避免该 Lineage SystemUI 空返回崩溃；静态 Ethernet 配置 | 这是该发行版的兼容措施，不是通用 AOSP 必要条件 |
| 设备与路径 | Binder 软链、pty、受限 dev 视图、guest cwd、抽象 socket 前缀与 proc 身份 | 都由自己的运行层持续维护，单次 ELF 映射不会自动提供 |

【已证，编排】`rootless_instance.cpp:304–325` 启动 binderd、Wayland、Pulse 和可选 GPU 服务；`:350–378` 以 runner 进入 `/system/bin/init second_stage`。rootless 路径的 `-b` 是运行层的逻辑路径绑定；不把项目中另外的特权 `guest_exec`/namespace/chroot 引擎带入本项目。`--all-caps` 是 guest 可见的逻辑能力，不给 App 真实 root/capabilities。

【已证，文档范围】`scripts/rootless/README.md:25–27` 明确测试环境是 code-less debuggable `me.vine.dev` + `run-as`；`docs/rootless-boot.md` 报告 Galaxy S24、Android 17、kernel 6.1、4 KiB、SELinux enforcing。该文档尚列 watchdog、Binder、媒体和 FD 缺口。App 构建文件的 targetSdk37 是源码配置，不能据此宣称设备报告已覆盖该 target 或发行构建。

## 5. 一个能直接拖慢启动的例子：lmkd

【已证，AOSP13 固定源码】`ProcessList.java:359` 定义 `LMKD_RECONNECT_DELAY_MS=1000`；`:1477–1489` 在未连接时发起重连，并调用 `waitForConnection(3 * LMKD_RECONNECT_DELAY_MS)`。`LmkdConnection.java:235–245` 实际等待该超时。`ProcessList.java:1400–1404` 的进程 oom-adj 更新也经过此处。

【推断，受代码支持的性能风险】lmkd 一直不可用时，多次请求可能各自走这段最长 3000 ms 的连接等待。不能把它写成本项目已测得“每次固定卡 3 秒”，也不能把等待简单相加作为整个 boot 的耗时；线程/调用顺序和连接状态需实测。

【已证，协议另一个约束】带回复的 `LmkdConnection.exchange:298–304` 会等待响应；只有接上 socket 而不按命令回复，也不能算兼容服务完成。候选 `vine_lmkd.c:156–190` 至少处理了 PROCPRIO/PROCREMOVE/PURGE、GETKILLCNT、订阅与 UPDATE_PROPS 等。

【推断】极速优化的一项实质工作是补齐 Framework 等待的能力与响应，消掉失败重试/超时；ELF mapper 微基准很快不能代替这项工作。

## 6. 对前轮 seccomp 结论的条件修正

【已证，AOSP13】`Zygote-native.cpp:636–651` 先检查 `gIsSecurityEnforced`，false 时直接跳过安装；`:2401–2403` 用 `security_getenforce()` 初始化这个值。只有实际走安装路径且安装失败，Bionic 的 FATAL 才是对应结果。

【已证，候选源码】`tawcroot/src/proc_shadow.c:365–370,703–743` 为 guest 的 `/sys/fs/selinux/status` 返回 permissive 状态页，为 `enforce` 返回 `0`。官方 Waydroid Zygote 补丁仍保留 `security_getenforce()` 缓存读取。候选另有 `syscalls_control.c:60–99` 的安装请求兼容接受，但不执行 guest BPF。

【推断】若镜像的 libselinux 正常读取该 guest 端点为 0，则 Zygote 会跳过这条安装路径。因此不能仅凭“chroot-ng 返回 EACCES”判定这个容器适配 guest 必然启动失败。

【已证，后续 AOSP13 原码补证，见 §10.3】标准 getter 失败返回 -1，直接转为 bool 是 true；只有返回 0 才满足上述跳过条件。getter 还依赖 libselinux 的 selinuxfs 挂载发现，不能只凭存在一份 enforce 文本作判断。

【未验证】仍未取得所选镜像中实际 libselinux 的完整来源/实现，未运行调用追踪；它是否发现并读取该端点、是否有其他安装者，都需实际记录。两仪 13 的安装行为也未核清。此前“安装失败 FATAL”作为条件事实仍成立，原先遗漏条件的路线判断已修正。宿主的真实 SELinux/seccomp 未被这里的 guest 兼容返回改变。

## 7. 图形分成能出图与产品性能两步

【已证，源码/报告】软件起步路径是 guest ANGLE/lavapipe → Waydroid hwcomposer → `wl_shm` → 自有 Wayland server → 共享帧缓冲。`vinefb_sink.cpp` 做像素复制/换序。这能作为首帧和输入 bring-up 参照，不能代替极速、低功耗目标。

【已证，脚本与补丁】`scripts/gpu/build-gpu.sh` 和 gfxstream Android host 补丁提供 standalone NDK/Meson/Rust 的具体组合：gfxstream backend、Mesa Vulkan HAL、kumquat broker。它不要求整套 AOSP 构建。依赖提交在 `deps/deps.list` 固定；本轮没有下载依赖或编译。

【已证，选段】`display/gpu_presenter.cpp:147–171` 从 resource ID 取 AHardwareBuffer，提交到子 SurfaceControl，setBuffer 的 fence 参数为 -1，并用完成回调写 shown 序号。`docs/rootless.md:177–178` 承认 guest 下一次渲染与 host compositor 间没有 fence，可能撕裂。

【未验证】这个同步协议是否在其他路径充分串行化、guest acquire/release fence 是否贯通、实际首帧与持续帧耗时、缓冲复用是否稳定。写了 Surface 完成回调不能等同图形同步和首帧测量已经闭合。

## 8. 当前可执行顺序与验证结果

【推断，实验顺序】

1. Debian/设备恢复前：固定公开源码、产物候选和适配清单；保留两仪13作为比较 fixture，独立 guest 另立清单，不混用二者 ABI。
2. 恢复后先取冻结的镜像、校验 SHA-256、提取 build 信息/解释器/APEX/HAL；以真实 Bionic 小程序验证 P1/P2。
3. 在 non-debuggable 目标 SDK APK 中验 runner/path/exec、页大小与真实权限条件；run-as 结果单列。
4. 用该 guest 的 servicemanager/libbinder 验 P3，再接 init/zygote/system_server、default display、首帧与 Agent request/response。
5. 将准备、runner、Framework 冷启、驻留 Surface 回返分别计时；先确认服务没有秒级超时，再优化 GPU、I/O 和依赖允许的并行。

【PASS，本轮静态核验】官方 OTA 与 AOSP lmkd 元数据/源码、10 份 vendor 文件共 16 项保存证据摘要一致；20 个 rootless 选定文件已登记哈希/阅读范围。结果在 `independent-guest-source-verification.json`。

【NOT_RUN】镜像下载/提取、第三方构建/测试、Android Bionic、Binder/图形、完整 guest 和速度。候选 `app/src/main/cpp/tests/native/run_rootless_tests.sh` 使用 fake init/runner/binderd/Wayland/Pulse 测试宿主契约；读过这些 fixture 不能记作 Android 启动通过。

【工具与抓取限制】本机 Python 3.13、urllib/hashlib/json；Exa 读取官方下载器页面。libselinux AOSP raw URL 404、Googlesource 12 秒超时、Lineage 对应 URL 404 均已记录；不把未取到的源码当证据，不重复跑同一失败请求。没有新增长任务。

## 9. 冷启动关键路径与 ART 预编译复用（2026-12-11 续核）

### 9.1 官方 guest 配置补证

【已证，固定源码】官方 device 仓库 lineage-20 固定在 `2234f4b75220be7065546a2a23f9a4091b8c77d4`（2026-04-25）。六份配置已全文阅读、保存于 `source-evidence/waydroid-device-2234f4b7/`：

- `BoardConfig.mk:22,25,31,37`：64 位 Binder、`TARGET_FLATTEN_APEX := true`、不构建 kernel/bootloader；`:62–65` 配置 system-as-root、ext4、非 sparse。
- `waydroid_arm64_only/BoardConfig.mk:20–30`：armv8-a/generic ARM64，无第二架构。产品继承 `core_64_bit_only.mk`。
- `device.mk`、产品配置、`system.prop`：HAL/ANGLE/Mesa/lavapipe 组合、内存与 SurfaceFlinger 属性；选定文件没有 dexpreopt 启停赋值。不能据此断言整个构建继承树没有。图形属性也不是实机生效证据。
- vendor 的 `product.mk` / `vendorsetup.sh` 全文已读；前者禁用 SetupWizard，后者定义应用补丁/生成 manifest 的函数。

【已证，来源边界】device 提交早于所选 OTA，vendor 提交晚于 OTA；两边均无逐镜像编译来源证明。日期和分支名不能替代镜像内实际配置。阅读范围、SHA-256 分别登记在两个源码目录的索引。

【已证，AOSP13 配置意图】`android-13.0.0_r1/core/board_config.mk:1021–1033` 把展平 APEX 注明为 non-updatable，允许 `OVERRIDE_TARGET_FLATTEN_APEX` 覆盖；`target/product/updatable_apex.mk:19–29` 在启用可更新 APEX 时写 `ro.apex.updatable=true` 并把展平设为 false。这不是“任意 TARGET_FLATTEN_APEX=true 都强制生成 ro.apex.updatable=false”的证明；最终属性导入/覆盖仍需核查。

### 9.2 Zygote 前的实际依赖

【已证，AOSP android-13.0.0_r1 源码；非候选镜像实测】

| 环节 | 固定源码入口 | 顺序与限制 |
|---|---|---|
| APEX 激活 | `init.rc:962–964` | 等 apexd.status=activated，再 perform_apex_config |
| classpath | `init.rc:981–984` | 同步 derive_classpath，导入生成的环境 |
| ART 处理 | `init.rc:986–993` | 启动 odsign，等 key.done；它与 verification.done 是两种信号 |
| Zygote | `init.rc:1027–1052` | 各相关加密状态分支等 verification.done 后才启动 |
| system_server | `ZygoteInit.java:883–909` | 默认非 lazy 配置先 preload、GC，再 fork；默认 zygote64 rc 无 lazy 参数 |
| Framework/Home | 前文 SystemServer/PMS 证据 | default display、包数据与服务 readiness 仍有依赖；进程出现不等于首帧/可交互/Agent ready |

【推断】优化要沿实际最长依赖链做。公开旧壳能证明 input/renderer 与 init 由宿主异步发起；尚未找到可复现的 Twoyi Framework 全面并行化补丁，不能把转载的“三秒并行优化”当现成实现。

### 9.3 odsign 不是每次都执行完整重编译/签名

【已证，精确 Android13 tag 的 `odsign_main.cpp::main`】程序在创建 keystore key、调用 odrefresh 和签名正文之前检查 `GetBoolProperty("ro.apex.updatable", false)`；false 时直接返回 0。但已创建的退出 guard 仍会：

1. 删除 `/data/misc/apexdata/com.android.art/dalvik-cache` 与 `compos-pending`。这不是所有 App 的 `/data/dalvik-cache`。
2. 设置 key.done=1、verification.success=0、verification.done=1，再请求停服务。
3. 只有成功走完签名正文的分支才 Disable guard 并置 success=1。

【已证，`AndroidRuntime.cpp:761–764`】success 为 false 时加入 `-Xdeny-art-apex-data-files`。同 tag 的 `libartbase/base/file_utils.cc::GetDefaultBootImageLocation` 会跳过 ART apexdata 的完整/最小 boot image 候选，继续构造系统预制 boot image 位置。因此“拒绝这组 data 产物”不等于“禁用一切 AOT”。该 tag 的 `GetPrebuiltPrimaryBootImageDir(android_root)` 实际返回 `$ANDROID_ROOT/framework`；附近注释还出现 APEX 路径，不能只抄注释替代镜像清单核对。

【已证，官方 ART 架构/CLC 文档】ART 模块、bootclasspath/system-server JAR 或 class-loader-context 变化可能使预优化失效；CLC 不匹配会拒绝相关 dexpreopt，可能触发后续 dexopt。文件存在不代表本次 boot 使用。这里讨论 Android ART 预编译，不能与 iOS 的 AOT 执行适配混为一条链。

【推断】若独立 guest 的有效 ro.apex.updatable 为 false，且预制 ART 与 classpath 匹配，就有具体源码支持“不做这段设备重编译/签名，复用匹配预编译基础”的启动路径。这不要求我们重做整套 AOSP。

【未验证】指定 OTA 的有效属性、ART/boot image/oat/vdex 清单、classpath/CLC、实际加载映射和 dex2oat 日志，以及分支节省多少时间。不能据此断言 APEX 激活、其他 keystore 调用或整个 Framework 已无等待。已保存候选文件未搜到 odsign 覆盖，范围不包含全仓和镜像。

### 9.4 对自己的实现形成哪些约束

【推断，实施顺序】

- 首次部署与普通冷启分开；身份/布局未变化就复用部署树，保持用户 data，不能照搬候选换镜像就删 data 的做法。
- 保留同一基础的 ART、Framework JAR、classpath 与预优化文件。优先把适配放在自有运行层、独立 bridge/shim 和必要 rc/prop；改 Framework JAR 要另算预优化失效。
- 先让 lmkd/Binder/display 按协议 ready，再测超时/重试。伪造 verification.success=1 或无条件 ready 不会补齐能力。
- 宿主桥与 guest init 按依赖重叠；Framework 并行和 lazy preload 都先保留默认基线，待实际 trace 再改。
- 分别测首次部署、guest 全部重建的冷启、驻留 Surface 回返；首帧、可交互、Agent 请求应答分别打点。

【NOT_RUN】无 SSH、镜像下载、AOSP/第三方构建、Android 真机或新性能数字。Linux/glibc 的既有 P1 通过结果不升级为 Android 通过。

### 9.5 证据与续跑入口

- raw 源码 URL/tag/哈希/阅读范围：`web-evidence/2026-12-11/aosp13-art-fast-path-source-index.json`。
- odsign 精确 tag 页面分两段：`aosp13-odsign-main-page.json` / `aosp13-odsign-main-page-remainder.json`，合计覆盖页面 0–24520 字符；raw Gitiles 抓取超时已登记。页面提取物哈希不称源码 blob 哈希。
- ART 目标函数选段：`aosp13-art-file-utils-page.json`；只读前 19974 字符中的目标区，后半未读。另存 image_space/Makefile 抓取页不能算全文件审阅。
- 官方架构/CLC 页面：`official-art-preopt-validity-pages.json`。本次结论使用前两页相关内容，未以包管理页新增结论。
- 有镜像环境后先核 build 属性、APEX/classpath/ART 清单和真实加载日志；有设备后先过普通 App 的 Bionic/path/exec 门槛，再测 Framework 冷启。

## 10. Binder 消费者、上游适配与启动编排的进一步约束

### 10.1 Binder 服务启动需要哪些真实行为

【已证，AOSP android-13.0.0_r1 选定函数】ProcessState 在初始化时检查 driver 可读性，指定路径不可读会退到 /dev/binder；open、BINDER_VERSION 和只读 mmap 失败属于 Android 下的致命初始化错误。其接收映射大小是 1 MiB 减两个系统页，不是公开 broker 可接受的最大 4 MiB。SET_MAX_THREADS 初始化请求失败只记日志；不能把所有 ioctl 错误都列为同等级致命错误。

【已证，同 tag】IPCThreadState 的 WRITE_READ 对 EINTR 重试，但成功返回且正数 write_consumed 小于待写总量时会 FATAL；polling 还需 BC_ENTER_LOOPER、可被 Looper 等待的 fd 及真实 BR 回应。servicemanager 的 Access 构造有 SELinux CHECK；addService 在权限检查前另拒绝 appId >= AID_APP 的调用者。只把宿主 App 的真实 UID 原样传入，不能满足 guest 系统服务的注册条件。

【推断，自研契约】路径层须覆盖 access/open/mmap/ioctl/poll 的组合；进程层维护 guest 逻辑 UID/PID，并使其与 Binder 调用身份一致。逻辑身份不改变宿主真实 App UID，也不能把所有 guest 进程统一冒充 system。P3 用真实 servicemanager 加独立注册/调用/回调验证，不用 PID 或 broker ready 文件代替。详见 [Binder 源码对照 §8](web-evidence/2026-12-11/wayondroid-binder-code-review.md)。

### 10.2 预制 guest 已有容器适配，host HAL 路由是可选分支

【已证，官方 vendor 固定提交 4dced17d 的补丁文本】native/0002、0003 与 hwservicemanager/0001 分别修改 guest 服务的 SELinux 检查和事务 SID 请求；native/0009 可把配置的 host UID 在 guest Binder 读取层映为 system UID。这说明该上游不是未经适配的标准 AOSP 二进制。此处仅证明公开补丁存在，不能证明所选 OTA 含当前提交的每个补丁，也不证明两仪采用同一修改。

【已证，native/0015 选段】另有 /dev/host_binder 与 hostaidls.conf 的可选 AIDL 路由；无配置项时不匹配 host 服务。host driver 不可读的分支返回而不回退为 guest driver；后续 open/version/mmap 的失败行为未完整审阅，不能泛称所有 host 失败均可无害忽略。

【已证，libhidl/0001、0003、0004、0008 全文补丁】HIDL 另有 /dev/host_hwbinder 与 hosthals.xml 白名单。0003 只跳过 host 分支的 waitForHwServiceManager，后面的 manager 获取循环仍在。0008 在取得 hosthals 根元素后直接解引用；删除文件或置空文件不是可靠禁用办法，且白名单也影响 passthrough 库搜索。其他 libhidl 补丁尚未全部取读，不能称已审计最终合成代码。

【推断，待实验的 overlay】普通 App 可选择自己的 guest HAL/宿主能力桥；不必照搬访问宿主系统 Binder 的支路。对上述白名单解析器，合法空根 <hosthals version="1.0"></hosthals> 可避免该空指针并不匹配条目；实际镜像与补丁组合须另验。禁用路由不提供缺失的 allocator/composer/camera 等服务，guest VINTF、库、服务必须对应。

### 10.3 Zygote 安全条件：-1 不是 permissive

【已证，AOSP13 libselinux/src/getenforce.c、init.c】security_getenforce 在未发现 selinux_mnt、打开/读取/解析失败时返回 -1；正常读取后返回 !!enforce。库构造阶段的挂载发现检查 statfs 的 SELINUX_MAGIC、statvfs 的只读位，并有 /proc/filesystems、/proc/mounts 路径。Zygote-native.cpp:2403 直接把该 int 赋给 bool，因此 -1 为 true，0 才为 false。

【已证，公开候选选段】proc_shadow 提供 permissive status/enforce；syscalls_fs:2940–2976 的 statfs 路径转换后调用宿主 statfs，并调用通用 mounts_magic。续追 mounts.c:871–883，该函数只给 tmpfs/ramfs 换 magic，没有 SELinux 分支。这里只说明必须联验挂载发现和 getter，不能据此判定候选必败：它也可能发现真实宿主 selinuxfs，再经 guest 路径读取视图。

【未验证】指定 OTA 的实际 libselinux、挂载发现、getter 返回及 Zygote 分支。新增验收需分别记录这四项，不能仅检查一个文件的内容。

### 10.4 已找到一个可直接检查的宿主编排延迟点

【已证，Wayondroid 99f64b19 固定源码】line_server.cpp:116–140 每轮 poll 最多等 200ms，再 tick；rootless_server.cpp:93–102 在 tick 调 Instance::poll。rootless_instance.cpp:381–445 中 Preparing 完成后启动服务并 return；下一次调用检查 binderd ready 后启动 init 并 return；后续再检查 boot_completed。状态查询也会调用 poll，不能假定所有调用间隔固定 200ms。

【推断】无输入/调试/查询等提前唤醒时，子进程退出、ready 和完成标记可能等到下一轮才被发现，多阶段累计存在数百毫秒编排滞后的可能。自研可将子进程/ready 事件纳入事件循环，并在同次迭代继续推进已满足的阶段，保留真实就绪检查。没有性能实测，不能写成每阶段必耗 200ms 或把它机械相加。

【已证，超时不等于耗时】候选 binderd 启动 10000ms 与每次 Binder HELLO 接收 5 秒是失败等待上限；broker 的 ready 标记只表示监听 socket/feature 文件准备好，早于真实 guest 服务注册。它们不能用作启动秒数或 Android ready 证明。

【证据索引】[vendor 补丁索引](source-evidence/waydroid-vendor-4dced17d/binder-access-source-index.json)登记 11 份文件、原始字节哈希与阅读范围；[消费者与编排索引](web-evidence/2026-12-11/aosp13-binder-consumer-review-index.json)登记 AOSP 页面提取物与编排文件。该批次只做静态核验；无 Android 执行、镜像下载、SSH 或新增速度数据。

## 11. GPU 显示通路、缓冲释放与首帧关键路径

【已证，Wayondroid 99f64b19 固定源码】公开候选有完整可追踪的资源流向：guest gfxstream-vk/ANGLE → kumquat/rutabaga/gfxstream → host ColorBuffer/AHardwareBuffer；guest HWC 把资源id经 Wayland/vinefb 传到 App；App 首次查询/缓存 AHB，用子 SurfaceControl 提交。它提供了自研 Android 宿主显示桥的具体参照；不是两仪协议相容性或本项目 GPU 成功证据。

【已证，源码与 AOSP13 接口对照】候选 setBuffer 传 -1、OnComplete 忽略 stats，只写 shown_seq；Wayland 对已替换 buffer 在后续序号到达或100ms后放行。AOSP13 的 previous release fence 在回调时仍可能有效，必须等它 signal 且满足所有引用才能复用；引用计数、已显示序号、frame callback 都不能单独替代释放条件。候选文档承认存在撕裂可能；我们未做设备复现。

【已证，固定源码的等待点】显示线程活跃2ms、空闲40ms轮询，750ms无成功绘制后进入空闲；首帧前也可能走40ms。共享文件替换每500ms检查。AHB连接失败限流重试1000ms。首次AHB导入与尺寸改变时的黑色底图提交也在路径上。rutabaga补丁05/06将GPU初始化延至首个GPU连接，07还在gralloc请求中ensure_gpu；listener ready不等于renderer ready。以上是条件/上限/轮询周期，不是已测启动耗时。

【推断，自研实现约束】把frame/resource/session代际、producer-ready、submitted、presented和released分开；正确传递/等待fence，timeout走故障恢复，不能强行授予复用权限。同guest Surface回返可以缓存最后完整资源；guest重启必须换代并清缓存。用事件通知减少检测滞后；比较GPU初始化与Framework并行、按需初始化两种安排，首帧要用GPU时lazy不会消灭初始化成本。软件显示仅是bring-up基线，不能替代GPU产品目标。

【已证，文档准备】18个固定源码/补丁/文档条目已登记Git对象、哈希与阅读边界，另存精确AOSP13 header提取页和当前官方NDK资料。详细拓扑、接口语义、条件反例、性能路径与P4/P5判决见 [自研显示桥契约](web-evidence/2026-12-11/rootless-display-buffer-contract.md)。

【未验证】完整producer/consumer同步、真实AHB格式/usage/驱动支持、GPU构建、普通App首帧、持续帧与功耗、同guest回返时间和guest冷启。没有下载大依赖、SSH或Android执行。

## 12. Debian 恢复后的实物核对：两仪 13 的预编译与分阶段启动

### 12.1 对象和来源，避免混用两条路线

【已证，2026-12-11 SSH】Debian 为 x86_64 / Debian 13，已有 `/home/a1/twoyi-work/extract/ios/erofs_out/` 和 APK/JADX/Ghidra 产物，home 所在盘约 50.4 GB 空闲。此次只读既有镜像，所有文件遍历、哈希和原包解压读取均在 Debian 运行，本机接收小型 JSON/文本。没有下载 Waydroid OTA，没有启动新的 Ghidra 分析或 guest。

【已证，内容来源】`dl/system151.erofs` 长 1,074,266,112 字节，SHA-256 为 `0685d028a8c316bdb0db4e39477fe308c45c7451f78b8a170c875b76c2947179`。与 `dl/twoyi_1.5.1.ipa` 内 `Payload/Twoyi.app/rom/system.erofs` 流式读取的 SHA-256 相同。另以 `dump.erofs --cat --path=/...` 从原镜像直接读出 15 个选定文件，全部与解包树一致，包含下文 rc/prop、两份 system classpath、两套 linker、libc/libbinder 和核心 ART 产物。这里是内容一致性检查，没有验证 Apple 签名或整个解包树。

【已证，静态身份】build.prop 是 Android 13 / SDK33 / ARM64 / userdebug，fingerprint 为 `twoyi/twoyi_arm64/twoyi_arm64:13/TQ3A.230805.001.S2/178:userdebug/test-keys`。这是 **iOS 包里的两仪 guest 样本**，不是 §2 的独立 Waydroid OTA，也不代表 Android 0.7.5 已能承接这份 guest。Android 自研的共享 Linux 内核路线与 iOS 的 AOT/系统调用适配分别看待。

### 12.2 ART 产物已经在 13 样本中实物确认

【已证，文件清点及哈希】按实际普通文件、不跟随目录软链清点，找到 169 个 `.art/.oat/.odex/.vdex`，共 242,399,984 字节；另有 6 个 `.prof/.bprof`，合计 175 个文件。细分为 13 ART、12 OAT、66 ODEX、78 VDEX、4 PROF、2 BPROF。该数量不表示 169 份都被加载或都包含有效机器码。

| 启动相关对象 | 镜像中的实际产物 | 核验范围 |
|---|---|---|
| Boot image | `system/framework/arm64/boot.art`、`boot-framework.art` 等 12 组 boot ART/OAT；VDEX 分布于 arm64 与 framework 目录 | 全部登记路径/长度/哈希；选定 boot 文件与原镜像相同 |
| system_server | `system/framework/oat/arm64/services.art`、`services.odex`、`services.vdex` | services.odex 为 48,288,440 字节；art/odex 已与原镜像核对 |
| SystemUI | `system/system_ext/priv-app/SystemUI/oat/arm64/SystemUI.odex` 及 vdex | odex 为 29,740,160 字节，已与原镜像核对 |
| Launcher | `system/system_ext/app/TwoyiLauncher/oat/arm64/TwoyiLauncher.odex` 及 vdex | odex 为 218,208 字节，已与原镜像核对 |

【已证，镜像配置】[build.prop](web-evidence/2026-12-11/twoyi13-build.prop) 第 79、87–99 行包含 `ro.twoyi.bringup_minimal=true`、`dalvik.vm.usejit=false`、`dalvik.vm.usejitprofiles=false`、`ro.apex.updatable=false`、`ro.zygote=zygote64`、`ro.zygote.disable_gl_preload=true`，以及 `dalvik.vm.boot-image=/system/framework/boot.art:/system/framework/boot-framework.art`。这里读到的是属性文件，未取得运行期有效属性。

【推断】核心系统已有可复用的预编译基础，值得保留 ART/JAR/classpath/路径的一致性；不能再写“13 的 ART 产物尚未核对”。也不能因配置关闭 JIT 就断言所有 App 都 AOT：该 rc 对新安装 App 采用 speed-profile，其余多个 dexopt 场景为 verify；没有匹配预编译产物的代码仍可能解释执行。Android ART 预编译与 iOS 对 guest 指令的 AOT 适配是不同层。

### 12.3 镜像 rc 给出了比笼统“并行启动”更具体的策略

【已证，原镜像配置】[init.twoyi.rc](web-evidence/2026-12-11/twoyi13-init.twoyi.rc) 共 393 行；这份样本的 `system/etc/init/hw/` 只有该文件，不包含标准 `init.rc` / `init.zygote64.rc`。文件注释自称只解析这份 rc 及显式导入；是否由 init 二进制按此执行，仍需运行日志。下面结论只取实际指令，不把注释当运行证明。

| 行号 | 实际指令 | 对启动研究的意义 |
|---|---|---|
| 26–40 | first-boot、post-boot 等使用 verify；install 使用 speed-profile | 配置避免这些场景默认追求完整优化；不是所有安装均预编译 |
| 143–161 | 启动 servicemanager，等待 `servicemanager.ready=true`，执行 derive_classpath、load_exports，再起 installd/vold | 存在明确的服务就绪和 classpath 前置条件，不能无条件全部并行 |
| 162–175 | 起 hwservicemanager，排队 post-fs-data/zygote-start；Zygote 命令有 `--enable-lazy-preload`、`-Ximage:...`、`-Xnoimage-dex2oat`、`-Xnorelocate`、关闭 JIT 的参数 | 配置指向预制 boot image、延迟 preload、避免该 image 编译路径；参数被实际接受/使用未验证 |
| 210–249 | `hwservicemanager.ready=true` 触发 health/configstore/allocator/composer/surfaceflinger | 显示服务的启动可与后续 Zygote/Framework 推进重叠，具体调度和等待需 trace |
| 334–354 | `sys.boot_completed=1` 起 `toybox sleep 5`；该 oneshot 停止且属性仍为 1 后，再起 codec2、media.swcodec、mediaextractor、media、statsd | 清楚地把一组非桌面优先服务移出 boot-completed 前的启动图；不是“整个 Android 已无服务等待” |

【已证，标准 AOSP13 对照；不是该镜像二进制审计】已有 `aosp13-ZygoteInit.java:883–909` 在 enableLazyPreload=true 时跳过 main 中的 eager preload，再走后续 system_server fork 路径。稍后 preload/首次应用启动成本仍可能出现；不能把 lazy 当作消灭工作量。该样本修改过 Framework，不能只靠标准 AOSP 推定其完整执行细节。

【已证，范围纠正】§9 的标准 AOSP `APEX→odsign→Zygote` 是对照路径，不能照搬为这份 guest 实际时序。此 rc 没有 odsign/apexd 的服务启动或对应 done 等待；它直接准备 classpath 后走自己的 zygote-start。`ro.apex.updatable=false` 也不能单独证明这里曾调用 odsign 的快速返回分支。

【推断，自研借鉴】Android 自研可按“共享宿主内核 + 保住匹配预优化基础 + 最小显示/核心 Framework + 非关键服务后置 + guest 存活时 Surface 重绑”拆开验证速度。只移植 loader 不会自动得到这些启动策略；采用独立 Waydroid guest 时还要核对它自己的镜像和启动图，不能原封不动复制这份 rc。

### 12.4 P1 的实际输入和下一项判决

【已证，ELF 静态】init 的 PT_INTERP 为 `/system/bin/bootstrap/linker64`；toybox/app_process64 使用 `/system/bin/linker64`，后者是指向 `/apex/com.android.runtime/bin/linker64` 的绝对软链。bootstrap/runtime linker 为两个不同文件；两处 libc 内容 SHA-256 相同。已保存所选 ELF 的 interpreter/DT_NEEDED；这只是静态直接依赖，不是完整 dlopen 闭包。

【推断，下一步】将这些真实路径和文件身份用于 P1/P2：先执行最小动态 Bionic ELF，分别记录 guest linker、TLS、实际库路径、open/exec 连续性，再接 init。Debian 是 x86_64，目前未发现 qemu-aarch64、ARM64 交叉 GCC 或 adb；它能完成静态核对，Android App 的真实 UID/SELinux/发行条件和速度仍必须另有设备验证。工具缺失不等于机制不可行，也不能以 Debian 成功代替手机通过。

### 12.5 可复跑入口与验收记录

【PASS，静态】

1. 脚本 `a0-tools/inventory_guest13.py` 以 guest 根解析绝对软链；源代码在本机，副本在 Debian `~/twoyi-work/selfhost-research/`。命令：`python3 inventory_guest13.py /home/a1/twoyi-work/extract/ios/erofs_out twoyi13-image-inventory.json`。它只读 guest 树，输出目录须另指定，当前未改动 guest。
2. 原包读取使用 Debian erofs-utils `dump.erofs --cat --path=/system/build.prop /home/a1/twoyi-work/dl/system151.erofs`；其他 14 文件同法，经 SHA-256 与提取树逐项比较。IPA 内 EROFS 使用 Python zipfile 分块读取，不再次落盘大镜像。
3. 清点证据：[twoyi13-image-inventory.json](web-evidence/2026-12-11/twoyi13-image-inventory.json)，SHA-256 `59395cbdb1b2e26bc29cf920fa71b9b58559fa3b1de3cf104919f9fc32930987`。来源核对：[twoyi13-original-artifact-crosscheck.json](web-evidence/2026-12-11/twoyi13-original-artifact-crosscheck.json)，SHA-256 `42ca0e2b8baf0d9642ebe93b20ffb9fd1bd6ffa01a9c55da0bacee75c4e95d1e`。两份全文和关键 prop/rc 小文件已回传本机。

【NOT_RUN】Android/Bionic 执行、ART 产物实际加载/CLC 校验、Zygote 参数接受、Binder/图形、完整冷启与驻留回返计时。原镜像来源核对不能把上述项目变成 PASS。

## 13. 真实 Bionic 入口已执行：AT_SECURE 的单项因果验证

本节晚于 §12 的静态清点，更新其工具缺失与 Bionic NOT_RUN 状态。此后用户指定先以旧 Android8.1 试水，运行主线见 [8.1 试运行记录](2026-12-11-Android81先试水-QEMU原生程序与路径验证.md)。不下载新的 Android13 OTA。

【已证，Debian 工具与原样文件】Debian 项目目录已具备 QEMU user 10.0.13 和 ARM64 GCC14.2.0，无系统安装或 binfmt 注册。原样执行两套 13 linker 的 --help 均退出 0；显式 runtime linker 列出 toybox 的 13 个实际共享库，执行 true 退出 0。为 PT_INTERP/自研入口对照，另建 20 文件、9,037,192 字节的诊断 prefix，展平 linker 绝对软链、补齐库别名，所有复制字节保持不变；其布局不等于真实完整 guest。映射和哈希见 [prefix-projection.json](web-evidence/2026-12-11/bionic-auxv/prefix-projection.json)。

【已证，对照】QEMU 自己加载同批 true/false 文件时退出 0/1；原自研 runner 运行同批文件时均在地址 0x135 触发 SIGSEGV。指令跟踪先查询 getauxval(AT_SECURE=23)，errno 成为 ENOENT，再故意写低地址。官方 AOSP13 libc_init_common.cpp 的 __libc_init_AT_SECURE 要求该 auxv 项存在，否则 __early_abort 故意访问低地址，符合观察。[官方源码提取](web-evidence/2026-12-11/aosp13-libc-init-common-fetched.md) 已留存，原始约5.7MB CPU日志仅保留 Debian。

【已证，因果实验】在 Debian 用同一 GCC、相同 -O2/-Wall/-Wextra/-Werror/-static 编译旧源码和修补版；唯一语义变化是启动栈补 AT_SECURE，值用 runner 继承的 getauxval(AT_SECURE) 取得，缺失时报错。没有硬编码为0，没有增加其他身份/硬件 auxv，没有改 guest 字节、重定位、TLS、argv 或空 envp。

| 同编译器对照 | 原 toybox true | 原 toybox false |
|---|---|---|
| 原 runner | SIGSEGV，0x135 | SIGSEGV，0x135 |
| 补 AT_SECURE 的 runner | PASS，退出0 | PASS，退出1 |

【已证，回归】7 项手写 ELF fixture + 3 项真实 glibc linker/libc 检查均 PASS，后者包含 ctor、malloc/free、pthread 和独立 TLS/errno；这仍是 glibc 的线程证据，不是 Bionic 线程验证。工具链从用户目录解包时，首次动态链接因 libc.so 脚本的 /usr 绝对路径失败；使用 --sysroot 指向工具目录后完整通过，不涉及 runner 修改。

证据：[构建记录](web-evidence/2026-12-11/bionic-auxv/auxv-build-records.json)、[单项因果对照](web-evidence/2026-12-11/bionic-auxv/auxv-causal-observations.json)、[10项回归](web-evidence/2026-12-11/bionic-auxv/make-check-sysroot-result.json)。修补后的程序 SHA-256 为 2d93ca03647e1a0973afb40b9e3619fa0deb0924d4851a5d4911364656ff44d0；源码在 /home/a1/twoyi-selfhost/p0/p0_runner.c，Debian 对照/修补版分别在 selfhost-research/p0-runner-baseline-rebuilt 与 p0-runner-auxv。

【推断】该早期崩溃来自 runner 不完整的标准启动栈，不能据此归因于未知 Twoyi 私有 ABI 或新重定位类型。真实 linker 自己完成加载/重定位/TLS 初始化的分工仍成立。

【未验证】Bionic pthread/TLS 隔离、完整 auxv/argv/env、真实 guest 根路径与 exec 连续性、AT_FLAGS/host桥槽、普通 Android App 执行条件、init/ART/Binder/图形和速度。QEMU 的 prefix 和 Debian 的权限条件不能替代上述项目。


**8.1 试水新增检查点（exec / Binder）**：【已证，新增Debian/QEMU实测】Android8.1 shell exec及fork/wait两项PASS；原版servicemanager与独立service list完成用户态Binder请求/响应，返回空服务列表。实验仅修改副本等长路径字符串，并用x86_64 TYLOADER helper重入QEMU，不是手机产品运行层。【未验证】服务注册/对象RPC、完整Android与速度。下一项验证注册→查找→调用。见 [8.1报告 §9](2026-12-11-Android81先试水-QEMU原生程序与路径验证.md#9-实验路径重定位exec-与用户态-binder-的运行检查点)。

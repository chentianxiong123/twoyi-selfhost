# 交接书 · 两仪项目参考与分析 → Agent 原生 OS

> **2026-12-12 当前进度**：【已证，设备实验】Android13/API33 设备普通 App UID10450 的路径 TRAP fixture（trapped=8）通过；此前单次绝对文件 openat 的 USER_NOTIF→guest-root→ADDFD→读回通过。最新目录 FD 尝试在第一个 ADDFD 失败：O_PATH|O_DIRECTORY source fd 104 返回 EBADF，因此相对路径和 dirfd 映射尚未测试。设备 SELinux Permissive；本轮只在 /data 安装探针和运行夹具，未触碰系统分区。Debian SSH 当前 No route to host，真实 linker 运行仍未完成。先并行定位 EBADF、独立审查 broker、提取 linker trace 的 path/FD 合约；详见 [P1 验证记录](2026-12-11-P1运行期路径Trap原型与设备验证门槛.md) 和 [并行任务与验收计划](2026-12-12-并行任务拆分与验收计划.md)。

> **用户提供的设备背景（2026-12-11）**：【已证，用户提供】用户称另有一台 Android 12 Root 手机并装过两仪；具体型号、系统属性和 ADB 连通情况需以实际连接核验。当前连通的 192.168.31.124 实测为 Android 13/API33，不应混为同一设备。Root 仅作诊断，不是运行层前提。
> **设备只读核验更新（2026-12-11，当日状态）**：【已证，ADB 只读】192.168.31.124 为宿主 Android 13/API33（型号 23049RAD8C，arm64-v8a），ADB shell 临时 root、SELinux Permissive。已安装两仪 0.7.5-11131322/versionCode 10375，guest rootfs 为 Android 8.1.0/SDK27；当日记录为两仪未运行且探针尚未启动。后续设备写入限制和探针结果见 P1 记录。
> **设备包哈希交叉核对（2026-12-11）**：【已证，ADB 只读】设备 `base.apk` SHA-256 为 `86ed3afaa447104f131d906c42ed8a07e207959c7869fda54bd245f62db14f4e`，与已分析的 0.7.5 原包一致；设备 `libloader.so` 为 147,768 字节，`libloader32.so` 为 146,256 字节，`libtwoyi.so` 为 9,850,096 字节，与此前分析对象的尺寸一致。由此可把设备样本与静态分析样本对应起来；这是 2026-12-11 当日状态。

> **2026-12-11 P1 初版路径探针**：【已证，本机 x86_64 Linux】openat/newfstatat SIGSYS + guest_root 初型 smoke 通过；当时尚未有普通 App 设备运行证据。此状态已被 2026-12-12 的 API33 实机 trapped=8 与 user-notification/ADDFD 单次 openat PASS 推进；当前边界见本页最新进度与 P1 记录。

> **最新纠偏与代码检查点（2026-12-11）**：用户明确不能把现代 Android guest 缩成“可选后端”；最终必须自研现代 Android 沙箱，能安装、运行和使用 Android App，作为 Agent 底座。“Agent 先行/guest 可选”建议已撤回。**原理答复**：【已证，静态】同架构用户态 ELF 借宿主内核运行，接 guest linker/文件视图并桥接 Binder、图形/输入等宿主能力，免掉完整 guest kernel 启动；旧壳 Surface 重绑只说明驻留热返，不说明冷启。**本机新增**：【已证，Linux主机/QEMU】guest_root 已接 P0 runner 的初始 ELF/PT_INTERP 打开；路径组件测过相对/绝对路径、软链接、parent traversal、逃逸拒绝和 trailing slash。独立 Unix broker 两进程完成 register→lookup→call→reply，但明确不是 Binder。twoyi-selfhost/p0 的 make clean && make check 通过；broker 的 make clean check 通过。两项都没有现代 Android 设备证据。详见 [最新纠偏与验收条件](2026-12-11-自研目标纠偏-完整现代Android沙箱是必选底座.md)。

【最新 Debian/QEMU 13 切片】自有 runner 已交接 iOS 包内 Android13 真实 linker64；对 system/lib64 的 APEX 绝对软链做 host overlay 后，true/false 分别退出 0/1。这个结果只证明 runner→linker→Bionic 依赖链的用户态切片；QEMU -L 和 overlay 不是产品运行期路径层。Android13 init/framework/Binder/图形/APK 仍未验证。

> **8.1 最新边界补充**：【已证】自编ARM64探针已调用旧libvbinder的open/version-query/mmap，输出标记退出0；仅使用直接exit_group绕过尚未查明的退出清理崩溃，非完整CRT通过。【未验证】注册/对象RPC、完整Android、普通App与速度。Debian/QEMU是机制实验环境，下一阶段须真机普通App验证；详见8.1报告§10。

> **当前检查点补充**：【已证，新增Debian/QEMU实测】Android8.1 shell exec及fork/wait两项PASS；原版servicemanager与独立service list完成用户态Binder请求/响应，返回空服务列表。实验仅修改副本等长路径字符串，并用x86_64 TYLOADER helper重入QEMU，不是手机产品运行层。【未验证】服务注册/对象RPC、完整Android与速度。下一项验证注册→查找→调用。见 [8.1报告 §9](2026-12-11-Android81先试水-QEMU原生程序与路径验证.md#9-实验路径重定位exec-与用户态-binder-的运行检查点)。

> 交接对象：更强的模型 / 工程师
> 交接人：前序会话助手（阶段性调研与证据整理，未开始实现；关键引擎链路和性能仍未闭环）
> 交接日期：2026-12-09
> **读这一份就够，其余是证据库。**
> **最新指令与检查点：先用 Android8.1 试水**：【已证，用户指令/Debian实测】当前以0.5.4配套的预编译8.1 ROM做运行基线。7项程序检查PASS：原toybox的true/false/echo、两种入口的shell内建脚本；自研loader能交给原版linker，shell实读/system/build.prop输出8.1.0，syscall路径已由guest改写为两仪私有根。外部程序检查FAIL、退出127，尚未到execve：stat成功而faccessat报ENOENT；同版本QEMU源码显示后者未应用prefix。【推断】先补实验路径语义，再验证进程链；不要直接跳完整Android或速度。旧公开仓库只有App源码、ROM用预编译包，不能称全套源码重建。【未验证】init/Binder/ART/桌面/速度、普通Android App权限。当前环境足够继续，需设备时再提出明确需求。见 [8.1试运行与复跑脚本](2026-12-11-Android81先试水-QEMU原生程序与路径验证.md)。
> **13入口实验收尾**：【已证，同编译器因果对照】自研runner原先缺AT_SECURE，导致真实13 linker提前崩溃；只补继承的该项后，同批toybox true/false退出0/1，10项已有映射/glibc回归PASS。这更新了下方较早的“Bionic未执行”状态，仍不证明完整13或Bionic线程。见 [独立底座 §13](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)。
> **2026-12-11 Debian 恢复与 13 快启实物补证**：【已证，SSH/原包静态核对】Debian 已恢复连接，已有资产完整。iOS 1.5.1 内 Android13 EROFS 与现存镜像 SHA-256 相同，15 个选定 rc/prop/classpath/linker/libc/Binder/ART 文件与原镜像一致；不是仅信任可能变动的解包树。13 样本含 169 个 ART/OAT/ODEX/VDEX（约242.4MB），含 boot、services、SystemUI、Launcher；rc 显式指定 boot image、lazy preload、关闭 JIT，并将 codec2/媒体/statsd 配置为 boot_completed 后 sleep5 再启动。标准 AOSP 的 odsign 屏障不能直接套给该定制 rc。【推断】独立 Android 自研应分别验证共享内核、预编译复用、分阶段启动和驻留 Surface 返回。【未验证】预编译实际加载、Bionic/完整guest和速度；这些是 iOS 包的13样本证据，不是 Android0.7.5或Waydroid启动证明。详见 [独立底座 §12](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)；无新全量Ghidra/guest后台任务。
> **2026-12-11 自研显示桥与首帧补证**：【已证，固定源码/官方接口】公开候选已给出guest gfxstream-vk→host GPU ColorBuffer/AHB→App SurfaceControl资源流向；现有序号/100ms放行未满足完整release-fence契约。18个条目已固定Git对象/范围。【推断】自研采用资源代际、双向fence、present/release分离与事件唤醒；同guest可保留最后帧快返，lazy GPU只是移动首次成本。40ms轮询、500ms文件检测与1000ms失败重试是源码线索，不是实测延迟。详见 [显示桥契约](web-evidence/2026-12-11/rootless-display-buffer-contract.md) 和 [独立底座 §11](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)。【未验证】GPU构建/运行、首帧和速度；无SSH/大下载/后台任务。
> **2026-12-11 Binder 消费者与编排补证**：【已证，固定源码】AOSP13 的服务注册含独立 UID 门槛，初始化需要 access/open/version/mmap/polling 与正确消费长度；官方容器 guest 已有 native/HIDL 适配，host AIDL/HIDL 接入是白名单支路，不是普通 App 必须借用宿主系统 Binder 的前提。Zygote getter 失败 -1 转 bool 为 true，只有实读 0 才走跳过分支。【推断】候选最多 200ms 轮询可产生阶段检测滞后，是事件驱动优化线索，尚无计时。详见 [独立底座 §10](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)。【未验证】选定 OTA 的实际补丁/运行、Binder 事务、普通 App、首帧和冷启。“核心机制足以指导自研、完整实现尚未验证”的判断不变；无 SSH/重型后台任务。
> **2026-12-11 冷启动 ART 条件路径补齐**：【已证，固定源码】官方 device 配置启用展平 APEX；AOSP13 odsign 在有效 ro.apex.updatable=false 时跳过 keystore/odrefresh 正文，退出 guard 仍释放 done、清理 ART apexdata 并置 success=0；ART 拒绝该 data 产物但仍保留系统预制 boot image 路径。不能写成“每次必重编译”或“所有 AOT 被禁用”。【推断】保住匹配预编译基础、补齐服务协议/等待，是自研冷启的具体方向。【未验证】指定 OTA 的属性/产物、实际加载和速度。详见 [独立底座 §9](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)。无 SSH/镜像下载/后台构建。
>
> **2026-12-11 独立 Android13 guest 来源与适配清单**：【已证，官方元数据/源码】已固定 Waydroid ARM64-only Android13 的 system/vendor OTA 候选，官方下载器确认 id 为 ZIP SHA-256；上游公开补丁说明其 init/Zygote 已做容器适配。Wayondroid 提供 rootless 的路径/进程、Binder、lmkd、vold/共享存储、APEX、HAL 和图形组合参照，设备启动自述使用 debuggable + run-as，未本项目复现。【推断】不编译整套 AOSP、改用上游预制 guest + 自有运行层/有限 overlay 的路线值得优先验证，不必以复刻两仪全部私有 ABI 为前置。【已证】AOSP13 缺 lmkd 连接有最长3000ms等待调用；Zygote 安装 filter 受 gIsSecurityEnforced 条件控制，候选 guest 的 permissive 视图可能跳过，前轮遗漏条件已修正。【未验证】所选镜像启动、普通发行 App、完整能力/隔离和速度。详见 [独立底座与启动适配](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)。未下载大镜像、未 SSH、无新后台任务。
>
> **2026-12-11 路径/exec 连续性公开实现补证**：【已证，选段源码】固定 chroot-ng 1.6.0 的 freestanding mapper + SIGSYS 路径转换 + 进程内 exec 展示了自研运行层的具体参照；Haven 有非 debuggable targetSdk35/Android16 普通 App 执行 Debian/glibc 的第三方设备报告和对应集成补丁（未由本项目复现）。【已证，AOSP13 + 候选代码对照】Zygote 在 gIsSecurityEnforced 为真时才安装 filter，实际安装失败会 FATAL；chroot-ng 对 guest 再装 filter 返回 EACCES，需先核目标 guest 是否走此路径，不能据此直接判定容器 guest 必败。Wayondroid 的兼容返回成功也不等于 guest filter 被执行。NNP 必然禁 anon RX 的候选注释不能当通用 Android 事实。【未验证】Bionic、完整13启动、速度和独立可发行 guest 的实际组合。详见 [路径与进程连续性核验](2026-12-11-自研路径与进程连续性-公开实现核验.md)。
>
> **2026-12-11 真实 linker 分工纠正与本机运行证据**：【已证，Linux ARM64/glibc/qemu】runner 默认仅映射/交接，真实 interpreter 自行重定位与建 TLS；RELA/RELR 两枚 guest 退出 42，普通 libc/pthread guest 通过 constructor、malloc/free、线程独立 TLS/errno，退出 0。全套 10 项检查通过，日志在 `web-evidence/2026-12-11/p1-real-interpreter-check.log`。此前把真实 linker 拒绝归因于 runner 缺 relocation 类型的判断已撤回；AOSP13 固定源码也确认 linker 自己负责这些步骤。【未验证】Android Bionic、App UID/SELinux、运行期路径/exec、Binder、首帧和速度。下一步集中 guest 路径、`/proc/self/exe` 与 exec 连续性，不扩展 toy 动态链接器。详见研究主文档 §37。
>
> **2026-12-11 自研接口契约收敛**：【已证/推断/未验证】新增 [自研运行层接口契约矩阵与 P0 验收表](2026-12-11-自研运行层接口契约矩阵与P0验收表.md)，把 runner、路径、exec/TLS、身份、Binder、图形、Framework、Agent 拆成 P0–P5。Wayondroid 的 ROM 契约不能直接套给两仪 13；第一刀仍是现有两仪 13 + 自有 runner 的 P0/P1。速度模型已拆成镜像准备、runner、guest 冷启、驻留 Surface 重绑四段，任何一秒数字仍未由本项目实测证明。
> **2026-12-11 Android 13 guest 依赖分级**：【已证/推断/未验证】静态候选清单显示 13 启动闭包还包括 /dev/twoyi-display、Twoyi HAL/input/gfxstream 端点和 framework bringup-minimal 分支；已按 P0/P1/P4/P5 分级，不能把所有缺口归成 Binder 或图形。详见 [Android 13 guest 依赖分级与替换边界](<2026-12-11-Android13 guest依赖分级与替换边界.md>)。
> **2026-12-11 Android 12/13 驻留回返边界补核**：【已证，AOSP Android 12/13 源码】PhantomProcessList 会在系统 phantom 子进程总数超限时按父 App 的 OOM adjustment 裁剪；Android 13 ActivityManagerConstants 默认上限 32，Android 13 裁剪受系统 feature flag 控制。源码无 foreground-service 豁免分支。【推断】旧壳 Surface 重绑只能在进程树存活时命中，驻留回返是条件快路径，不是可靠冷启动方案。【未验证】0.7.5 设备上的 PID 存活率和 phantom 修复实现。证据见 [phantom 子进程边界](web-evidence/2026-12-11/android-phantom-process-boundary.md) 与研究记录 §20。
> **2026-12-11 0.7.5 ART 预优化与进程清理静态核验**：【已证，A-0 样本 Android 8.1/API27 manifest】列出 181 个 ART/OAT/ODEX/VDEX immutable 文件，含 boot image、services、SystemUI、Launcher3 产物；Android 13 镜像未核对。【已证，0.7.5 RomManager 反编译】bootTwoyi 函数体先做限定 rootfs/loader 范围的 stale guest PID 清理，再跑 rootfs recover/repair；调用点与耗时未验证。它是理解 phantom-process 更新说明的候选线索，不是已证因果。证据见 [启动与 ART 产物笔记](web-evidence/2026-12-11/twoyi075-startup-speed-evidence.md) 和研究记录 §21。
> **2026-12-11 同类容器生命周期对照**：【已证，Waydroid 固定源码】image、LXC container、Wayland session 分层；但此固定版 session stop 会继续请求 lxc-stop，不能当作停 UI 保留 guest 的证据。LXC RUNNING 也不等于 Android framework/Home ready。Waydroid 依赖 root/LXC/namespaces/cgroups 与宿主设备，不能直接移植到两仪 App 约束；可借鉴责任分层和多层 ready 的建模。详见 [Waydroid 生命周期对照](web-evidence/2026-12-11/waydroid-runtime-session-lifecycle.md) 和研究记录 §22。
>
>
>
> **2026-12-11 旧宿主并行输入/图形路径补核**：【已证，固定提交静态代码】首次 renderer_init 先异步起 guest touch/key Unix socket 服务，再异步起 OpenGL renderer，随后直接 spawn init，没有等待两端 ready 的屏障；Android MotionEvent 经 JNI 编码为 guest input_event 流，不是宿主系统 uinput 注入。SWITCH_HOST 切系统 HOME 不发 guest shutdown；配合 Surface 重绑，支持“同一进程仍驻留时快速返回”的推断。旧 Manifest 无 Android `Service`，完整 Java 子树也未见前台/粘性服务；旧 App 壳并未建立明确的前台 Service 常驻路径。Rust 只暴露 OpenglRender FFI，不能由调用方源码还原闭源图形实现或 handshake，也没有性能实测。初次审阅清单只有 22 文件/选段；后来已补取并扫描固定提交的完整 Java/Rust 子树，但仍非全仓逐行阅读，ROM/loader/renderer 为预编译或闭源边界。详见[直接源码核验](2026-12-11-两仪公开源码直接核验-启动输入与二进制边界.md) §7 和研究记录 §14.1–14.3、§19。
>
> **2026-12-11 旧宿主启动与复用时序补核**：【已证，固定提交静态代码】旧壳每次 App 进程启动会准备目录、重建 loader symlink、执行 PPID=1 进程 kill 命令并开 socket listener；只有 ROM 缺失/升级/强装才解包。已有 ROM 的普通路径直接创建 Surface 后首次 spawn init；同进程后续 Surface 创建只重绑窗口。SWITCH_HOST 切系统 HOME 不发 guest shutdown，支持同进程驻留态快速返回的推断；Android 官方文档同时说明 cached process 可被内存压力回收。自定义 BOOT_COMPLETED 只解除宿主等待，不能等同首帧、可交互或 Agent ready。Android 12 提示会在 guest 启动前等待用户确认；0.5.4 的 rootfs/init 存在条件不能套到 0.7.5 Android 13。每步耗时和后台进程存活未设备验证。研究记录 §14.1–14.3 有源码与官方文档证据。
>
> **2026-12-11 第三方 miniloader 代码核查**：【已证，固定树对比+选定源码审阅】已核对官方 commit `dd052a07a812` 的路径树与第三方快照：官方树没有 `tools/miniloader`，该目录、设计文档和 CI 是第三方快照新增；因此它可作 ELF 装载代码参照，不能当成两仪原始 loader。候选 commit 未签名验证；Termux 测试是其文档自述，尚未独立复跑。不能宣称已理解整个引擎/全 ABI 或已证明 Android 13、极速启动。边界见 [自研极速安卓容器公开资料与源码追查](2026-12-11-自研极速安卓容器-公开资料与源码追查.md) §15。
>
> **2026-12-11 平台速度口径拆分**：【已证，官方页面声明】当前官网分别描述 Android 约 1 秒到桌面（首次准备约 1 分钟）、iPad A17 Pro 1.68–1.74 秒（n=6），并把 iOS 构建期 AOT 与 Android 直接执行的说明分开；浏览器页描述的是 WASM/Web Worker 路径。没有证据证明 Android 版 1 秒由 AOT 实现。旧版“三秒”优化来源仍只有转载的 system_server/SystemUI/Launcher 并行化说法。页面声明不等于本项目实测。详见 [研究记录](2026-12-11-自研极速安卓容器-公开资料与源码追查.md) §16。
>
> **2026-12-11 官方 Android APK Range 核验**：【已证】官网当前包 manifest 为 `io.twoyi`、`0.7.5-11131322`/10375、minSdk27、targetSdk36。未下载整包；只 Range 读 6.93 MB，`classes.dex`、`libloader.so`、`libtwoyi.so` 的 SHA-256 都和已分析样本相同。由此可确认主要代码仍是旧样本那套；整包其他文件与 Android 13/17 启动未验证。iOS 仍为独立版本线 1.5.1/build977。证据与脚本见研究记录 §17。
>
> **2026-12-11 极速容器公开源码追查检查点**：【已证，源码静态】已直接核验旧 HAL/wificond/vold 特权操作关闭补丁；ART fork 的实际两处参数修改及消费者；AOSP 13 默认显示器→PMS、包数据/WebView→应用启动的关键依赖。已查公开 loader 的 SVC/TLS 边界，并发现部分 seccomp 注释和内核优先级冲突，不能直接采用其声明。gfxstream 支持独立构建，但当前 CMake 仍有 X11/XCB 宿主依赖，不能等同 Android NDK 移植完成。作者早期“三秒”的 guest 并行化补丁仍未取得；自有运行层、13 全 ABI、端到端速度均未实测。实现路径、验收顺序与测量规格见 [极速安卓容器公开资料与源码追查](2026-12-11-自研极速安卓容器-公开资料与源码追查.md) §6–13。Debian 仍关闭，未启动 SSH、构建或全量逆向任务。
>
> **2026-12-11 AOSP 启动优化 / 快照边界核验**：【已证，官方文档与 Android 13 AOSP 源码】Emulator Quick Boot 恢复整个 AVD 状态，语义接近睡眠恢复；它不是两仪普通 App 的进程热返回。AOSP 13 在 PMS 启动前等待默认 display，SystemServer 只有选择性 init thread pool，并行化需保留依赖；boot phase 服务回调按列表串行。AVF App API 需要受限 `MANAGE_VIRTUAL_MACHINE` 权限，运行目标是 Microdroid；Microdroid 不含 SystemServer/Zygote/Graphics/UI/HAL，不能直接提供本项目的完整 Android guest。当前可行候选仍是驻留态 Surface 重绑 + 冷启关键路径逐段优化，均无本项目性能实测。证据和官方来源见 [启动优化、快照与 AVF 边界](web-evidence/2026-12-11/android-boot-resume-boundaries.md) 及研究主文档 §18。
>
> **2026-12-11 公开源码阅读范围核正**：【已证，本轮直接读取】固定官方提交 `dd052a07a812` 的全部 Java 子树（27 文件/5,105 行）、Rust 子树（8 文件），以及 Manifest、Gradle、resources 已在本机保存并做哈希；全 Java/Rust 已扫描启动、服务/Activity 生命周期、进程清理和驻留关键词，关键路径已直接核读。尚未逐行读仓库全部 127 个路径，也不包含 guest ROM、loader 和 renderer 的内部源码。旧代码为 0.5.4/target SDK 27；目标 APK 当前 target SDK 36，不能套用旧 Manifest 行为。旧壳没有 Android Service/前台保活实现；SWITCH_HOST + Surface rebind 只支持同一宿主进程存活时快速返回的推断，PID 驻留和性能仍待真机测。详见[公开源码直接核验](2026-12-11-两仪公开源码直接核验-启动输入与二进制边界.md) §7。
>
> **2026-12-11 “是否已透彻理解全项目”边界确认**：【已证/未验证，主研究 §23】目前已闭合宿主壳生命周期、ROM 资产分层、0.7.5 A-0 封装、部分 loader bridge/broker、Android 13 定制 Binder/control 与图形差异的静态证据；仍未闭合闭源 loader/renderer 的全部 ABI、Android 13 guest 实际启动、进程回收和任何端到端性能。结论是“足以确定自研路线和 P0–P5 验收顺序，但还不能宣称透彻理解整个实现或已证明可运行”。Debian 恢复后先做 P0/P1，不重做已完成 A-0。
>
> **2026-12-11 目标口径修正**：【用户明确】重点是借鉴两仪的底层原理做自己的免 Root Android 运行环境与 Agent 原生入口；不以复刻其私有协议、iOS 引擎或所有内部实现为目标。暂停 iOS Mach-O socket 细节追踪；转查自有 ELF 启动、guest linker、路径视图、子进程和宿主能力桥。新找到的公开约束与最小验收顺序见 [自研免Root运行层原理与可行性门槛](2026-12-11-自研免Root运行层原理与可行性门槛.md)。
>
> **2026-12-11 AOT 路线纠偏**：【已证，既有文档与静态分析】iOS 版靠 AOT/预翻译路线适配 Apple 执行约束；主 Mach-O 是约 478.8 MB 的宿主引擎，静态分析已找到 guest SVC 解码、Linux syscall 分派及 TLS 状态路径，同时报告注明这些路径不覆盖全部 AOT/blocks 快路径。Termux 的 system-linker 只解释 Android App 私有 ELF 启动限制，不能代替或解释 iOS AOT。完整 AOT 生成/覆盖仍【未验证】。自研 Android 第一阶段继续验证宿主 linker 与 guest linker 启动；是否需要自己的 AOT 层由实测决定。详见上述可行性门槛文档 §1.1。
> **2026-12-11 Termux 执行入口补核**：【已证，Termux/AOSP/Google Play 公开文档】Termux 的 system-linker_exec 只解决普通 App 私有目录 ELF 的直接执行权限，仍运行宿主 Android/Bionic 用户态，不能据此承载独立 Android 13 guest。AOSP 13 仍有 W^X/SELinux direct-exec 边界；Google Play 容器条款要求尊重 REQUIRE_SECURE_ENV。证据与 P0 判决实验见 [Termux 执行入口与自研容器边界](web-evidence/2026-12-11/termux-exec-boundary.md)。
>
> **2026-12-10 资产范围核对（回答“APK/镜像是否分析过”）**：【已证，文件与分析产物在 Debian】0.7.5 APK（211 MB）已解包；4.5 MB `classes.dex` 已由 JADX 反编译，ROM artifact 的 manifest/签名/树摘要与 zstd+ustar 包装做过静态还原和 14 项离线一致性检查；`libtwoyi.so`/`libloader.so` 已做 JNI 入口、second_stage、broker 与 linker bridge 的定点 Ghidra/指令分析。iOS IPA 内 1.1 GB `system.erofs` 已解包为 Android 13 rootfs；做过 launch/init、A/B linker 与 libc、服务声明、Binder/gfxstream、Twoyi 控制面与定制 HAL 候选的静态分析。**范围边界**：并非 APK/镜像每个文件都已全量逆向；未安装 APK、未运行 guest、未证明 13 启动，也未闭合全部协议/ABI。当前结论是两条路线仍可继续研究，移植和自建都没有端到端成功证据；图形协议已知有 0.7.5/13 不匹配。详见 [Android13 移植依赖与自主底座开工门槛](2026-12-10-Android13移植依赖与自主底座开工门槛.md) 第 18 节。
>
> **2026-12-10 Android 13 / iOS 运行层检查点**：【已证，配置/静态】IPA 的 `rom/launch.json` 指定 `/system/bin/init second_stage`；init 的实际解释器为 `/system/bin/bootstrap/linker64`。iOS 引擎已追到 guest SVC → event 1 → Linux syscall 分派，以及 TPIDR_EL0 的 guest 状态读写；28 条原指令断言通过。Android 0.7.5 JNI 的 DirectLauncher 入口与向内 helper 已导出；其 prepare 检查 `rootfs/system/bin/init`，但 second-stage 启动内部、broker 服务端与 13 承接能力仍待核对。整体仍在研究，未运行 guest、未达到开工信息门槛。详见 [Android13 移植依赖与自主底座开工门槛](2026-12-10-Android13移植依赖与自主底座开工门槛.md)。
> **2026-12-10 图形/控制面检查点**：【已证，静态】0.7.5 的图形监听循环已核到 `accept4 → 0x5d3604 handler`；该 handler 只接受 gfxstream minor≤5，而 13 guest 客户端发送 minor=6，且指纹 A 不同，原样拼接存在协议障碍。13 `services.jar` 的 `TwoyiControlService` 使用 abstract `twoyi_hal`，17/1 little-endian 握手后提供 17 个 JSON 控制操作（输入、截图、UI 树、安装、命令等）。13 镜像还含 Twoyi framework、网络服务、图形/输入/相机等定制候选；这两条信息已收窄移植与自建的替换边界。监听 endpoint 初始化、图形后续帧/FD ABI、实际 guest 启动仍未验证；整体仍未达到开工门槛。
>
> **同轮 13 入口初核**：【已证，静态】13 runtime linker 的 _start 是 SP→__linker_init→入口；两个启动函数的 10 次直接 getauxval 调用未出现 tag 8，13 libc malloc 的实现也与 8.1 不同。此证据范围仅限指定函数，不能证明 13 全运行时不读 tag 8，更不能据此宣布兼容/不兼容。下一步沿 TLS/shared globals、分配 dispatch 和路径契约查适配点。详见第二检查点规格第 8 节。
>
> **2026-12-10 bridge 第二检查点**：【已证，静态】loader 通过新启动栈 auxv tag 8（AT_FLAGS）传递 host 函数表；0.7.5 自带 8.1 linker/libc 的 38 个读取偏移及顺序完全一致，已恢复 56 字节内部交接数据、7 个 auxv 重写字段和最终换 SP/跳转指令。第二轮补解 213 字节，保留第一轮全部 1079 字节。表区域观察到 67 个槽，但完整 ABI、其余消费者及 13 兼容性仍未验证。详见 [libc bridge 与启动交接静态规格](2026-12-10-loader075-libc-bridge与启动交接-静态规格.md)。下一步核对 13 runtime linker 的启动 ABI，不重做 A-0。本轮无后台分析任务。
>
> **2026-12-10 Ghidra 续接检查点**：【已证，静态】0.7.5 loader 已从现有工程导出 112 个识别函数，恢复 41 组编码字符串。`TWOYI_LINKER_BOOT_DATA_FD` 缺失/空时走直接 rootfs，非空走 broker；已还原 32 字节 attach 和 3192/2184 字节 ELF 打开报文、SCM_RIGHTS 与 sealed FD 检查。fork/clone 已定位到构造函数填表，实际执行未验证。完整 libc bridge、broker 服务端、自主替换和 Android 13 启动仍【未验证】。详见 [loader075 启动与 broker 协议静态规格](2026-12-10-loader075启动与broker协议-静态规格.md)。本轮 headless 已退出，无遗留分析作业；后续先查 bridge/交接块，不重做导入或 A-0。
>
> **2026-12-09 A-0 续接结果（经用户追问修正路线判断）**：【已证】已反编译 0.7.5 dex 并还原封装；实物为两个 JSON skippable frame（manifest + ECDSA P-256 签名）+ 单个 zstd/ustar。官方样本签名/两层摘要通过；API33/direct 最小格式样例能自建，但官方 trust store 在离线参考实现中拒绝实验 key。14 项离线检查通过；Android JNI 和 13 真机启动未运行。公钥由宿主 APK 提供，代码还支持 `io.twoyi.ROM_PUBLIC_KEY` 元数据覆盖。【推断】先验证自控宿主的信任配置比仅因签名退回 0.5.4 更值得优先评估；替换公钥、APK 重签后的运行及 13 兼容性均【未验证】。0.5.4 保留为备选，不能由入口验签推出必须换底座。完整规格、命令与证据见 [A-0 协议规格与验证](2026-12-09-A-0-ROM-artifact协议规格与验证.md)。

---

> **2026-12-10 iOS 1.5.1 端点引用与导入桩续查**：【已证，静态】IPA 主程序 Twoyi（SHA-256 fd35abf5d3f6046124a5d65fa7e90c66d58f07d46dbf53e8b3428e2875a597f0）中的 twoyi_hal、TWOYI_SOCK 与 /dev/socket/twoyi-gfx-buffer 均有指令引用，引用点分别为 0x10002a290、0x10002a398、0x100070de0。全量 Ghidra 因 Java heap space OOM；已改用 LC_FUNCTION_STARTS、Capstone 和 Mach-O indirect symbol table 定点追踪三层 B 跳板，确认一组 direct BL 到 socket/connect/bind/listen/accept/send/recv/recvmsg 导入桩（详见第 17 节）。0x10015fca4 的调用链落到 strlen、operator new、memmove，支持其为 Swift 字符串构造辅助函数的推断；端点字符串后续对象含义及与 socket 调用的联系仍未闭环。脚本和小型证据见 a0-tools/、a0-evidence/；Ghidra headless 已退出，无后台分析任务。Android 13 guest 启动仍未验证。

## 第 0 段：终极目标（最重要，先看这段）

> **2026-12-09 用户补充目标**：用户提出“能不能自己做一套”，不把复用两仪整包视为唯一方向。下一步评估自主宿主与运行层；0.7.5 保留为机制证据和对照。自主实现的可行性与工作量仍【未验证】，尚未开始重写。
> **版本在线核对**：【已证，官方入口】`https://twoyi.ai/download` 的 HTTP 302 仍指向 `twoyi_0.7.5-11131322.apk`；`https://twoyi.app/ios/source.json` 当前首项为 iOS 1.5.1/build 977（2026-12-07）。两者是独立平台版本线。现有 Android 13 资产来自该 IPA 的 `rom/system.erofs`；iOS Mach-O 引擎不能当 Android .so 直接加载。官网目前还宣称 Android 版支持 8.1/13/17、提供 Twoyi Twin AI 助手；这是【已证，官网声明】，对应功能未由本项目实测，旧文档“两仪没做 agent”须撤回。

### 0.1 终点不是两仪，是 Agent 原生 OS

两仪（Twoyi）是**参考实现 + 零件来源**，不是终点。

终极目标：**做一个"Agent 原生操作系统"——在封闭的移动操作系统内部，撕开一个新的系统入口，让 AI agent 成为这个入口里的第一类居民。**

用户原话（务必理解语境）：
> "agent 原生操作系统是梦想，是新时代流量入口，自动化入口。我为了摆脱厂家封锁手机系统封闭闭源系统，我在里面撕开一个新的系统入口而已。"

拆成四层：

| 层 | 内容 | 现状 |
|---|---|---|
| **终极** | Agent 原生 OS：新时代的自动化入口 / 流量入口 | 待做（原创部分） |
| **产品形态** | 一个能上架发行、面向普通用户的 App（外壳中性合规，内核 agent 原生） | 待做 |
| **技术底座** | 在封闭手机系统里跑一个完整的现代安卓（13），秒开、可被程序驱动 | **机制分层与部分契约已证，13 端到端启动和速度未验证** |
| **参考实现** | 两仪 Twoyi 三版产物 + 开源壳源码 | **已下载解包并做关键链路静态分析，非全量实现核验** |

### 0.2 关键约束（不可动摇）

**自主实现边界（2026-12-09）**：不编译 AOSP 的约束继续有效；自主宿主 App、原生启动/加载层与现成 Android 13 系统镜像是不同交付层。先脱离两仪整包，不等于已脱离全部两仪二进制：现有 13 还含 Twoyi 定制 HAL、库和 framework 改动，需另列替换清单。【推断】先查清 loader 的具体加载、路径和进程契约，再做能加载 guest 动态链接程序的最小自主运行层。全链路启动及不编译 AOSP 下的完全替换均【未验证】。

1. **绝对不自己编译 AOSP**。用户原话："只要不用编译这个东西 什么我都肯"。现成 rootfs 都在手，够用。
2. **必须可发行、能上架**。这是商业目标的硬约束。
3. **不给 su、不做深度 hook**。用户明确："深度hook 绝对不给上架的"。深度能力 = 发行死刑。
4. **不碰"绕政策"叙事**。用户原话："我不是绕政策，而是尊重政策。如果我不尊重政策 我就直接把 AI 做出来了。个人用户做再好 也发行不了。而你发行虚拟机就不同了。"
   → 正确表述：做**合规的中性工具**（安卓沙箱/环境），让 agent 能力在产品内核里，而不是做违规的 AI 分发。写文档/对外表述都必须用这个口径。
5. **不要在本机写大文件**。重活放 Debian（本项目约定），本机 /tmp 只做中转。

### 0.3 用户是谁（沟通前提）

- 技术水平高，思路快，不需要你科普基础概念。
- **厌恶多事**：不要反复确认、不要提无关选项、不要写他没要求的东西。
- **不要未经许可下载/落盘**。下载前先问或先说明。
- **对"两仪相关"的兴趣点很明确**：关心能不能用、怎么拼、怎么更快。不要绕。
- 曾经明确拒绝某个方向（用户称之为"完全无关的东西"），**不要主动再提**。
- 他自己会把项目往更大方向想（iOS/Web/跨端），但那是他的野心，不是本项目待办；只在被问到时讨论。

---

## 第 1 段：现在在哪（进度快照）

### 1.1 已完成（全部有证据，不要重做）

| # | 完成项 | 关键产出 |
|---|---|---|
| 1 | 三版产物下载 + 完整解包 | 8.1×2 + 13，Debian 4.6G |
| 2 | 前序记录开源壳源码通读（5105 行 Java/Rust）；本轮另做核心文件直接核验 | 旧版宿主启动/输入/通信链已有原文；不代表 loader、图形后端或 ROM 源码齐全，见上方范围核正 |
| 3 | 三大 so 分析（libtwoyi / libloader / libOpenglRender） | 9.8MB = gfxstream 移植；混淆结论 |
| 4 | **隔离机制定性** | **ELF 解释器劫持，非 namespace**（详见 2.1） |
| 5 | 2023 vs 2026 同系统差异 | framework twoyi 类 0→14；45 删/42 增文件全清单 |
| 6 | binder 之谜 | AOSP 自带 vbinder 开源驱动 |
| 7 | 13 启动流程 + 图形 HAL 契约 | init.twoyi.rc 全文 + 7 个 HAL |
| 8 | 控制方式（ADB/su/无障碍）三版矩阵 | 选型依据 |
| 9 | AOSP 改动范围评估 | 外科手术式，全在 dex 可反编译 |
| 10 | 技术学名调研 | Fakechroot / ELF interpreter hijacking |
| 11 | 性能与路径纯净化分析 | 性能谱系 + 三处改造点 |

### 1.2 未做（按优先级）

| # | 任务 | 难度 | 说明 |
|---|---|---|---|
| **A-0 已完成** | **0.7.5 ROM manifest、签名与封装** | 中 | 已给可执行规格和 14 项离线验收；只证明原版信任入口限制，不能据此决定换底座 |
| **自主底座评估** | **按用户新意向列出自写、公开组件、Twoyi 二进制依赖** | 待评估 | 以 B 的 loader 具体契约为第一关；0.7.5 是对照样本，不默认必须复用其引擎 |
| **A-1** | 验证 0.7.5 引擎 + 13 rootfs 能否跑通 | 中 | 依赖 A-0；判决性实验，真机验证 |
| **B 进行中** | 分析 libloader.so 的加载、路径、bridge 契约 | 中 | 0.5.4 为 51KB，0.7.5 为 147768 字节；新版已恢复配置和两条初始 ELF 加载分支，完整运行时映射与 bridge 待查 |
| **C** | 反编译 TwoyiControlService | 低中 | agent 控制面的现成对接点 |
| **D** | TwoyiSocketStream 握手协议 | 中 | gfxstream 主体开源，握手层是作者的 |
| **E** | 13 的 bringup_minimal 精简启动细节 | 低 | |
| **F** | 8.1"1 秒开"的 system_server 并行化定制 | 中高 | 秒开 = 产品命门（agent 反复起停） |
| **G** | **agent 原生层设计** | **高（真正护城河）** | 起停容器/注入操作/读屏/循环/状态机 |
| **H** | 合规产品外壳设计 | 中 | 上架可行性 |

### 1.3 风险

| 风险 | 影响 | 缓解 |
|---|---|---|
| 0.7.5 吃不下 13 rootfs | 底座路线要改 | 退 0.5.4 底座自建 13 引导；或逆 libloader 重做 |
| libloader 闭源难解 | 无法自研引擎 | fakechroot 开源实现替代（GNU Guix 先例） |
| 秒开做不到 | agent 体验崩 | F 专项；或 Android 版走 AOT 预翻译（仿 iOS 思路） |
| 上架被拒 | 商业目标落空 | 外壳保持中性沙箱定位，不碰 su/hook |
| 13 图形握手对不上 | 图形跑不起来 | 握手层可从 gfxstream 协议推演（结构标准） |

---

## 第 2 段：已确立的技术事实（带证据等级）

> **重要**：这一段每条都有逆向证据，但**等级不同**。别把"推断"当"已证"。

### 2.1 ★ 隔离机制真相【已证，铁证】

**结论：两仪不是 namespace 容器，不是 chroot，不是 proot。**

以下 17 个导入是 **0.5.4 样本**的证据；0.7.5 有 88 个导入，不能套用这份表。新版进展见上方 2026-12-10 检查点与 2.5 节。

铁证 —— 0.5.4 `libloader.so` 全部导入符号只有 17 个：
```
dlopen dlsym dlclose dlerror open read lseek mmap munmap mprotect
memcpy memset sprintf _exit __libc_init __cxa_atexit __errno
```
**没有** chroot / pivot_root / unshare / clone / mount / setuid / setgid / execve / prctl / capset / ptrace。

源码交叉验证（三重）：
- `ShellUtil.newSh()` → `setFlags(Shell.FLAG_NON_ROOT_SHELL)` ← 明确非 root
- AndroidManifest 仅 `INTERNET` + `WRITE_EXTERNAL_STORAGE`
- `lib.rs` 启动只有一句 `Command::new("./init").current_dir("rootfs").env("TYLOADER", loader).spawn()`

**真相 = ELF 解释器劫持 + 库加载路径重定向（学名 Fakechroot）**
```
dataDir/loader64 → symlink → libloader.so
init 通过 TYLOADER 环境变量加载定制 ld.so
定制 ld.so 把 /system /vendor 等重定向到 rootfs 内目录
→ guest 看到干净的 /system/bin/sh，实际文件在 rootfs/system/bin/sh
→ 共享宿主内核/根/网络/uid，唯一"隔离"是库与文件从哪加载被改写
```
- 【已证】无 namespace / 无 chroot / 无 ptrace / 全程非 root / 需改 ld.so
- 【未证】重定向表具体长什么样、hook 了哪些 libc 函数（任务 B）

**方法论（必读，见第 4 段教义一）**：定性靠导入符号 + syscall 痕迹 + 源码调用，不靠字符串猜。
一条命令比读一万行结论都管用：
```bash
nm -D --undefined-only x.so | grep -E 'chroot|unshare|ptrace|pivot_root'
```

### 2.2 ★ binder【已证】
```
libbinder.so 导出：virtual_binder_open / virtual_binder_ioctl / virtual_binder_mmap
                  virtual_binder_setup_polling / virtual_binder_driver_main
servicemanager 字符串："Could not start virtual Binder driver at %s"
init.twoyi.rc： service twoyi-binder-manager /system/bin/servicemanager /dev/vbinder
```
→ **用的是 AOSP 自带的 vbinder 用户态驱动**，不是私有实现。**原本认为的最后一道 gate 已消失。**

### 2.3 ★ 13 的启动流程【已证】
```
# init.twoyi.rc，作者原话："Independent twoyi userspace. Real guest services; no Android-host broker."
on early-init: mkdir /dev/{hwbinder,vbinder}
               setprop debug.sf.nobootanimation 1     # 秒开关键
               pm.dexopt.* = verify                   # 解释器优先，不做假 dexopt
服务顺序：twoyi-binder-manager → twoyi-hwservicemanager → twoyi-system-server
         → surfaceflinger/composer/allocator → vold/installd/logd → 各 HAL
```
**所有系统服务都是标准 AOSP**，只把 binder 换成 /dev/vbinder、显示换成 /dev/twoyi-display
→ **组装/复刻不需要重写任何系统服务。**

### 2.4 ★ 13 的图形【已证 + 部分推断】
HAL（1.5.1 实测 7 个 twoyi HAL，比 1.5.0 的 3 个多 4 个）：
```
vulkan.twoyi.so(1.2M) gralloc.twoyi.so(12K) hwcomposer.twoyi.so(24K)
camera.twoyi.so(430K) camera.twoyi.jpeg.so(15K) audio.primary.twoyi.so(20K) sensors.twoyi.so(15K)
```
契约明文：`vulkan.twoyi.so` 依赖 `libandroidemu.so`（gfxstream 宿主库），字符串含
`"Failed to connect Twoyi gfxstream socket %s"` / `"TwoyiSocketStream"` / `"forUnmarshaling->handle inconsistent between guest and host"`
→ gfxstream 主体是 **AOSP 13 开源代码**，接口协议公开；两仪只把 socket 换成自己的。
→ 【未证】TwoyiSocketStream 的完整握手格式（任务 D）

### 2.5 ★ 混淆情况【分版本修正】
**【已证】整体产物不是统一的“完全无混淆”**：0.7.5 的 Java/framework 与 gfxstream 相关库有大量明文字符串、编译路径和可读类名；但 0.5.4 与 0.7.5 的 `libloader.so` 必须分开判断。

- 【已证】0.5.4 `libloader.so`：51,040 字节、17 个动态导入、无调试符号；机制清楚但源码不在公开仓库。
- 【已证】0.7.5 `libloader.so`：147,768 字节、88 个动态导入，含 `fork/clone/syscall/socketpair/sendmsg/recvmsg/readlink/opendir` 等；`.data` 有二进制常量和运行时构造数据。
- 【已证，静态】0.7.5 loader 存在字节编码与非标准寄存器 helper，第二轮共恢复 56 个连续字节片段；这些恢复不需外部密钥。不能据此声称整个库无保护或“纯明文”。

公开仓库只含旧版宿主调用链和 loader 二进制，不含 loader 源码；README 也写明 ROM 当时无法从源码编译。详见 `2026-12-10-libloader版本差异与自主实现评估.md`。

### 2.6 ★ 2023 vs 2026（同为 8.1）【已证】
framework 层 twoyi 定制类：**0 个（2023）→ 14 个（2026）**
2026 新增：TwoyiControlService(+UiClient)、TwoyiNativeDaemonConnector(+EventSink)、TwoyiHostNetworkMirror、NetdService$TwoyiNetdService、TwoyiWifiClient(+HostCellularListener/WifiRequest)、TwoyiAdapterService

文件级差异（1573 vs 1553）：
- **删 45 个**：su/xbin/su、init.superuser.rc、Superuser.apk、ueventd、watchdogd、netd、vold、mdnsd、storaged、thermalserviced、GooglePinyin、webview、多个 netd/thermal/nfc 库
- **增 42 个**：Camera2、google_webview、MiniIme、Telecom、cameraserver、多个 stagefright 软解码、多个 HIDL impl、**goldfish 系 HAL**

主线：
```
2023：给 root（真 su + Superuser.apk + init.superuser.rc）、原生 HAL、含 GooglePinyin/webview
   ↓  删 su/Superuser/ueventd/watchdogd/netd/vold/mdnsd/storaged/thermalserviced/GooglePinyin
2026：去 root 化，走受控接口 + seccomp broker + 虚拟 UID/GID + goldfish 虚拟 HAL
      init 新增：TWOYI_GUEST_UID/GID/GROUPS、TWOYI_SECCOMP_ENDPOINT、TWOYI_BOOT_CMDLINE、
                  TWOYI_KSU_DRIVER_V1、twoyi_seccomp.cpp、loader32
      引擎：541KB → 9.8MB（内含 AOSP13 gfxstream vulkan-cereal）
   ↓
13(iOS)：连 adbd 都不要，纯真 guest 服务栈 + AOSP 开源虚拟 binder
```

### 2.7 ★ 控制方式矩阵【已证】
| 方式 | 0.5.4 | 0.7.5 | 1.5.1 iOS |
|---|---|---|---|
| ADB(adbd) | ✅ | ✅(30处twoyi) | ❌ |
| su | ✅ 真 root | ❌ | ❌ |
| UiAutomator | ✅ | ✅ | ✅ |
| app_process64 | ✅ | ✅ | ✅ |
→ agent 的操作通道：**UiAutomator + ADB + ControlService**（三条都在 0.7.5 有）

### 2.8 ★ 13 自带浏览器【已证】
`system/app/TwoyiBrowser/TwoyiBrowser.apk`（74KB）+ oat 预编译
另有 `system/system_ext/app/TwoyiLauncher`、`TwoyiSettings`

### 2.9 ★ 老版（0.5.4）完整设计【已证，源码级】
| 子系统 | 实现 |
|---|---|
| 隔离 | ELF interp 劫持（libloader.so） |
| 输入 | **自建 evdev 节点** `rootfs/dev/input/touch`(vtouch) + `key0`(vkey)，支持多点触控 |
| 图形 | libOpenglRender.so（goldfish GLES1/2 转译），fps 固定 45 |
| IPC | abstract LocalSocket `TWOYI_SOCK`(SEQPACKET)：SWITCH_HOST/BOOT_COMPLETED/SETTINGS/PING |
| 状态机 | TwoyiStatusManager + CyclicBarrier(2)；onRestoreInstanceState 直接 reboot |
| 装 App | 不用 pm install：`libadb.so nodaemon server -P 9563` → `adb connect localhost:22122` → `adb install` |
| 属性 | default.prop 写入语言/时区/密度 |
| 权限 | 仅 INTERNET + WRITE_EXTERNAL_STORAGE |

启动链路：
```
Render2Activity.onCreate → UITips.checkForAndroid12 → bootSystem()
  → 7z 解 rootfs → initRootfs 写 default.prop → ensureBootFiles(mkdir dev/{input,socket,maps},
    建 loader64 软链, killOrphanProcess, 存 kmsg)
  → Renderer.init → lib.rs exec ./init (cwd=rootfs, env TYLOADER=loader)
  → waitBoot(15s) 等 BOOT_COMPLETED
```

### 2.10 性能与路径【推断，基于机制推演；无比较基准】
- 不列固定性能排序，也不写“两仪比 proot 快 5–20 倍”：目前没有同设备、同任务、同计时边界的可复核基准。共享宿主内核避免整机 guest kernel/硬件模拟路径，但实际开机时间还取决于 guest 服务依赖、ART、图形和进程驻留。
- **路径纯净化**：当前 guest 路径带 `/data/data/io.twoyi/rootfs/...` 前缀，暴露宿主包名。
  两仪天然适合改纯路径（本来就在伪造视图），改三处：
  1. libloader.so 路径重定向表（核心，需分析 = 任务 B）
  2. lib.rs/input.rs 硬编码前缀改纯路径
  3. 打包：rootfs 固定挂载点
  → 对 agent 的意义：脚本写 `cd /data/local/tmp` 就能跑，不依赖宿主包名 → 可移植性

### 2.11 更优解备选【推断，未验证】
"两仪思路的 proot" = 只劫持动态链接库路径的兼容运行层：
- 【推断，未测】比完整 proot 少做部分路径模拟，可能更轻；速度收益与适用范围未测，静态链接程序和直接 syscall 需要另行处理
- 对标准 Linux 用户态工具（bash/python 等动态链接）够用
- 可能比两仪还轻的 agent 底座（不要完整 Android）
- 关键词：`fakechroot` + `PT_INTERP` + `ld.so interposition`，GNU Guix 2020 有同原理实现可抄

---

## 第 3 段：资产与环境（直接可用）

### 3.1 本机文档（Linux，主副本）
```
~/桌面/两仪Twoyi项目参考与分析/
├── 00-资产位置索引.md                              ← 先读这个
├── 2026-12-05-两仪Twoyi项目参考-三版本解包与混淆分析.md    16K  第一版详细分析
├── 2026-12-06-Agent原生OS-在封闭移动系统里撕开agent原生入口.md 12K  定位文档
├── 2026-12-09-两仪Twoyi项目参考-三版本解包与机制全解.md     18K  完整版总结（首选）
└── 2026-12-09-两仪项目资产总账与进度总纲.md            15K  总账+教义
```
Debian 备份：`~/twoyi-work/docs/`（同名 5 份）

### 3.2 归档区（`~/文档/`，只读，不整理不移动）
> 项目开始前就存在的历史归档，原地保留，只做指向。内容可能有过时结论，以本文档与项目文档为准。

| 文件（`~/文档/` 内） | 内容 | 用法 |
|---|---|---|
| `免root安卓容器两仪项目参考与分析.md` | 最早的调研资料 | 历史起点，看动机与原始判断 |
| `TWOYI-FORK-PLAN.md` | fork 计划 | 历史路线图 |
| `TWOYI-WECHAT-12-ARTICLES.md` | 12 篇公众号文章汇总 | 作者自述的官方口径 |
| `两仪-iOS-鸿蒙-执行与pi移植-讨论总结.md` | iOS/鸿蒙/执行与 pi 移植讨论 | 跨端与执行链背景 |

### 3.3 Debian 资产（ssh debian，免密）
主机 192.168.31.12 / 用户 a1。主机名曾从 win11 变更为 debian（known_hosts 已更新）。
```
~/twoyi-work/
├── dl/       twoyi_0.5.4.apk(200M, ca5e25b3) twoyi_0.7.5.apk(211M, 86ed3afaa)
│              twoyi_1.5.1.ipa(564M, c98d724d) rootfs054.7z rootfs075.tar.zst system151.erofs
├── extract/  054/rootfs/(614M, 8.1 SDK27 2023, 1573 文件)
│              075/rootfs/(600M, 8.1 SDK27 2026, 1553 文件)
│              ios/erofs_out/(1013M, 13 SDK33 userdebug)
└── docs/     5 份文档备份
```
Debian 已装 erofs-utils 1.8.6-1 / 7z / zstd / python3。磁盘 50G 空闲，内存 14G，/tmp 是 tmpfs 7.5G（占 RAM，重活放磁盘目录）。

### 3.4 开源壳源码
```bash
git clone --depth 1 https://gh-proxy.com/https://github.com/twoyi/twoyi.git twoyi-src
# app/src/main/java/io/twoyi/  (5105 行 Java)
# app/rs/src/lib.rs             (214 行 Rust，JNI + 启动)
# app/rs/src/input.rs           (evdev 虚拟输入设备)
```
GitHub 直连会被中断，**必须走 gh-proxy.com**；gitfast.top 不通。

### 3.5 下载地址（可重建）
```bash
curl -L -o twoyi_0.5.4.apk "https://gh-proxy.com/https://github.com/twoyi/twoyi/releases/download/0.5.4/twoyi_0.5.4-03211927-release.apk"
curl -L -o twoyi_0.7.5.apk "https://dl.twoyi.ai/twoyi_0.7.5-11131322.apk"
curl -L -o twoyi_1.5.1.ipa "https://dl.twoyi.ai/twoyi_1.5.1_977.ipa"
```
iOS 最新版本查 `https://twoyi.app/ios/source.json`（JSON，含 downloadURL/size/date；1.5.1 = build 977, 2026-12-07, 590MB）

---

## 第 4 段：方法论与教义（前序踩过的坑，别再踩）

### 教义一：不猜，看证据
整个调研最值钱的产出是**推翻错误结论的过程**。
- 我一度说"App 自带 mount ns + pivot_root" → 源码里根本没有
- 我一度以为"没 root 怎么 chroot" → 答：它压根没 chroot
- **用户一路追问"真有 namespace 吗""不是真内核 namespace 吧" → 用户的直觉比我的推断准**

**操作准则**：定性一个机制，看**导入符号 + syscall 痕迹 + 源码调用**，不看字符串猜；并按版本隔离证据，不能把 0.5.4 的 17 个导入表套给 0.7.5。
先怀疑自己的推断，再去查。

### 教义二：区分"能看见"和"能复刻"
分版本看：0.7.5 Java/framework 与 gfxstream 相关产物有较多可读字符串/类名；loader 含运行时构造数据，loader 与图形后端在固定旧源码仓库里是预编译二进制，ROM 也不能从该源码树构建。
能读部分产物 ≠ 能复刻：ELF/进程契约、7.4MB .text 级别的图形代码、私有握手与启动优化都还要分别核实。
**别把“有明文信息”当成“完全无保护”，也别把“闭源”直接推成“不可能”。分版本、分组件算账。**

### 教义三：共享内核是特性不是妥协
共享宿主内核/网络/GPU，旧实现没有 namespace/chroot；共享内核省去整机内核启动路径，预期可少一层硬件模拟开销，但“比任何虚拟化都快”与“比 proot 快 5–20 倍”目前没有本项目可复核基准，不能写成事实。代价是隔离弱。
**对"agent 在里面干活"，这是当前产品约束下的设计方向**：速度与可用性重要，同时必须接受并明确评估较弱的隔离边界。

### 教义四：合规是设计约束，不是事后补丁
- su 不给、深度 hook 不给（上架红线）
- 但 agent 能力必须够 → UiAutomator + ADB + ControlService + seccomp 虚拟身份
- 作者三年演进正是在这条线上：从"给 root"到"给受控接口"
- **外壳中性（沙箱/环境）+ 内核 agent 原生** —— 唯一能同时"可上架"和"成平台"的结构

### 教义五：窄目标胜过追平
作者在 iOS/Android/Web 多线开花，那是"通用运行时平台"的野心。**不追。**
我只要"安卓里的安卓 13 + agent 原生 + 秒开 + 可发行"。追他全部方向 = 浪费 80% 精力。
**抄他的路线，不抄他的野心。**

### 教义六：抄机制，不抄产品
两仪的产品形态（8.1、收费、iOS 优先）对我没有参考价值；
两仪的**机制**（ELF 劫持 Fakechroot、vbinder、gfxstream 契约、seccomp broker、ControlService）全是零件库。
**零件能抄，形态要自己长。**

### 教义七：先验证再投入
第一步永远是**最便宜的判决性实验**，不是最完备的方案。
- 当前最便宜判决性实验：离线分析 0.7.5 的 ROM manifest 协议（不需要手机，在 Debian 上就能做）
- 跑通 → 全力做 agent 原生层；跑不通 → 再评估要不要碰 libloader
**不要在没验证的假设上堆设计。**

### 教义八：把资产留在能复现的地方
- 一切重活放 Debian，本机 /tmp 只做中转
- 每个结论配证据（导入符号、字符串、文件清单）
- 文档主副本在本机桌面，备份在 Debian

### 踩坑清单
| 现象 | 根因 | 解法 |
|---|---|---|
| curl 下 GitHub Release 中途 aborted | 直连被中断 | 前缀代理 gh-proxy.com |
| win11 `7z.exe` 带引号调用失败 | SSH 走 cmd，环境变量无效 | 改用 bsdtar（能读 7z） |
| py7zr `ModuleNotFoundError: Cryptodome` | 缺 pycryptodomex | pip install 或直接用 7z/bsdtar |
| py7zr `Bad7zFile: Symlink point out of target directory` | rootfs 含符号链 | 同上 |
| `fsck.erofs --extract` 报 kmsg/null 建不了 | 普通用户无权 mknod | **正常**，其余文件完整 |
| ssh debian 报 HOST IDENTIFICATION CHANGED | 192.168.31.12 换了机器（win11→debian） | `ssh-keygen -R 192.168.31.12` 后重连 |

---

## 第 5 段：接手后怎么干

### 5.1 第一件事（不要跳过）

**任务 A-0：分析 0.7.5 的 ROM artifact 格式（离线可做，不需要手机）**

> **续接状态：A-0 已完成。** 以下保留最初任务定义；不要重做。实际规格、官方签名信任链及验收见本目录 `2026-12-09-A-0-ROM-artifact协议规格与验证.md`。原定“发现签名即换底座”的判断经用户追问修正：入口信任与引擎兼容性必须分别验证；不能把离线参考实现 PASS 当成 Android JNI/boot PASS。

> ★ 2026-12-09 补充：原以为“把 13 rootfs 打包丢进去就能跑”是错的。0.7.5 有一套 **ROM manifest 协议**，
> 这是任务 A 的真正拦路虎，且**完全可以在 Debian 上离线分析 APK 的 dex 完成**。

已确认的事实（从 0.7.5 classes.dex 字符串）：
```
第三方 ROM 文件名：rootfs_3rd.zst        （0.5.4 是 rootfs_3rd.7z）
解包流程：        "extract 3rd rom (ustar): "  → zstd 解压后按 ustar 解包
manifest 协议：   "Twoyi ROM manifest v1" / "Twoyi ROM manifest v2"
校验错误串：
  "ROM artifact must end after exactly one zstd frame"
  "ROM zstd frame omits Frame_Content_Size"
  "ROM zstd frame uses reserved block type"
  "ROM artifacts require sorted unique immutable paths"
  "ROM artifact path is not canonical" / "must be a string"
  "ROM manifest schemaVersion mismatch"
  "ROM manifest schema/loader ABI mismatch"
  "ROM schema v2 runtime/API profile is unsupported"
  "ROM zstd content size differs from manifest"
  "ROM artifact region/trust store is invalid"
  "repair source does not match the installed ROM payload"
  "Unable to restore ROM compiled files"
```
其他：
- 0.7.5 的 assets **没有 rom.ini**（0.5.4 有）→ manifest 取代了 rom.ini
- 0.7.5 assets 多了 `dexopt/baseline.prof`、`dexopt/baseline.profm`、`main.jar`（main.jar 仅 3.6KB，classes.dex 6.7KB，是 stub）
- guest 图形路径：`/data/data/io.twoyi/rootfs/gfxstream-vulkan`
- loader 路径正则：`/data/app/(?:~~[^/]+/)?io\.twoyi-[^/]+/lib/(?:arm64|arm)/libloader(?:32)?\.so`
- manifest 逻辑**不在 rootfs 里**（grep “Twoyi ROM manifest” 无命中），全在 APK 的 dex 里

**做法**：
1. Debian 上装 jadx（或用 androguard / dex 字符串 + smali 读），反编译 0.7.5 的 classes.dex
2. 定位 manifest 的**数据结构**（字段名、类型）与**序列化格式**（大概率 JSON），
   以及校验逻辑（sorted/unique/canonical path、zstd frame 约束、content size 比对、trust store）
3. 反推：生成一个最小合法 artifact 需要哪些字段
4. 产出一份“如何构造 13 rootfs 的 rootfs_3rd.zst”的规格说明

**最初判定（保留追溯；签名项现按下方补充修正）**：
- manifest 格式能复现 → 任务 A 继续（造 13 rootfs 的 zstd+ustar+manifest，真机验证）
- manifest 涉及签名/密钥 → 判定“官方 ROM 被锁定”，任务 A 转为“借 0.5.4 底座 + 自建 13 引导”

**2026-12-09 补充判定**：【已证】信任公钥来自宿主 APK，且有 manifest 元数据覆盖路径；两仪是参考实现，项目没有保持原版 APK 不变的约束。【推断】建议先验证自控宿主能否信任自签 ROM，再按启动日志检查现有 13 的引导、loader、binder、图形契约。只有实际引擎障碍才支持调整底座；0.5.4 + 13 和逐步自建宿主均为备选，尚未开始实现。所有路线的 Android 13 启动均【未验证】。

**任务 A-1（依赖 A-0）：真机验证**
1. 13 的 `erofs_out/` 里 **没有顶层 `init`**（13 是 system-as-root 架构，init 在 `system/bin/init`）
   → 【历史实验假设，现已修正】不再据此要求仿 8.1 补顶层 init/default.prop/init.rc。包内 `launch.json` 明确用 `/system/bin/init second_stage`，且 0.7.5 prepare 检查 `rootfs/system/bin/init`。两者完整衔接仍未验证；应先查 second-stage 启动能力。
2. 13 是只读 erofs，0.7.5 要可写目录树 → 需重打包
3. 放入 App files 目录的 `rootfs_3rd.zst`，真机跑，看能否到 BOOT_COMPLETED

**在 A-0 出结论之前，不要设计 agent 原生层的具体实现**——教义七。

### 5.2 之后
- **B**：分析 libloader.so 拿路径重定向表（同时是路径纯净化的前提）
- **C**：反编译 TwoyiControlService（0.7.5 的 14 个新类之一）→ agent 控制面的现成对接点
- **D**：TwoyiSocketStream 握手协议
- **E**：13 的 bringup_minimal 跳过哪些服务
- **F**：秒开专项（agent 反复起停，产品命门）
- **G**：**agent 原生层设计**；官网现已有 Twoyi Twin，不再假设“两仪没做 agent”
- **H**：合规产品外壳

### 5.3 交接时的三条纪律
1. **结论必须带证据等级**（已证 / 推断 / 未验证），别把推断写成事实
2. **每推进一步就更新文档**（本目录），保持资产可重建
3. **别重新做已完成的调研**——先读 `00-资产位置索引.md` 和 `2026-12-09-两仪Twoyi项目参考-三版本解包与机制全解.md`

---

## 第 6 段：一页纸速记

```
终极目标：Agent 原生 OS —— 在封闭移动系统里撕开 agent 原生入口（新时代自动化入口）
         两仪只是零件来源，不是终点
硬约束：不编译AOSP / 必须可上架 / 不给su不做hook / 合规中性外壳
现状：  隔离、加载、Binder、图形等机制已有分层静态证据；闭源组件的完整契约、Android 13 运行和速度仍未验证
核心真相：两仪 = ELF解释器劫持式Fakechroot（无namespace无chroot无ptrace，普通App权限）
         13 guest 的 vbinder/gfxstream 相关路径有静态证据；不代表 host 端完整实现都已公开或可直接替换
         Java/framework 有大量可读信息；loader 与图形桥的私有部分仍有未恢复、未验证内容
下一步：A-0 已完成；按用户新意向评估自主运行底座，先补齐 loader 具体契约；0.7.5 作对照
第一道要自己解的题：libloader.so 的路径重定向表
产品待做：自主运行底座与 agent 原生接口；官网已有 Twin，不假设“两仪没做 agent”
教义：  不猜看证据 / 看见≠能复刻 / 合规是约束 / 抄机制不抄产品 / 先验证再投入
```

---

交接人备注：调研阶段已做到能力上限，且期间多次出现"我的推断被用户直觉纠正"的情况。
接手方请保持这个怀疑姿态——**这份文档里标【已证】的可以信，标【推断】的一律先验证再用。**
> **2026-12-11 Wayondroid 对照补核**：【已证/未验证】已固定公开仓库 yoro1836/wayondroid 提交 99f64b19a62500f03ee3b82175fe06ebcf54299c。其公开实现把免 Root Android 13 拆为 tawcroot 的 seccomp/SIGSYS + 用户态 ELF/exec、userspace Binder、Wayland/gfxstream 与 ROM 适配；README 自述 S24/Android 17 可启动，但项目标 alpha，rootless.md 与 boot 文档存在阶段不同步，不能当作本项目实测。详细证据见 web-evidence/2026-12-11/wayondroid-rootless-evidence.md。

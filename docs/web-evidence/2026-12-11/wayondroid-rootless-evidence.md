# Wayondroid：Android 13 免 Root 用户态运行层对照

> 取证日期：2026-12-11
> 对象：https://github.com/yoro1836/wayondroid
> 固定提交：99f64b19a62500f03ee3b82175fe06ebcf54299c（main，提交时间 2026-10-26 +09:00）
> 本机固定树：source-evidence/wayondroid-99f64b19/；540 个跟踪文件，约 4.0 MB。下文把源码/文档作为静态证据，不把 README 自述升级成独立设备验证。

## 1. 结论

【已证，固定源码/文档静态】Wayondroid 的目标与本项目高度重合：在普通 Android App、无 Root、无内核模块条件下启动完整 Android 13 guest 的 init、zygote、system_server、SurfaceFlinger 和应用。公开实现把问题拆成：

1. tawcroot：单进程 seccomp SECCOMP_RET_TRAP + SIGSYS 处理，避免 PRoot 的 ptrace tracer/tracee 往返；
2. 用户态 ELF mapper/exec 状态转移；
3. binderd：Unix socket、memfd 和 FD 传递实现 Binder/HWBinder/Vndbinder 通道；
4. Wayland 小型 compositor、共享帧缓冲和可选 gfxstream GPU 路径；
5. ROM 适配，补齐普通 App 无法提供的 lmkd、vold/FUSE、gralloc、输入和 64 位启动约束。

【已证，项目自述】README 声称在 Galaxy S24（Exynos 2400、Android 17、SELinux enforcing）启动 Waydroid LineageOS 20 / Android 13 镜像；同时明确标注 alpha，只测试该机型、32 位 guest 不支持、GPU 实验性、偶发启动卡住。更具体细节见同提交 docs/rootless.md 与 docs/rootless-boot.md。

【重要边界】docs/rootless.md 开头仍称当前需要 root、免 Root 为 Phase 4 路线，而 README 与 docs/rootless-boot.md 描述设备启动。因此仓库阶段文档不同步；设备可运行是项目自述，本项目尚未独立复跑。

## 2. 可复用的实现结构

### 2.1 执行层：把路径重定向具体化

【已证，固定源码】tawcroot/include/loader_elf.h、loader_map.c、loader_exec.c、loader_stack.c 和 exec_state.* 构成执行链：拦截 guest execve；在 SIGSYS handler 校验 ELF 并生成执行状态；手动映射 PT_LOAD 段并建立栈；用 memfd 序列化 bind、身份、argv/envp、auxv 和内部 fd；再进入 APK nativeLibraryDir 内可执行的 runner，恢复并跳转 guest ELF。

【推断】这与两仪已知的 ELF loader/interpreter 与路径视图属于同问题域但不是同实现。它具体暴露 runner 的边界：execve 连续性、ELF 段几何、初始栈/auxv、跨 exec 的 fd/bind 状态和 W^X 入口。

### 2.2 syscall/path 层：只拦截必须改写的调用

【已证，固定源码】filter.c 将选定的路径、exec、身份、挂载/namespace、网络和 Android 过滤器冲突调用送入 SIGSYS；普通 syscall 直通。handler.c 从 seccomp 数据和寄存器恢复 guest 调用，执行路径、fd、身份和 proc 视图处理，再写回返回值。

【推断】这可避免每个 guest syscall 都跨进程经过 ptrace tracer，适合启动和 system_server 的高 syscall 密度阶段；handler 的成本、阻塞行为、多进程 exec 仍需测量，不能称零开销。

### 2.3 Binder：不是把设备节点简单映射成普通 socket

【已证，固定源码】tawcroot/src/binder.c 与 binderd/binderd.c 有如下契约：

- guest 打开 /dev/{binder,hwbinder,vndbinder} 时连接用户态 Binder server；
- guest Binder fd 使用保留 fd 区间，poll/epoll 可见工作通知；
- 接收缓冲区由 memfd 映射；每个 guest 线程有独立连接和 staging memfd；
- 事务、offset、pointer buffer 与 FD 通过 Unix socket / SCM_RIGHTS 传递；
- 覆盖 node/ref、sync/oneway、嵌套调用、死亡通知、FD/FDA/PTR 对象和 context manager 等主要语义。

【未验证，项目文档自述】优先级继承、Binder freeze、oneway spam 检测、async space accounting 尚未实现；真实 servicemanager 与完整 Android 13 服务还需独立设备复跑。

### 2.4 ROM 适配：补内核/设备语义

【已证，固定源码与 docs/rootless-boot.md】rootless 准备流程至少包括：没有 AArch32 时改 ABI 和 ro.zygote 为 64 位并移除 32 位服务；把 /dev/binder* 接入用户态 binderfs；绑定 /dev/ptmx、/dev/pts；用 lmkd shim 替代依赖 PSI/memcg 的实现；用 vold/FUSE shim 使共享存储达到 MOUNTED；替换或删除无法启动的 32 位 HAL/VINTF 服务；关闭会等待真实输入硬件的 keychords；构造 guest 的 /proc、/sys、身份和 socket 视图；处理 abstract socket 命名、cwd 和跨 fork/exec 状态。

【推断】工作量核心不是解压 rootfs，而是逐项补齐普通 App 无法提供的内核/设备语义。

### 2.5 图形与输入

【已证，源码/文档静态】简化路径为 Waydroid hwcomposer → Wayland server → 共享帧缓冲；GPU 模式使用 gfxstream/rutabaga 与 AHardwareBuffer，软件模式走 wl_shm。输入经宿主通道转换为 Wayland touch/key，再由 guest hwcomposer 写虚拟 input FIFO，InputFlinger 读取。

【未验证】zero-copy、GPU 加速和可用性是项目自述；文档同时提及 fence 缺失导致撕裂风险、GPU 实验性和偶发启动卡住。它不等于两仪 0.7.5 图形协议的直接替代。

## 3. 性能证据

【已证，项目微基准】docs/tawcroot/exec-performance.md 给出 S24 exec 分段：internal exec 前约 223 µs，新 runtime main 到 guest entry 约 189 µs，exec marker 到 main 约 609 µs。压缩 exec-state 后受控 shell 中位数只改善 0.84%，作者拒绝采用更复杂的状态格式。这是 exec 微基准，不是 Android 冷启动、首帧或 system_server ready 数据。

【已证，项目自述】首次启动要解包镜像并编译应用，称耗时数分钟；后续启动更快，但 README 未列后续启动的设备、样本数、起止事件或分布。不能据此证明“1 秒容器”。

【已证，项目风险记录】guest 可运行 60+ 进程，Android 12+ phantom process killer 可能回收超限子进程，项目将其列为实际使用阻塞风险。这与本项目已有的驻留快返回边界相互印证。

## 4. 对自研路线的更新判断

【已证】现在有公开、可读且目标相同的第三方实现，说明普通 Android App + 用户态运行层 + 完整 Android guest 并非只能复用两仪私有二进制才能构想。它也证明 Binder、ROM 补丁、图形/输入和进程生命周期必须单独实现。

【推断】自研可以按以下顺序验证：现有 Android 13 镜像作为验收对象；自有 runner/loader 与路径视图；最小 Binder 闭环；先用共享内存 RGBA 完成首帧，再切 gfxstream/AHardwareBuffer；只为实际阻塞点加 ROM rc/prop/HAL shim；控制 guest 进程数并把驻留热返回作为非保证快路径。

【未验证】Wayondroid 是 GPL-3.0，TAWC 组件另有 MIT 许可，ROM 及镜像组件有各自许可；本笔记不构成法律结论。Wayondroid 不是可直接发行的现成底座：它标注 alpha，且未在本项目设备复跑。

## 5. 后续验证顺序

1. 从固定 checkout 制作 tawcroot 的接口表：loader、seccomp、exec-state、Binder wire、rootfs prep；不重做两仪 A-0。
2. 将两仪 Android 13 依赖逐项对应 Wayondroid 的公开补丁类别，区分通用概念与私有协议。
3. Debian 恢复后先验 runner P0：APK nativeLibraryDir 入口、最小 ET_DYN/ET_EXEC、栈/auxv、execve、线程/TLS、路径视图和退出码。
4. 之后分别记录 guest init、Binder ready、default display、zygote、system_server、Home 首帧、输入和 Agent ready；微基准不能替代这些指标。

## 6. 来源与固定文件

- README：https://github.com/yoro1836/wayondroid/blob/99f64b19a62500f03ee3b82175fe06ebcf54299c/README.md
- Rootless 设计：https://github.com/yoro1836/wayondroid/blob/99f64b19a62500f03ee3b82175fe06ebcf54299c/docs/rootless.md
- Boot 细节：https://github.com/yoro1836/wayondroid/blob/99f64b19a62500f03ee3b82175fe06ebcf54299c/docs/rootless-boot.md
- exec 微基准：https://github.com/yoro1836/wayondroid/blob/99f64b19a62500f03ee3b82175fe06ebcf54299c/docs/tawcroot/exec-performance.md
- 固定源码：source-evidence/wayondroid-99f64b19/


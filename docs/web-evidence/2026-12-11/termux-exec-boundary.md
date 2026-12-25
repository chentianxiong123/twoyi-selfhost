# Termux 执行入口与自研容器边界

核对日期：2026-12-11

## 结论

### 【已证，Termux 官方文档】它运行的是宿主 Android 用户态

Termux 的执行环境文档明确写着：程序直接运行在 Android host OS 上，使用宿主 Linux kernel 和 Android Bionic；默认不使用容器、chroot、proot、虚拟机或模拟器。Termux 的包按 /data/data/com.termux/files 这一固定前缀构建。

来源：

- <https://github.com/termux/termux-packages/wiki/Termux-execution-environment>

这说明 Termux 的成功不能直接证明“另一个版本的 Android 用户态”可以启动。它主要提供宿主 ABI 的命令行环境。

### 【已证，AOSP Android 10+ 文档与 Android 13 policy】普通 App 的直接 exec 有 W^X 边界

Android 10 的行为变更文档说明，target API 29 及以上的普通应用不能直接对可写 App home 中的文件调用 execve()。Android 13 app_neverallows.te 继续禁止普通 untrusted app 对 app_data_file/privapp_data_file 使用 execute_no_trans，同时保留了对可执行映射和受信任系统 linker 入口的不同规则。

来源：

- <https://developer.android.com/about/versions/10/behavior-changes-10#execute-permission>
- <https://android.googlesource.com/platform/system/sepolicy/+/refs/heads/android13-release/private/app_neverallows.te>
- <https://android.googlesource.com/platform/system/sepolicy/+/refs/heads/android13-release/private/untrusted_app_all.te>

### 【已证，Termux 官方技术文档】system-linker exec 是权限绕法，不是 guest 容器

Termux 的 termux-exec 文档记录了两条执行模式：直接执行和 system_linker_exec。在后者，拦截 exec() 系列函数，把目标文件路径作为参数交给 /system/bin/linker64（32 位则为 linker）；这样 SELinux 检查的是系统 linker 的执行，而不是可写 App data 文件的直接 execute_no_trans。同一文档明确指出：该拦截不能覆盖程序绕过 libc 直接发 execve syscall 的情况。

来源：

- <https://github.com/termux/termux-exec-package/blob/master/site/pages/en/projects/docs/technical/index.md>

### 【已证，Termux 官方技术文档】system-linker exec 有可见副作用

目标程序的 /proc/self/exe/comm 可能显示为 /system/bin/linker64，Termux 通过环境变量传递真实目标路径供特定程序修正。这种方式还依赖宿主 linker 能理解目标 ELF 及其依赖。

### 【推断】对自研 Android 运行层的直接含义

1. 可以把 system-linker exec 做成 P0 的独立“执行权限实验”：验证普通 App 能否启动一个宿主 ABI 动态 ELF，以及能否由它进一步进入一个 guest linker。
2. 不能把该实验通过写成“Android 13 已承接”。guest linker、guest Bionic、/system 与 /apex 路径、TLS/auxv、exec 连续性和服务 ABI 都仍需独立验证。
3. 对现有 Android 13 guest，优先级仍是自有 runner/mapper。原因是 guest 的 linker 可能与宿主 linker 版本、命名空间和库 ABI 不一致；仅把 guest ELF 路径交给宿主 linker 不能自动消除这些差异。
4. LD_PRELOAD 只能覆盖经过 libc 的调用。Android 13 libc/linker 中已有直接 svc syscall 路径的静态证据，因此路径视图不能只靠几个 preload wrapper。

### 【已证，Google Play 当前政策文字】发行时需要单列容器合规

Google Play 的 Device and Network Abuse 政策禁止从 Play 之外下载可执行代码（如 dex、JAR、.so），但对运行在虚拟机或解释器中的代码给出例外；同页新增“On-device Android Containers”段落，要求容器尊重被加载 App manifest 中的 REQUIRE_SECURE_ENV，不得绕过该标记或代理宿主 API。

来源：<https://support.google.com/googleplay/android-developer/answer/16559646?hl=en>

这不是技术可行性的证明，也不是审核通过的保证；它是产品设计必须提前纳入的公开门槛。是否能以 APK 内置、用户明确导入和受限能力面满足具体审核，仍【未验证】。

## 对两仪路线的重新定位

| 方案 | 已解决的边界 | 仍未解决的边界 |
|---|---|---|
| Termux system-linker exec | App 私有目录 ELF 的直接 exec 权限入口 | 独立 Android guest linker、路径视图、Binder/display/framework |
| 两仪式 ELF loader | 可在宿主进程中重建 guest ELF 启动状态，并提供路径/能力桥的设计参照 | 0.7.5 loader 全 ABI、13 端到端启动、图形与性能 |
| Wayondroid/tawcroot | 公开的用户态 ELF mapper、SIGSYS、exec-state 和 Binder 设计 | 本项目无 namespace/chroot 约束下的 Android 13 ROM 兼容与设备验证 |

## 下一项判决实验

在 Debian 恢复前不做大规模实现。恢复后先构造三个最小样本：

1. 宿主 Bionic 动态 ELF，经 system linker exec 启动并退出；
2. guest linker + 一个 guest 动态 ELF，只验证 linker/TLS/auxv/库路径；
3. 同一 runner 中一次 guest execve 子进程链。

每个样本都记录 targetSdk、文件标签、/proc/self/exe、加载器、错误码和是否绕过 libc。三个样本通过后，才把现有 Android 13 init 接入实验。

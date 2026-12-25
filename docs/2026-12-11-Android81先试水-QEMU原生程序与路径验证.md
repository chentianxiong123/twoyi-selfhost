# Android 8.1 先试水：QEMU 原生程序与路径验证

> **后续实测更新**：下文 §4/§6 保留最初失败对照；当前已隔离 faccessat 的实验路径问题，shell exec、fork/wait 均 PASS，原版 servicemanager 与 service list 通信成功。完整新增证据见 §9；这不代表完整 Android 启动。

## 1. 目标与当前判定

用户本轮明确：先用 Android 8 的旧版本试运行，允许缓慢推进，需要更多环境时再提出。

【已证，Debian/QEMU 实测】旧两仪 0.5.4 配套 Android 8.1 的原版 linker、libc、toybox 和 shell 已执行；自研 P0 加载器也能把控制权交给原版 linker。7 项程序级检查 PASS，shell 启动外部程序的一项检查 FAIL。没有启动完整 Android。

【已证，公开源码边界】旧公开提交 dd052a07a812 的 README_CN.md 明确：仓库是 App 源码，ROM 当时无法从源码构建；使用 APK 内预编译 rootfs。因此本轮对象准确称为“旧公开 App 版本配套的预编译 8.1 ROM”，不能称为从全套开源 ROM 源码构建。没有编译 AOSP，也没有编译或运行 Android App 壳。

## 2. 输入与资源拓扑

所有 ARM64 执行、编译、镜像读取均在 Debian，SSH 别名 debian。

| 资产 | Debian 路径或身份 |
|---|---|
| 旧 8.1 guest | ~/twoyi-work/extract/054/rootfs/ |
| 版本属性 | Android 8.1.0，SDK27，arm64-v8a |
| fingerprint | Android/twoyi_arm64/twoyi_arm64:8.1.0/OC/root03101833:user/test-keys |
| 试运行输出 | ~/twoyi-work/selfhost-research/android81-repro/ |
| 自研 loader | ~/twoyi-work/selfhost-research/p0-runner-auxv/p0_runner |
| 原始失败/首次对照 | ~/twoyi-work/selfhost-research/android81-diagnostic/ |

【已证，文件 SHA-256】linker64 为 d7cecd4483081d627cfe15aca90a996032b5fbcfd209e47663a85967282bfdb1；libc.so 为 c33f632b93fcf3a817efbfd4d22704f51b43d19de4201ecd9b05ab607104d391；toybox 为 b5dd891f6ae41d01847df44f2e936a97b9dbe36c7f01493df1416071e4835f95；sh 为 ca1a8a81d1d72b6b8122f810f31bb1e10128784e93dcf3b1ddd6f3935fcc626e。完整输入身份见 [输入清单](web-evidence/2026-12-11/android81-qemu/android81-input-files.json)，另含 0.7.5 的 8.1 静态对照，本轮未执行该版本。

【已证，实验布局】QEMU prefix 仅建立三条指向原 guest 的软链：system、vendor、data/data/io.twoyi/rootfs。true/false 是同一原版 toybox 字节的副本，sh 也逐字节核对。没有改原镜像或向宿主 /data 写入。该 prefix 是诊断辅助，不是自研路径层或隔离边界。

【已证，旧公开源码对照】app/rs/src/lib.rs:97 的 working_dir 明写 /data/data/io.twoyi/rootfs，与本次库搜索及文件打开日志的根前缀一致；运行观测没有依赖把旧源码推断成未见过的新版实现。

## 3. 工具与复跑

【已证，工具】QEMU user 10.0.13；ARM64 GCC 14.2.0-19；binutils 2.44-3。QEMU 和交叉工具链均由 Debian deb 包解包到项目 tools 目录，无 sudo/dpkg 系统安装、无 binfmt 注册。交叉工具链 8 个包共下载 42,197,524 字节，包哈希登记在 ~/twoyi-work/tools/aarch64-gcc-14/provision.json。

脚本源：[probe_android81_qemu.py](a0-tools/probe_android81_qemu.py)。Debian 副本在 ~/twoyi-work/selfhost-research/。执行：

```bash
python3 ~/twoyi-work/selfhost-research/probe_android81_qemu.py \
  --root ~/twoyi-work/extract/054/rootfs \
  --qemu ~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64 \
  --runner ~/twoyi-work/selfhost-research/p0-runner-auxv/p0_runner \
  --out ~/twoyi-work/selfhost-research/android81-repro \
  --probe-exec
```

【已证，脚本行为】每个子进程最长 12 秒，core 限额为 0；输出命令、输入哈希、stdout、stderr 和逐项判定。脚本自身退出不代表全部检查通过，须读 observations.json。它只测本节命令，不启动 init 或服务。

## 4. 验收成果

【已证，完整记录】[observations.json](web-evidence/2026-12-11/android81-qemu/observations.json)。

| 实际检查 | 结果 |
|---|---|
| QEMU 直接运行旧 toybox true / false | PASS，分别退出 0 / 1 |
| 自研 loader → 旧 linker → 旧 toybox true / false | PASS，分别退出 0 / 1 |
| 旧 toybox echo | PASS，准确输出 ANDROID81_QEMU_OK |
| QEMU 直接运行旧 shell，内建 read/case/echo 读取版本 | PASS，输出版本及标记 |
| 自研 loader → 旧 shell，同一内建脚本 | PASS，输出版本及标记 |
| 自研 loader → 旧 shell → exec 外部 toybox | FAIL，退出 127，无成功标记 |

两项 shell 成功输出均为：

```text
ro.build.version.release=8.1.0
ANDROID81_SHELL_OK
```

【已证，运行路径】脚本请求 /system/build.prop，QEMU syscall log 中实际 openat 路径已是 /data/data/io.twoyi/rootfs/system/build.prop，成功返回 FD3。路径在进入 QEMU 的 syscall 处理前已经被 guest 改写。这是旧 guest 自带路径重定向的运行证据；QEMU 又负责把这个前缀映射到 Debian 资产位置。不能据此宣称自研完整路径层已实现。

## 5. 踩坑与错误判定

【已证，首轮失败】只给 QEMU -L 原 guest 根时，linker 会找 /data/data/io.twoyi/rootfs/system/lib64/liblog.so，返回 ENOENT，并输出 CANNOT LINK EXECUTABLE。加上述诊断 prefix 后同批原字节文件运行通过。错误起因是两仪 App 私有根位置不匹配，不能写成“8.1 不支持 QEMU”。

【已证，判定修正】linker 失败也会退出 1，故不能仅因 false 返回 1 就算通过。SIGSEGV 的 rt_sigaction 注册不是实际收到 SIGSEGV，故也不能用该单词全局匹配判崩溃。最终记录同时检查退出码、输出与真实 fatal/信号行。

【已证，shell 探针修正】该旧 shell 的 printf 并非本次环境可用的内建命令；首次探针因 printf: not found 未输出标记，尽管最后 exit 0，仍判 FAIL。改用 echo 内建命令后两种入口均 PASS。

## 6. 当前外部启动失败定位

【已证，实测】exec 外部 toybox 的检查没有走到 execve。先 newfstatat 同一路径成功，再 faccessat(..., X_OK, ...) 返回 ENOENT，shell 报 not found。目标和 prefix 下目标在宿主均有执行权限，模式 0755。

【已证，QEMU 同版本公开源码】QEMU v10.0.13 linux-user/syscall.c:10030 的 faccessat 直接调用 faccessat(arg1, p, arg3, 0)，没有 path(p)；12185 附近的 newfstatat 调用 fstatat(arg1, path(p), ...)。faccessat2 同样直接用 p。源 URL/哈希/选段见 [QEMU 源码摘录](web-evidence/2026-12-11/android81-qemu/qemu-faccessat-source-check.json)；完整源码留 Debian。

【推断，受到实测与源码共同支持】QEMU -L 的路径兼容不完整，导致此处 stat 成功而 access 失败。日志显示的 faccessat 第四寄存器杂值不是已证根因：该版本处理 TARGET_NR_faccessat 时实际传 flags=0。当前证据不能判定外部 exec 链路本身、两仪 loader 或 ARM64 内核加载已失败，因为尚未进入 execve。

## 7. 自研决策与环境需求

【推断】先以这份 8.1 fixture 继续验证进程链和服务前置条件，能更快暴露机制边界。QEMU 前缀只能作为实验便利，不能替代产品自研的 open/access/stat/exec 一致路径语义。不要立即跳完整图形或速度优化。

【已证，当前环境足够】本轮不需追加设备或完整 AOSP。先解决或隔离 faccessat 的测试环境障碍，再验证真正的 exec 跳转与进程连续性。若需 QEMU 自身的修补，应只在 Debian 实验工具内独立记录，不能把工具修补算作 Android 产品实现。

【未验证】init、属性服务、真实 Binder 事务、Zygote、ART、SurfaceFlinger、桌面、普通 Android App 的 UID/SELinux/发行条件、冷启动和驻留回返耗时。到 App 权限与图形/速度验证时，再明确提出真实 Android 设备需求。QEMU user 不是完整 Android 模拟器宿主。

## 8. 相关收尾：13 的入口故障已因果验证

【已证，单项修复和同编译器对照】在转 8.1 前已完成 13 的 AT_SECURE 实验：旧自研 runner 同批 true/false 均在地址 0x135 崩溃；只补充继承的 AT_SECURE auxv 后分别退出 0/1。自研 runner 不替代真实 linker 的重定位/TLS。已有 10 项映射/glibc 回归全通过。完整证据和局限见独立 Android13 底座报告新增 §13；之后运行试水主线按用户要求转为 8.1。

## 9. 实验路径重定位、exec 与用户态 Binder 的运行检查点

【已证，Debian/QEMU 实测】隔离前述 QEMU prefix 的 faccessat 差异后，旧 shell 的直接 exec 与 fork→exec→wait 两项检查均 PASS，正确输出标记，退出 0。先前默认 execve 目标为 `/data/data/io.twoyi/loader64`，缺文件时返回 ENOENT；设置 `TYLOADER` 后进入实验 helper。这是旧 guest 的 loader 重入运行证据。

【已证，实验方法】只修改独立副本中的等长根字符串：`/data/data/io.twoyi/rootfs` → `/home/a1/twoyi8-lab-rootfs`，linker64 替换 1 处、libc.so 替换 2 处，无指令补丁。alias 指向 `~/twoyi-work/selfhost-research/android81-relocated/root/`。原 guest 资产未修改。脚本为 [relocate_android81_fixture.py](a0-tools/relocate_android81_fixture.py)，输入/输出哈希见 [relocation-manifest.json](web-evidence/2026-12-11/android81-relocated/relocation-manifest.json)。

【已证，实验 helper 边界】[qemu_twoyi81_exec_helper.c](a0-tools/qemu_twoyi81_exec_helper.c) 是 Debian x86_64 静态程序，根据 TYLOADER/T81_QEMU/T81_ROOT 重新执行 QEMU 与 guest 目标；exec 保留 PID，fork 场景出现子 PID 和正确 PPID。不需要 root/binfmt。该 helper 不是手机产品运行层；这两项入口是 QEMU 直接旧 shell，尚未证明自研 P0 runner 的完整 env/exec 链。命令、环境、输出与 syscall 见 [helper-execution-results.json](web-evidence/2026-12-11/android81-relocated/helper-execution-results.json)。

【已证，可写目录分离】实验 overlay 中 dev/data/cache/mnt/storage/proc/sys 原为本次创建的软链，将其替换为新的空目录后再启动服务，避免服务写入原 guest。目录清单见 mutable-projection.json。

【已证，Binder 请求/响应】原版8.1 `system/bin/servicemanager` 在 QEMU 下存活，创建 `dev/vbinder/bcs`、`bhs`、`bis` 三个 Unix sockets。独立运行原版 `system/bin/service list` 返回 0，输出 `Found 0 services:`；syscall 显示 connect、memfd_create、send/recv，manager 的 guest pthread 在本进程工作。最后 SIGTERM + wait 清理 manager，最终 -15；本项没有常驻后台服务。证据见 [binder-first-results.json](web-evidence/2026-12-11/android81-relocated/binder-first-results.json) 及同目录双方完整日志。

【已证，8.1 静态依赖】8.1 使用独立 `system/lib64/libvbinder.so`，导出 virtual_binder_driver_main/open/ioctl/mmap；servicemanager/libbinder 依赖它，driver 为 /dev/vbinder。不能把独立库布局套给13的 Alibbinder.so。

【推断】运行证据支持“普通进程中的用户态 Binder 服务可通过 Unix socket 承载部分 Binder 协议”，足以推进小型服务注册、查找与实际对象调用；目前尚不能推出完整 Android framework 所需语义均已覆盖。

【未验证】服务注册/对象RPC、FD/death/reentrancy 等语义；init/属性服务、Zygote/ART、图形/桌面、普通 Android App 权限域/发行、冷启动与热返回耗时。下一项为小服务端注册后由另一进程查找并调用，使用公开 AOSP8.1 binder C helper 作为测试端。当前环境可继续，无新增设备请求。

## 10. Bionic 自编探针与真实场景边界

【已证，工具运行记录】已有 ARM64 GCC 编译的小型程序能由旧 linker/Bionic 执行，调用旧 libvbinder.so 的 open、version-query、mmap；成功客户端 PID4931 输出 VBINDER_OPEN_VERSION_MMAP_OK，退出0，manager最后-15，已清理。成功客户端完整日志未写文件，此项来源是工具返回的stdout/退出码/syscall尾部；build/binder-probe.stdout/stderr仍是较早无manager时的OPEN_FAIL，不能拿它们证明成功。检查点见 [transcript-checkpoint](web-evidence/2026-12-11/android81-relocated/bionic-vbinder-probe-transcript-checkpoint.json)。version query没有断言返回的具体协议版本。

【已证，构建限制】探针使用小型CRT入口与现有交叉GCC头文件，显式链接guest libc/libvbinder，而非glibc运行时；并非完整NDK构建。初次main输出后在退出清理阶段SIGSEGV，故探针暂覆盖exit为直接exit_group才退出0。崩溃根因尚未定位，不能称Bionic CRT完整通过。此绕行只用于验证活跃过程中的Binder入口。

【已证，当前后台状态】状态核对时Debian没有本项目qemu-aarch64或Ghidra分析进程。

【推断，使用范围】Debian x86_64+QEMU user适合验证guest程序的加载、路径、进程链和IPC协议；它转换ARM64指令和syscall，还使用实验根字符串替换、宿主helper，不能模拟普通Android App的UID/SELinux/seccomp/可执行映射/后台回收条件，也不能测手机启动速度。现在仍依赖旧两仪guest改造库，不是独立自研运行层已完成。

【未验证】注册→查找→对象RPC、完整init/Zygote/ART/图形/桌面、普通Android App免Root运行、冷启/热返回性能。建议完成小型IPC闭环后尽早转普通App真机验证；所需为可安装测试APK、USB adb可用的ARM64 Android手机，记录系统/厂商/targetSdk，保持无Root。需要时另做冷启/热返测量，不能把跨架构QEMU用时外推。

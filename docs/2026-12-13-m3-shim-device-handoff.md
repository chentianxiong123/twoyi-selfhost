# M3 设备集成：进度与断点（2026-12-13 夜）

> **已被取代（2026-12-14）**：本文记录的「JUMP 后 SIGSEGV、未定位」断点已经闭环。
> 两个真实根因（RET_TRAP 的 PC 不能再 +4；guest linker 覆盖 SIGSYS handler）已修复，
> 13 guest shim 在真机 3× 通过，guest `/system/bin/true` 退出 0。
> 最新结论、证据表和风险见 [M3 设备验收：13 guest loader shim 3× 通过](2026-12-14-m3-shim-device.md)。
> 本文保留作排查历史。

## 0. 一句话状态

M3 的**工程链路已全部打通**（assets 提取 → fork → shim 进程内 handoff → 报告回传），但 guest linker 在 `JUMP` 之后立刻以 **SIGSEGV（status=0xb）** 死亡，**第一个被 trap 的 syscall 之前**就崩，一个 `TRAP` 都没记录。已定位到一个真实缺陷（入口 `x0` 未设）并修复，但修复后仍崩，崩溃点尚未定位。**下一步就是抓这个 SEGV 的 pc**（代码已改好、未验证）。

## 1. 已完成（本轮全部落库）

### M1 最小可重定位 13 rootfs（提交 `fbee850`）

- `path-trap/tools/make_guest13_min.py`（新增 `--flatten`）
- `path-trap/guest13-min.manifest`：23 文件 / 8,726,339 B，QEMU_RC=0
- 文档 `docs/2026-12-13-guest13-min-rootfs.md`
- 展平版（APK asset 用）：Debian `~/twoyi-work/selfhost-research/guest13-flat`，12MB，23 文件，`make_guest13_min.py ... --flatten` 可重建

### M2a ELF 映射 + auxv + 跳转（提交 `7ada312`）

- `path-trap/loader-shim/loader_shim.c`、`guest_ok.c`
- QEMU：`GUEST_OK`，rc=0

### M2b 双镜像 handoff + AT_FDCWD TRAP（提交 `5573227`）

- `--root ROOT EXE_REL`：映射 main + `system/bin/bootstrap/linker64`，`AT_BASE` 指向 linker
- TRAP：`openat/newfstatat/faccessat/readlinkat`，仅 `args[0]==AT_FDCWD`
- `translate()`：`/proc`、`/dev`、`/sys` 与宿主 root 前缀 → `host_root_fd`；其余 → `guest_root_fd`；拒 `..`
- `readlinkat("/proc/self/exe")` 伪造为 `/system/bin/bootstrap/linker64`
- QEMU `SHIM_NO_TRAP=1`：linker 进入、读 auxv、开始解析 main 的 NEEDED（`libcrypto.so not found` 是路径层未开的预期结果）
- 文档 `docs/2026-12-13-loader-shim-m2b.md`

### M3 设备集成（本轮新增，**未提交，见 §4**）

- `loader_shim.c`：`shim_run_root()` 导出为非 static，可被 JNI 直接调用（**fork 后进程内跳转，不 execve**，避开 Enforcing 下 app_data_file 执行限制）
- `path_trap_jni.c`：新增 `nativeRunShim(root, report)` —— `fork()` → 子进程 `setenv(SHIM_REPORT)` + `shim_run_root(root,"system/bin/true")` → 父进程 `waitpid` + 读 report
- `MainActivity.java`：`ensureGuestRoot()` 递归提取 `assets/guest13-flat` → `filesDir/guest13-min`；调用 `runShim`；结果写 `files/shim_probe_report.txt`
- `build.sh`：编译时带 `-DSHIM_LIB` 并链接 `loader_shim.c`；`aapt2 link -A assets/`
- APK：`build/guest-path-probe-shim.apk`（4,770,415 B，sha256 `4be587fc9a67133d029e72610ff7cfca208f8419a0db4b12623076a1ff834073`）、`build/guest-path-probe-shim-notrap.apk`（`-DSHIM_NO_TRAP_DEFAULT`）

## 2. 设备实测结果（UID 10450，Android 13，Permissive）

`files/shim_report.txt`（子进程写）：

```text
MODE=root
ROOT=/data/data/com.twoyi.sandboxprobe/files/guest13-min
EXE=/system/bin/true
LINKER=/system/bin/bootstrap/linker64
MAIN_BASE=0x7d26a87000
MAIN_ENTRY=0x7d26ab3000
LINKER_BASE=0x7d267a2000
LINKER_ENTRY=0x7d267f62f0
SP=0x7d26a86e50
TRAP_SKIPPED

JUMP pc=07d267f62f0 sp=0x7d26a86e50
```

`files/shim_probe_report.txt`：

```text
SHIM pid=32468 status=0xb exited=0 exit=-1
...（同上）
SUMMARY FAIL
```

结论：`status=0xb` = **被 SIGSEGV 杀死**；`JUMP` 之后无任何输出，**连第一个 TRAP 都没到**，且**我们装的 SIGSEGV handler 也没打印**（当时的 build 里 handler 在 `SHIM_NO_TRAP` 分支之后才装，所以确实没装 —— 已改）。

## 3. 已定位的缺陷与修复（已改代码，未验证）

1. **入口 `x0` 未设置（真实缺陷）**。`__dl___linker_init` 第一条指令是 `ldr x10, [x0], #8`（读 `argc`），内核进入 interpreter 时 `x0 = sp`。原 shim 只 `mov sp`，JNI 路径下 `x0` 是残值 → 读 `[x0]` 即崩。**已修**：`jump_to()` 改为 `mov x0, sp; mov sp, sp; br entry`。
   - 但修复后仍 `status=0xb` → 还有第二个原因，未定位。
2. **SIGSEGV handler 装配位置错误**。原先在 seccomp 成功之后才装，`SHIM_NO_TRAP` 时完全没装，导致诊断真空。**已修**：`install_trap()` 一进来先 `sigaction(SIGSEGV)`，再处理 seccomp 分支。
3. **诊断输出**：`TRAP n nr=… path=… -> ret=…`（纯 raw `svc`，不用 `snprintf`，避免在 SIGSYS handler 里 malloc）；`JUMP pc/sp`；`SEGV pc/addr`。

**待办第一件事：重装带新诊断的 APK（`-DSHIM_NO_TRAP_DEFAULT`），读 `shim_report.txt` 里的 `SEGV pc=… addr=…`。**

## 4. 未提交的本地改动（下次开工先 `git status`）

- `path-trap/loader-shim/loader_shim.c`（`shim_run_root` 导出、`x0` 修复、SEGV handler 前置、TRAP/JUMP/SEGV 诊断、`trap_num`、`SHIM_NO_TRAP_DEFAULT`）
- `path-trap/android-probe/jni/path_trap_jni.c`（`nativeRunShim`）
- `path-trap/android-probe/src/.../MainActivity.java`（asset 提取 + shim 调用）
- `path-trap/android-probe/build.sh`（`-DSHIM_LIB`、`-A assets`）
- `path-trap/tools/make_guest13_min.py`（`--flatten`）
- 未跟踪：`path-trap/android-probe/assets/`（12MB 派生件，**按设计不入库**）、两个 shim APK（证据，入库）

## 5. 环境状态

- 设备：`192.168.31.124:5555` 在线，**已装 `guest-path-probe-shim-notrap.apk`**（旧诊断版本，缺 §3.1/§3.2 修复）
- 设备上遗留：`/data/data/com.twoyi.sandboxprobe/files/guest13-min/`（23 文件，12MB）
- Debian：**本轮最后一条 ssh 返回 `No route to host`**（`192.168.31.12:22`）。可能睡眠/网络变化。下次先用 `ssh -o ConnectTimeout=5 debian true` 确认；若仍不通，M3 不依赖 Debian（APK 与 assets 本机已有）。
- 本机：Android SDK `28.2.13676358` NDK + build-tools 35.0.1 构建正常

## 6. 下次开工顺序（建议）

1. 重装新诊断 APK → 读 `SEGV pc/addr` → 判断崩溃在 linker 入口附近还是更深处。
2. 若 `pc` 就在 `LINKER_ENTRY`：怀疑 **BTI/PAC**（app_process64/JNI 均带 BTI 属性，`br` 到非 landing pad 会异常）；对策：改用 `blr`，或在 entry 前加 `bti c` 检查；也可实验 `-mbranch-protection=none` 重建 JNI 观察差异。
3. 若 `pc` 在更深处（linker 自举中）：检查 `AT_PHDR/AT_PHENT/AT_PHNUM`（主程序 phdr）、`AT_BASE`、`AT_RANDOM` 指针有效性、`AT_EXECFN` 字符串；用 `--root` 在本机 QEMU 复现同参数（QEMU 不走 TRAP，但 handoff 逻辑相同）。
4. 对照实验：把 shim 编译成独立静态可执行，用 `execve` 跑同一 root（Permissive 下可行），若 exec 路径正常而进程内路径崩，则问题锁定在"继承的进程状态"（BTI/TLS/信号栈）。
5. 通了之后：3× 连续验收 + 写 `docs/2026-12-14-m3-shim-device.md` + 更新 `00-资产位置索引.md`。

## 7. 不要做的事（避免重复踩坑）

- 不要把这次 SIGSEGV 归因为"USER_NOTIF 不可用"或"13 不可行"（与 seccomp 无关，当前 build 根本没开 filter）。
- 不要在 SIGSYS/SIGSEGV handler 里用 `snprintf`/`malloc`（已改为 raw `svc` 手写数字）。
- 不要假设 `SHIM_NO_TRAP` 时也有 SIGSEGV handler（已修，但旧 APK 没有）。
- QEMU user 不能验证 guest seccomp TRAP（filter 在 host 内核按 host arch 判定）；TRAP 只能在设备验。

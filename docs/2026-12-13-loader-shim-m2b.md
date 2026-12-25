# Loader shim M2b：双镜像 handoff + AT_FDCWD TRAP（2026-12-13）

## 0. 目标

在 M2a 的 ELF/auxv 基础上，做真实 13 入口：

- `--root ROOT EXE_REL`：同时映射 main 与 `ROOT/system/bin/bootstrap/linker64`；
- `AT_BASE = linker.bias`，`AT_PHDR/ENTRY/PHNUM` 指向 main；
- 跳 linker entry，让 stock AOSP linker 自己加载 libc/依赖；
- 跳转前安装 **AT_FDCWD-only** TRAP（`openat/newfstatat/faccessat/readlinkat`）；
- `readlinkat(AT_FDCWD, "/proc/self/exe")` 伪造为 `/system/bin/bootstrap/linker64`；
- handler 全 raw `svc`，不碰 TLS（guest linker 会重设 TLS）。

## 1. 代码

`path-trap/loader-shim/loader_shim.c`：

- `--root` 模式：`realpath(root)` → `guest_root_fd`；`host_root_fd = open("/")`；两个 ELF 分别 `elf_load`；`build_stack(..., linker.bias)`。
- TRAP 过滤器：只 trap `args[0] == AT_FDCWD` 的四类 syscall；handler 内部 `openat(rootfd, ...)` 的 dirfd 不是 AT_FDCWD，天然不递归。
- `translate()`：
  - `/proc`、`/dev`、`/sys` → `host_root_fd`（透传）；
  - 宿主 root 前缀（linker 经 `/proc/self/fd` canonicalize 后的路径）→ `host_root_fd`；
  - 其他绝对路径 → `guest_root_fd`；
  - 相对路径 → `guest_root_fd`；拒绝 `..`。
- `SHIM_NO_TRAP=1`：跳过 seccomp，用于 QEMU 验证 ELF/auxv handoff（QEMU user 不能测 guest seccomp：filter 会在 host 内核按 host arch 判定）。

## 2. QEMU 无 TRAP handoff 验证

```sh
cd ~/twoyi-work/selfhost-research
MIN=$PWD/guest13-min
SHIM_NO_TRAP=1 SHIM_REPORT=/tmp/shim_report.txt \
  ~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64 \
  ./loader-shim/loader_shim --root "$MIN" system/bin/true
```

report：

```text
MODE=root
ROOT=/home/a1/twoyi-work/selfhost-research/guest13-min
EXE=/system/bin/true
LINKER=/system/bin/bootstrap/linker64
MAIN_BASE=0x79a576780000
MAIN_ENTRY=0x79a5767ac000
LINKER_BASE=0x79a57649b000
LINKER_ENTRY=0x79a5764ef2f0
SP=0x79a57677fa80
TRAP_SKIPPED
```

stderr：

```text
linker: Warning: failed to find generated linker configuration from "/linkerconfig/ld.config.txt"
CANNOT LINK EXECUTABLE "/system/bin/true": library "libcrypto.so" not found: needed by main executable
```

解释：

- **handoff 成功**：linker 已被进入，读到了 `AT_BASE`/`AT_PHDR`/`AT_ENTRY`，开始解析 main 的 `DT_NEEDED`，并尝试打开 `/linkerconfig`、`libcrypto.so`。
- 失败点正是**路径层缺失**：没有 TRAP 时，`/linkerconfig`、`/system/lib64` 落到宿主根，当然找不到。开 TRAP 后由 `guest_root_fd` 映射到 min root。
- 这不是“linker 不兼容”的证据；不要把它当成 13 不可行的结论。

## 3. 已证 / 未证

- 【已证】双镜像映射、`AT_BASE`、main 的 `AT_PHDR/ENTRY`、新栈、跳 linker entry；linker 能进入并读 main 的 NEEDED。
- 【已证】raw 模式回归仍通过（`GUEST_OK`）。
- 【未证】**TRAP 本身**：QEMU user 的 seccomp 作用于 host 进程，不能替代 App 内 guest seccomp；必须在 UID 10450 设备上测。
- 【未证】`/proc/self/exe` 伪造在真实 linker 上的效果；`/linkerconfig`/`libcrypto` 的实际打开链；App 的 zygote seccomp 与 shim filter 叠加。

## 4. 下一步 M3（设备）

1. NDK static 构建 shim（bionic，非 Debian glibc），避免 Android 运行期差异。
2. 最小 root（M1）作为 APK asset；Java 递归复制到 `filesDir/guest13-min`；shim 复制到 `filesDir/loader_shim` 并 `chmod 0755`。
3. JNI `nativeRunShim(root, shim, report)`：`fork` + `execve(shim, [shim,"--root",root,"system/bin/true"], env)`；`SHIM_REPORT=<filesDir>/shim_report.txt`；父进程 `waitpid`，读 report。
4. 设备 UID 10450 验收：
   - `true` 退出 0；
   - report 含 `TRAP_INSTALLED` 和若干 `T`；
   - linker 不再报 `libcrypto.so not found`；
   - 3× 连续通过。
5. 若失败，优先看 report 的 `T` 数量与 logcat 的 SIGSYS；再决定 `/proc/self/exe` 伪造、root 前缀剥离或 min root 补 `data` 目录。

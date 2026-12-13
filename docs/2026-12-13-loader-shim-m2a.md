# Loader shim M2a：ELF 映射 + auxv + 跳转（2026-12-13）

## 0. 目标

先把内核在 `PT_INTERP` 场景下做的事做对：映射 guest ELF、构造初始栈/auxv、跳到 `e_entry`。**这一版不带 root/TRAP**，只验证装载器核心；M2b 再接 13 stock linker 和 seccomp。

## 1. 代码

- `path-trap/loader-shim/loader_shim.c`
  - `elf_load()`：解析 ELF64/AArch64；ET_DYN/ET_EXEC；`PT_LOAD` 的 `mmap`、BSS 清零、`AT_PHDR/AT_ENTRY` 的 bias。
  - `build_stack()`：标准 `argc/argv/envp/auxv` 布局；`AT_PHDR/PHNUM/PHENT/ENTRY/BASE/EXECFN/RANDOM/PLATFORM/HWCAP/UID...`；16 字节对齐的 `sp`。
  - `jump_to()`：`mov sp, x; br entry`，**不 exec**。
- `path-trap/loader-shim/guest_ok.c`：静态 PIE，raw `write("GUEST_OK\n")` + `exit(0)`，无 libc/无重定位依赖。

## 2. 构建与运行（Debian）

```sh
cd ~/twoyi-work/selfhost-research/loader-shim
CC=~/twoyi-work/tools/aarch64-gcc-14/root/usr/bin/aarch64-linux-gnu-gcc-14
QEMU=~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64
$CC -O2 -static -o loader_shim loader_shim.c
$CC -O2 -nostdlib -static-pie -fPIE -Wl,-e,_start -o guest_ok guest_ok.c
$QEMU ./loader_shim ./guest_ok
```

实测输出：

```text
SHIM: entry=0x715ea85ce240 phdr=0x715ea85ce040 sp=0x715ea85cdaf0
GUEST_OK
QEMU_RC=0
```

## 3. 已证 / 未证

- 【已证】ET_DYN guest 的 `PT_LOAD` 映射、BSS、`AT_PHDR`、`AT_ENTRY`、新栈、`sp` 对齐、跳转可用；静态 PIE guest 能正常 `write`/`exit`。
- 【已证】shim 自身不 `exec`，所以后续装 SIGSYS handler 不会被 exec 重置（M2b 的关键前提）。
- 【未证】ET_EXEC 的真实 guest；13 stock linker 的双镜像 handoff；`AT_BASE`/linker 自举；seccomp TRAP；`/proc/self/exe` 伪造；设备 UID 10450。

## 4. M2b 设计（下一版）

1. `--root ROOT EXE_REL [args...]`：
   - 映射 `ROOT/EXE_REL`（main）与 `ROOT/system/bin/bootstrap/linker64`（linker）；
   - `AT_BASE = linker.bias`，`AT_PHDR/ENTRY` 指向 main，`AT_EXECFN = /EXE_REL`；
   - 跳到 linker entry，让 stock linker 自己加载 libc/依赖。
2. 在跳转前安装 `AT_FDCWD`-only 的 TRAP（`openat/newfstatat/faccessat/readlinkat`）：
   - `guest_root_fd` 服务 `/system`、`/apex`、`/linkerconfig`、`/data`；
   - `host_root_fd` 透传 `/proc`、`/dev`、`/sys` 和宿主 root 前缀路径；
   - `readlinkat(AT_FDCWD, "/proc/self/exe")` 伪造为 `/system/bin/bootstrap/linker64`，否则 linker 从 shim 路径推 root 会错；
   - handler 全部用 raw `svc`，不碰 bionic/glibc TLS（guest linker 会重设 TLS）。
3. 13 最小 root（M1）作为 fixture；QEMU 先测 `--root` 的 ELF/auxv（可 `-DSHIM_NO_TRAP`），设备再测 TRAP。

## 5. 边界

- 当前 shim 是 Debian aarch64 gcc 的 glibc static 原型；设备版应换 Android NDK static（bionic），避免 glibc/Android 运行期差异。
- M2a 的 QEMU 成功不等于设备通过；UID/SELinux/zygote seccomp 仍以 M3 设备报告为准。

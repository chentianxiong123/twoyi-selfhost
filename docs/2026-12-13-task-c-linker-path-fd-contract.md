# 任务 C：Android 13 linker 的 path/FD 合约（从 trace 抽取）

## 0. 材料与边界

- 输入：`path-trap/android13-true.strace`（474 行，单线程，linker 在 `/system/bin/true` 启动后失败于 `libc.so not found`）。**2026-12-13 复核：libc 实体存在，失败是绝对符号链接按宿主根解析造成的假象；见 §6。**
- 来源：**Debian/QEMU 上的既有 trace，不是手机 trace**（文档已注明）。其中 `/system`、`/vendor`、`/data`、`/linkerconfig` 等绝对路径能成功，是实验环境做了 bind/挂载类铺垫；**不能当作手机上的路径事实**。
- trace 只覆盖 linker 自举与命名空间根建立，**没有 `execve`，没有 libc 加载完成**；因此本合约只约束 P1 的“打开/读链/探测”层，不回答 exec/子进程。
- 抽取脚本：`path-trap/tools/extract_linker_contract.py`（可重跑）。

## 1. 关键序列（按启动顺序）

| 阶段 | 调用（节选） | 说明 |
|---|---|---|
| 自识别 | `readlinkat(AT_FDCWD, "/proc/self/exe") = 70` | 先问“我是谁” |
| 根 fd | `openat(AT_FDCWD, "<rootfs>", O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_PATH) = 3`；`fcntl(3,F_DUPFD_CLOEXEC,3) = 4` | 根 fd + dup |
| 可执行解析 | `openat(4,"system",O_PATH|O_NOFOLLOW|O_CLOEXEC)=5` → `openat(5,"bin",...)=6` → `openat(6,"true",...)=7` → `fstat(7)` → `readlinkat(7,"") = "toybox"` → `close(7)` | **逐 token、O_PATH、O_NOFOLLOW、fd 级 readlink**；`true` 是符号链接 |
| 目标重开 | `openat(6,"toybox",O_PATH|O_NOFOLLOW)=7` → `close`；`openat(6,"toybox",O_RDONLY)=7` | 解析到真实文件后再用 O_RDONLY 打开 |
| linker 定位 | 重走 `system/bin/linker64`（O_PATH + `readlinkat(10,"")`），再试 `apex/com.android.runtime/bin/linker64` | 两个候选：/system/bin 与 APEX |
| bionic 初始化 | `faccessat(AT_FDCWD,"/dev/urandom",R_OK)=0`；`newfstatat("/dev/__properties__")=ENOENT`；`newfstatat("/proc/self/exe")=0` | /dev 属性区在 trace 环境不存在 |
| ld.config | `newfstatat("/system/etc/ld.config.arm64.txt")=ENOENT`；`newfstatat("/linkerconfig/ld.config.txt")=0`；`openat("/linkerconfig/ld.config.txt",O_RDONLY|O_NOFOLLOW|O_CLOEXEC)=3` | 配置实际在 `/linkerconfig` |
| bin 探测 | 24 次 `faccessat(AT_FDCWD, {/system/bin,/system/xbin,/system/system_ext/bin,/system/product/bin,/odm/bin,/vendor/bin,...}, R_OK)`；只有 `/data` 成功 | linker 在找命名空间 bin 目录 |
| 根 canonicalize | `openat("/data",O_PATH)=3` → `readlinkat("/proc/self/fd/3")=46` → `newfstatat("<rootfs>/data")=0` | 用 `/proc/self/fd/N` 把绝对路径换成真实路径 |
| 库目录 | `openat("/system/lib64",O_PATH)=3` → `readlinkat("/proc/self/fd/3")=54` → `newfstatat("<rootfs>/system/lib64)=0`；`/odm/lib64` 失败，`/vendor/lib64` 成功 → `<rootfs>/system/vendor/lib64` | 同上 |
| 加载库 | `openat("<rootfs>/system/lib64/libcrypto.so",O_RDONLY|O_CLOEXEC)`、`libz`、`liblog`、`libprocessgroup`、`libselinux`；`libc.so` → ENOENT | **canonicalize 之后直接用“真实路径”开库**；`libc.so` 是指向 `/apex/...` 的绝对软链，按宿主根解析才 ENOENT，实体存在（见 §6） |

## 2. 合约条目（P1 必须满足）

**C1（硬）dirfd 相对 + O_PATH|O_NOFOLLOW。** `openat(dirfd, "component", O_PATH|O_NOFOLLOW|O_CLOEXEC)`，dirfd 可以是 guest 自己打开的 fd；返回的 fd 必须**指向符号链接自身**（`fstat` 见 `S_IFLNK`）。
**C2（硬）`readlinkat(fd, "", buf, size)`。** 空路径、fd 级 readlink，返回链接目标（如 `"toybox"`）。
**C3（硬）O_PATH fd 上的 `fstat`。** 必须看到 `S_IFLNK`/目录/文件真实类型；不能是“跟随后的目标”。
**C4（硬）绝对路径探测。** `faccessat(AT_FDCWD, "/system/bin", R_OK)`、`newfstatat(...)`、`openat(...)` 都要按 guest 根解析。
**C5（硬）`/proc/self/exe` 与 `/proc/self/fd/N`。** 保持宿主 proc 语义；linker 用它们自识别和 canonicalize。
**C6（硬）`O_CLOEXEC` 与 fd 复用。** 所有打开的 fd 带 CLOEXEC；`fcntl(F_DUPFD_CLOEXEC)` 后仍可继续 dirfd 相对打开。
**C7（硬）错误保真。** `O_NOFOLLOW` 命中符号链接时，C1 成功（返回链接 fd），**不能返回 ELOOP**，也不能静默跟随。
**C8（覆盖）** 本 trace 的 syscall 面：`openat` 28、`faccessat` 26、`readlinkat` 12、`newfstatat` 7、`fstat` 20；另有 `fstatfs` 5。P1 至少要覆盖前四类 + fstat 的真实 fd 语义。
**C9（边界）** trace 里的绝对路径成功是 bind/挂载铺垫，**手机上第一个 `/system/lib64` 打开必然要由我们重定向**；canonicalize 之后 linker 会用真实路径开库，这条链路不能假设。
**C10（边界）** 本 trace 不含 `execve`/子进程；exec 语义仍由 E2 单独回答。

## 3. 对照现有实现（差距）

### TRAP 原型（`path-trap/path_trap.c`）

- 已 trap：`openat`、`newfstatat`、`faccessat`、`readlinkat`（四类够用）。
- **硬伤：过滤器只 trap `dirfd == AT_FDCWD`**（`TRAP_AT_FDCWD` 宏）。trace 的 C1 全是 `dirfd=4/5/6/...`，会被直接放行到宿主路径 → 失败。
- `rooted_path()` 只把相对路径当“根下相对”处理，没有 dirfd 分支。
- 未覆盖 `statx`/`openat2`/`faccessat2`（本 trace 未出现，但 13 其他路径可能出现）。
- 优点：handler 在 guest 进程内执行，**O_PATH 语义天然保真**（本报告 §0 的发现正好需要它）。

### USER_NOTIF broker

- **硬伤：ADDFD 不能注入 O_PATH fd**；剥 O_PATH 后符号链接语义丢失（见 `2026-12-13-usernotif-opath-symlink-semantics.md`）。
- 次伤：fd-map 只覆盖 broker 注入过的 fd；guest 自己打开的 dirfd（如 trace 的根 fd）会 miss。
- 未 trap `readlinkat`（trace 需要 12 次）、`faccessat`/`newfstatat` 也未覆盖。
- 结论：**不适合作为 linker 早期路径层**；可保留给“非 O_PATH 的绝对打开/注入”场景。

## 4. 结论与下一步

1. **P1 路径层选型：TRAP 优先（已用设备实验钉死）。** `path-trap/trap_opath_test.c` 3× 通过：dirfd 相对与绝对 `O_PATH|O_NOFOLLOW` 都拿到符号链接 fd，`fstat` 见 `S_IFLNK`，`readlinkat(fd,"")` 返回 `toybox`。与 ADDFD 的语义失配形成直接对照。
   - 实现要点：handler 里的 syscall 参数必须按 `int` 解读（`AT_FDCWD` 在 `seccomp_data.args[0]` 是零扩展的 `0xFFFFFF9C`）；handler 用 dirfd 相对 `openat` + 非递归 guard；`openat2`/`faccessat2` 在 App 内是 **ENOSYS（zygote seccomp）**，不能依赖；`fstat`/`readlinkat` 不 trap。
2. USER_NOTIF 的 EBADF 修复保留（普通文件/目录仍可用），但**不再作为 linker 路径层的主机制**。
3. 下一批缺口：`newfstatat`/`faccessat` 已用 dirfd 相对实现；`statx` 可用；`openat2`/`faccessat2` 在 App 内是 **ENOSYS（zygote seccomp）**，不能作为依赖；`/proc/self/fd` 透传与 exec 已通过 App 上下文 3× 验证（见 `device-evidence/2026-12-13-app-exec-proof.md`）。
4. **下一缺口：最小 loader shim（目标 13 stock linker，不是 0.7.5 loader）。** 13 镜像是 iOS 1.5.1 的 guest 样本：`init` 用 `/system/bin/bootstrap/linker64`，toybox/app_process 用 stock `/system/bin/linker64` → APEX。0.7.5 的 147KB libloader 只属于 Android 8.1 宿主，不能套到 13。shim 在每个新进程入口自装 filter/handler（不经 exec，避免 handler 重置），`mmap` guest rootfs 里的真实 linker，改写 auxv 后跳转；先做符号链接归一化的真实 13 文件树回归。之后再做 Enforcing 复测。

## 5. 复现

```sh
cd /home/a1/twoyi-selfhost
python3 path-trap/tools/extract_linker_contract.py path-trap/android13-true.strace
```

## 6. 2026-12-13 复核更正：libc 不是缺失，是绝对符号链接

- trace 第 434 行：`openat(-100,"<rootfs>/system/lib64/libc.so",O_RDONLY|O_CLOEXEC) = -1 ENOENT`。
- `system/lib64/libc.so` 是 `-> /apex/com.android.runtime/lib64/bionic/libc.so` 的**绝对**软链；内核按宿主根解析到宿主 `/apex`，不是 `<rootfs>/apex`。实体在 `<rootfs>/apex/.../libc.so`，长 1,024,032 B，不是缺失。
- 用项目已有 `selfhost-research/android13-path-overlay` 把 `libc/libm/libdl/libdl_android` 改成相对链接后，stock bootstrap linker 执行 `true` **rc=0**：

```sh
ROOT=~/twoyi-work/selfhost-research/android13-path-overlay
~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64 -L "$ROOT" \
  "$ROOT/system/bin/bootstrap/linker64" "$ROOT/system/bin/true"; echo rc=$?
```

  输出为空、rc=0（`true` 不打印）；`-strace` 不再出现 `library "libc.so" not found`。
- **对 P1 的硬要求**：只重写 `openat` 的首路径不够；最终分量是绝对软链时，内核仍会按宿主根解析。必须在镜像层做符号链接归一化（相对化），或由 handler 用 `O_PATH|O_NOFOLLOW` + `readlinkat` 解析最终软链后再打开。C9 的“绝对路径”应扩展到“绝对符号链接”。
- 13 镜像 provenance：`system151.erofs` 来自 `twoyi_1.5.1.ipa`（iOS）的 `Payload/Twoyi.app/rom/system.erofs`，是 **iOS 1.5.1 的 Android guest 样本**；13 的 linker 是 stock AOSP（bootstrap/APEX），不是 0.7.5 的 147KB libloader。详见 `2026-12-13-image-provenance-and-13-entry.md`。

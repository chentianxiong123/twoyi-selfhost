# 2026-12-13 USER_NOTIF/ADDFD 无法复现 O_PATH 符号链接 fd

## 一句话

linker 的第一跳就是 `openat(dirfd, "true", O_PATH|O_NOFOLLOW)` → `fstat` → `readlinkat(fd,"")`。
`SECCOMP_IOCTL_NOTIF_ADDFD` 拒收 O_PATH fd；剥成 `O_RDONLY|O_NOFOLLOW` 对符号链接返回 `ELOOP`，跟随则拿到目标文件、`readlinkat(fd,"")` 拿不到链接目标。
**当前的 `inject_flags &= ~O_PATH` 修复对普通文件/目录成立，但对符号链接是语义性失配，不能作为真实 linker 的路径层。**

## 设备与构建

- 设备：Redmi 23049RAD8C / marble，Android 13 / API 33，kernel `5.10.149-android12-9`，SELinux Permissive，root shell（诊断用）。
- 测试程序：`path-trap/opath_symlink_semantics.c`，NDK `aarch64-linux-android29-clang -fPIE -pie -O2`。
- 运行：`/data/local/tmp/opath_symlink_semantics /data/local/tmp/opath-symlink-test`，连续 3 次。
- 原始输出 3 次逐字节一致（仅 fd 号可能随环境变化；本机 3 次均为 3/4/5）。

## 原始结果（run 1，run 2/3 相同）

```
link=/data/local/tmp/opath-symlink-test/link -> target
A O_PATH|O_NOFOLLOW      : fd=3 fstat=0 mode=120777 islnk=1 readlink=6 errno=0 target=target
B O_RDONLY|O_NOFOLLOW    : fd=-1 errno=40 (Too many symbolic links encountered)
C O_RDONLY (follow)      : fd=4 fstat=0 mode=100600 islnk=0 readlink=-1 errno=2 target=-
D O_PATH (follow)        : fd=5 fstat=0 mode=100600 islnk=0 readlink=-1 errno=2 target=-
VERDICT A_can_be_addfd=no(O_PATH rejected by fget) B_is_ELOOP=1 C_loses_symlink=1 D_loses_symlink=1
```

## 内核事实（已证）

1. `open(path, O_PATH|O_NOFOLLOW)` 返回的是**符号链接自身**：`fstat` 看到 `S_IFLNK`，`readlinkat(fd,"")` 返回链接目标（本例 `target`）。
2. `open(path, O_RDONLY|O_NOFOLLOW)` 在符号链接上返回 `ELOOP`（errno 40）。
3. 去掉 `O_NOFOLLOW`（无论 O_RDONLY 还是 O_PATH）都会**跟随**到目标文件：`fstat` 看到普通文件，`readlinkat(fd,"")` 返回 `ENOENT`（空路径 readlink 只对 O_PATH 符号链接 fd 有效）。
4. `seccomp_notify_addfd()` 的源 fd 走 `fget()`=`__fget(fd, FMODE_PATH)`，O_PATH fd 的 `f_mode` 含 `FMODE_PATH`，被判定为不可用 → `EBADF`（既有报告已证，5.10–6.12 一致）。

## 与 broker 代码的对应（代码可证）

- `p0/guest_root.c:54 guest_root_open()` 是**逐 token 解析并主动跟随符号链接**的（`:83-93`：`O_PATH|O_NOFOLLOW` 探测 → `fstat` 见 `S_IFLNK` → `readlinkat(probe,"")` → 继续解析）。
- 所以 broker 即使把 `O_PATH` 剥成 `O_RDONLY`，`guest_root_open()` 也会返回**目标文件**的 fd，而不是符号链接 fd；guest 随后 `fstat` 看不到 `S_IFLNK`，`readlinkat(fd,"")` 得到 `ENOENT`。
- 现有 3 个 USER_NOTIF 用例（普通文件、目录、O_PATH 目录）**没有符号链接**，因此 3/3 PASS 不能覆盖 linker 的真实第一跳。

## 与 Android 13 linker trace 的对应（已证）

`path-trap/android13-true.strace`（Debian/QEMU trace，非手机 trace）：

```
L20 openat(6,"true",O_PATH|O_NOFOLLOW|O_CLOEXEC) = 7
L21 fstat(7, ...)
L22 readlinkat(7,"",...) = 6          # "toybox"
L24 openat(6,"toybox",O_PATH|O_NOFOLLOW)
L27 openat(6,"toybox",O_RDONLY)
```

linker 正是用 O_PATH fd 做“安全符号链接解析”。ADDFD 无 O_PATH 通道，因此**不能忠实服务这条路径**。

## 结论分级

| 判断 | 等级 | 依据 |
|---|---|---|
| ADDFD 不能注入 O_PATH fd | 已证 | 既有 EBADF 报告 + `fget` 源码 |
| 非 O_PATH 无法复现“符号链接自身”fd | 已证 | 本报告 3×设备运行 |
| `guest_root_open` 会跟随符号链接，返回目标 fd | 已证 | `p0/guest_root.c:83-93` |
| linker 第一跳需要 O_PATH 符号链接 fd | 已证 | `android13-true.strace:20-22` |
| 当前 broker 修复对真实 linker 不足 | 已证（推断到“必然失败”需补一条 symlink 用例） | 上述四条 |
| 改用 TRAP（handler 在 guest 进程内执行真实 openat）可保真 | 待实验 | 下一步 |

## 影响与下一步

- **不要把这条结论推广成“USER_NOTIF 不可用”**：它对普通文件、目录、O_RDONLY 打开仍然成立；问题限定在 `O_PATH|O_NOFOLLOW` 的符号链接 fd。
- 三条可选路线：
  1. **TRAP（推荐先验证）**：SIGSYS handler 在 guest 进程内直接 `openat(dirfd, path, flags)` / `readlinkat(fd,"")`，fd 是真实 fd，O_PATH 语义天然保真；代价是 async-signal-safe、exec 后 handler 被重置。
  2. **loader/guest 运行时**：两仪同源路线，在 PT_INTERP 层做路径解析，最彻底。
  3. **USER_NOTIF + fd 路径表模拟 fstat/readlinkat**：可覆盖 linker 的窄用法，但要把 broker 变成半个 syscall 模拟器，脆弱且要额外 trap `fstat`。
- 立即补的实验：用 TRAP 跑一遍 trace 的 `rootfd → system → bin → true(O_PATH) → fstat → readlinkat(fd,"") → toybox` 序列，3 次一致后，P1 机制选型即可定稿。

## 复现命令

```sh
cd /home/a1/twoyi-selfhost
NDK=/usr/local/android-sdk/ndk/28.2.13676358
$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang \
  -fPIE -pie -O2 -Wall -Wextra -Werror \
  -o /tmp/opath_symlink_semantics path-trap/opath_symlink_semantics.c
adb push /tmp/opath_symlink_semantics /data/local/tmp/
adb shell 'chmod 755 /data/local/tmp/opath_symlink_semantics; \
  /data/local/tmp/opath_symlink_semantics /data/local/tmp/opath-symlink-test'
```

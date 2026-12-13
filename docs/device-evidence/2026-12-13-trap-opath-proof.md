# 2026-12-13 TRAP 对照：O_PATH 符号链接语义保真

## 结论

**TRAP（SIGSYS handler 在 guest 进程内）能保真复现 linker 的 `O_PATH|O_NOFOLLOW` 符号链接链**，而 USER_NOTIF/ADDFD 不能（见 `2026-12-13-usernotif-opath-symlink-semantics.md`）。
3 次设备运行逐字节一致：dirfd 相对与绝对路径都拿到符号链接 fd，`fstat` 见 `S_IFLNK`，`readlinkat(fd,"")` 返回 `toybox`，目标文件可读。

P1 路径层的机制选型由此定稿：**TRAP 优先，USER_NOTIF 降级为非 O_PATH 的补充通道。**

## 方法

- 测试程序：`path-trap/trap_opath_test.c`（NDK `aarch64-linux-android29-clang -fPIE -pie -O2`）。
- 设备：Android 13 / API 33，kernel `5.10.149-android12-9`，SELinux Permissive，root shell（诊断用，非产品前提）。
- 过滤器：只 trap `SYS_openat`，`SECCOMP_RET_TRAP`。
- handler：用 **`openat2(2)`** 翻译路径（故意用不同 syscall，避免 handler 递归进过滤器）：
  - 绝对路径且 `dirfd==AT_FDCWD` → `openat2(root_fd, path+1, ...)`；
  - `dirfd!=AT_FDCWD` → `openat2(dirfd, path, ...)`。
- `fstat`/`readlinkat(fd,"")` **不 trap**：它们作用在真实 fd 上，内核语义天然正确。
- fixture：`<root>/system/bin/toybox`（普通文件），`true -> toybox`（符号链接）。

## 原始结果（3 次一致）

```
=== run 1 ===
dirfd true(O_PATH): fd=6 fstat=0 mode=120777 islnk=1 isdir=0 readlink=6 errno=0 target=toybox
toybox read: n=7 data=toybox
absolute true(O_PATH): fd=6 fstat=0 mode=120777 islnk=1 isdir=0 readlink=6 errno=0 target=toybox
absolute dir(O_PATH): fd=6 fstat=0 mode=040700 islnk=0 isdir=1 readlink=-1 errno=2 target=-
SUMMARY trapped=6
```

`trapped=6` = 4 次 dirfd 链（system/bin/true、toybox）+ 2 次绝对路径，全部进入 handler。

## 关键实现细节（踩坑，必须写进正式实现）

**`seccomp_data.args[0]` 是 64 位原始寄存器；`AT_FDCWD` 在这里是零扩展的 `0xFFFFFF9C`，不是 `-100`。**
handler 里必须按 `int` 解读 syscall 参数（`int dirfd = (int)uc->uc_mcontext.regs[0];`），否则 `dirfd != AT_FDCWD` 恒真，绝对路径会被误判为非法 dirfd 并返回 `EINVAL`。
现有 `path-trap/path_trap.c` 的 `(int)arg_dirfd(uc)` 写法是对的；本次测试第一版用 `long` 踩中，插桩后才定位。

## 与任务 C 合约的对应

| 合约 | 状态 |
|---|---|
| C1 dirfd 相对 O_PATH\|O_NOFOLLOW | ✅ 已验证（dirfd 链） |
| C2 `readlinkat(fd,"")` | ✅ 未 trap，真实 fd，返回 `toybox` |
| C3 O_PATH fd 上 `fstat` 见 `S_IFLNK` | ✅ 已验证 |
| C4 绝对路径探测 | ✅ openat 已验证；`newfstatat/faccessat` 待扩展 |
| C5 `/proc/self/exe`、`/proc/self/fd/N` | 未 trap，应透传；待设备回归 |
| C6 `O_CLOEXEC`/fd 复用 | ✅ 测试覆盖 |
| C7 错误保真（不能 ELOOP/静默跟随） | ✅ 符号链接返回真实 fd |

## 边界与下一步

- 本实验只 trap `openat`。`newfstatat`/`faccessat` 需用 `statx`/`faccessat2` 或 `openat2+fstat` 实现，避免递归。
- 本实验在 **root shell** 跑；`untrusted_app` 的 zygote seccomp 策略是否放行 `openat2/statx/faccessat2` 未验证（设备上没找到 app 的 `.policy` 文本，13 编译进 zygote）。这是下一步的 H1 运行时验证。
- `fork`：handler 与过滤器被继承，自包含 handler 不依赖 broker 线程，天然可用。
- `exec`：signal handler 会被重置、过滤器保留。正式实现应由 **PT_INTERP loader 在每个新 image 入口重装 handler**；exec 路径可用 `openat2` + `execveat(fd,"",...,AT_EMPTY_PATH)` 避免递归。
- 下一步实验顺序：
  1. App 上下文验证 `openat2/statx/faccessat2` 可用（JNI 最小调用）。
  2. 扩展 handler 到 `newfstatat`/`faccessat`，跑 trace 的 `faccessat` 探测序列。
  3. `fork` + `exec` 的 handler 重装与 `execveat` 路径。

## 复现

```sh
cd /home/a1/twoyi-selfhost
NDK=/usr/local/android-sdk/ndk/28.2.13676358
$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang \
  -fPIE -pie -O2 -Wall -Wextra -Werror \
  -o /tmp/trap_opath_test path-trap/trap_opath_test.c
adb push /tmp/trap_opath_test /data/local/tmp/
adb shell 'chmod 755 /data/local/tmp/trap_opath_test; \
  /data/local/tmp/trap_opath_test /data/local/tmp/trap-opath-root'
```

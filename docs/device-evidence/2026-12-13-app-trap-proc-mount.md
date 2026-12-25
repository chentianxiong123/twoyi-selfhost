# 2026-12-13 App 上下文 TRAP + 挂载表验证

## 结论

在 **`untrusted_app`（uid 10450）**、targetSdk 35、Android 13 / kernel 5.10.149 下，TRAP 路径层按“只 trap `AT_FDCWD` + 预开挂载 fd + dirfd 已 rooted”的模型**全部通过**：

```
PASS openat/newfstatat/faccessat/readlinkat + proc + dirfd; trapped=8
```

覆盖：
- 绝对/相对路径 `openat`、`newfstatat`、`faccessat`、`readlinkat`；
- `/proc/self/exe` 透传（不再被错误地 root 到 `<rootfs>/proc/...`）；
- trace 同款 dirfd 链：`rootfd → system → bin → true(O_PATH|O_NOFOLLOW) → fstat(S_IFLNK) → readlinkat(fd,"")="toybox"`。

## 关键新证据：App 的 zygote seccomp 拦掉了 openat2/faccessat2

`/data/data/com.twoyi.sandboxprobe/files/syscall_probe_report.txt`：

```
openat2: rc=-1 errno=38
statx: rc=0 errno=0 mode=040771
faccessat2: rc=-1 errno=38
execveat(-1,pidfd): rc=-1 errno=9
SUMMARY uid=10450 app_context=1
```

- `openat2`、`faccessat2` 在 `untrusted_app` 里是 **ENOSYS（38）**，不是内核不支持（5.10 支持），是 Android 的 zygote seccomp 策略拦的。
- `statx` 可用。
- `execveat` **放行**（进入 syscall，参数非法才 EBADF）。
- 因此：**handler 里不能用 openat2/faccessat2**。正确做法是：
  - 预开 `rootfs/proc/dev/sys` 的 dirfd；
  - handler 内部一律用 **dirfd 相对**的 `openat/fstatat/faccessat/readlinkat`；
  - 这些 syscall 的 `dirfd != AT_FDCWD`，不会重新触发“只 trap AT_FDCWD”的过滤器。

## 设计模型（已设备验证）

1. loader 在装过滤器前打开：guest root、`/proc`、`/dev`、`/sys`（O_PATH|O_DIRECTORY）。
2. 只对 `AT_FDCWD` 的 `openat/newfstatat/faccessat/readlinkat` 发 `SECCOMP_RET_TRAP`。
3. 路径策略：
   - `/proc`、`/dev`、`/sys` → 对应 host dirfd，相对路径直接打开；
   - 以 host rootfs 前缀开头的路径（`/proc/self/fd/N`、`/proc/self/exe` 返回的 host 路径）→ 剥掉前缀，回到 guest 路径；
   - 其余 → guest root。
   - 拒绝任何 `..` 组件（防逃逸）。
4. guest 通过 `AT_FDCWD` 打开得到的每个 fd 都已经在 rootfs（或 host /proc/dev/sys）里；后续 `openat(dirfd, ...)` **不 trap**，由内核按真实 dirfd 解析。O_PATH/符号链接语义天然保真。
5. handler 内部所有操作都用真实 dirfd（不是 AT_FDCWD），因此不会递归进过滤器；不需要 openat2。

## 实现坑

- `seccomp_data.args[0]` 是 64 位原始寄存器；`AT_FDCWD` 是零扩展的 `0xFFFFFF9C`。handler 必须按 `int` 解读（`(int)arg_word(uc,0)`），否则绝对路径会被误判。
- `readlinkat` 的 rootfs 分支目前只支持根级符号链接（`/absolute-link`）；带 `/` 的 guest 符号链接由 dirfd 链或后续扩展覆盖。`/proc/...` 走透传，不受此限。

## 产物与哈希

| 文件 | sha256 |
|---|---|
| `path-trap/android-probe/build/guest-path-probe-mount.apk` | `1f2a06faa1eff513d272897c0eb7b29e03217823f4848a9cdc7e8633d2fa91c4` |
| `path-trap/android-probe/jni/path_trap_jni.c` | `32a409309ef32056b54af6206c71162105b8cd05faf48919d27464ee879337bf` |
| `MainActivity.java` | `6a4453b6b412c64e846016f7437d330f0801d0a159ab7b3a451135a61c2cce5e` |

设备报告（原始文本）：
- `2026-12-13-app-trap-mount-path-report.txt`
- `2026-12-13-app-syscall-availability-report.txt`
- `2026-12-13-app-usernotif-regression-report.txt`

## 边界

- 尚未做 exec/子进程；`execveat` 放行给下一步提供了通道。
- 尚未做 fork 后的 handler/挂载 fd 继承回归；filter 与 handler 跨 fork 继承，挂载 fd 也继承，预期可用。
- 尚未做真实 13 linker 的完整文件树（当前 fixture 是 app files dir 的合成 root）。
- 在 Enforcing 真机上，从 app data 目录 exec ELF 可能触发 W^X 限制；本机 Permissive，仅作机制验证。

## 下一步

1. **E2 exec**：trap `execve`，handler 用 `openat(rootfd, ...)` + `execveat(fd,"",argv,envp,AT_EMPTY_PATH)`；fork 子进程执行，父进程等退出码 + marker 文件，3× 回归。
2. fork 后 handler 继承回归。
3. 真实 13 linker 文件树回归（把 trace 的绝对路径集搬进 fixture）。


> **2026-12-20 更正**：此处 `openat2/faccessat2 errno=38` 不是 zygote seccomp 的 RET_ERRNO，而是探针进程残留的进程级 SIGSYS handler（`sigaction` 进程级、seccomp filter 只装在 worker 线程）把 SIGSYS 默认分支写成 -ENOSYS。App 域 zygote seccomp 实际是**白名单 + RET_TRAP**：不在白名单的号发 SIGSYS。详见 `twoyi-musl-1` 对话实测（musl-pi 全量扫描 0..460，244 个号被拦；openat2 437/faccessat2 439→SIGSYS；48/56/79/291/436/434 等放行）。

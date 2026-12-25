# 2026-12-13 App 上下文 exec 验证（TRAP + execveat）

## 结论

在 `untrusted_app`（uid 10450）下，`SECCOMP_RET_TRAP` 拦截 `execve`，handler 用 `openat(rootfd, ...)` + `execveat(fd, "", argv, envp, AT_EMPTY_PATH)` 完成 guest 路径到真实 ELF 的启动。fork 子进程执行，父进程存活；3× 结果一致：

```
EXEC pid=18516 status=0x0 exited=1 exit=0 marker=1
SUMMARY PASS
```

## 方法

- handler 的 `execve` 分支必须在 `AT_FDCWD` 检查**之前**：execve 的 `args[0]` 是路径指针，不是 dirfd。
- 过滤器对 `execve` **不做 dirfd 判断**，直接 TRAP 所有 `execve`；否则路径指针永远不等于 `AT_FDCWD`，一条都拦不到。
- handler：
  1. `resolve_mount(path)`（复用 `/proc`、`/dev`、`/sys` 透传与 rootfs 前缀剥离）；
  2. `openat(guest_root_fd, rel, O_RDONLY|O_CLOEXEC)`；
  3. `syscall(SYS_execveat, fd, "", argv, envp, AT_EMPTY_PATH)`；
  4. 若返回，close(fd) 并把 `-errno` 写回 `x0`。
- 测试 target：把 `/system/bin/toybox` 复制到 `<app files>/system/bin/exec_target`；argv=`{"toybox","touch",<marker>,NULL}`；toybox 以 `touch` applet 创建 marker。
- 父进程 `fork` 后 `waitpid`，检查 `WEXITSTATUS==0` 且 marker 存在。

## 原始结果（3×，完整文件 `2026-12-13-app-exec-3x.txt`）

```
=== run 1 ===
EXEC pid=18354 status=0x0 exited=1 exit=0 marker=1
SUMMARY PASS
PASS openat/newfstatat/faccessat/readlinkat + proc + dirfd; trapped=8
SUMMARY cases=3 pass=3 fail=0 uid=10450 min_api=29 kernel=5.10.149-android12-9 seccomp=o_path-normalized
...
```

## 关键实现坑

1. **execve 参数布局**：`args[0]=path`、`args[1]=argv`、`args[2]=envp`；不能沿用 openat 的 `args[1]=path`。
2. **BPF 不能检查 execve 的 args[0]**：它是用户态路径指针，不是 dirfd。
3. `execveat` 在 App 的 zygote seccomp 下**放行**（此前 syscall probe 已证 EBADF=进入 syscall）。
4. `execveat` + `O_RDONLY` fd + `AT_EMPTY_PATH` 在 5.10 上可用。

## 边界与风险

- 本机 SELinux **Permissive**，从 app data 目录 exec 成功；Enforcing 真机可能触发 W^X/`app_data_file` execute 限制。两仪的 loader 走 mmap/jump，不走 `execveat`，是这个风险的长期答案。
- 本测试的 target 是宿主 toybox 的副本，不是真实 13 guest linker；证明的是“路径翻译 + exec 机制”，不是“guest 运行时自举”。
- **handler 会被 exec 重置**，但本次测试的 target 不再 exec，所以未暴露。正式方案不应依赖“filter 跨 exec 继承 + 重装 handler”，而应让 **PT_INTERP loader 在每个新进程入口自己安装 filter/handler**：新进程从无过滤器状态开始，loader 先装，再跳到 guest linker。这样根本不存在“handler 被重置”的窗口。

## 下一步：最小 PT_INTERP loader shim

不做完整 ld.so，先做一个 shim：
1. 作为 guest ELF 的 PT_INTERP 被内核加载；
2. 从 env 读取 root/mount fd；
3. 安装 SIGSYS handler + seccomp 过滤器；
4. `mmap` rootfs 里的真实 `linker64`，改写 auxv 的 `AT_BASE` 为真实 linker 的基址；
5. 跳到真实 linker 的入口（它继续完成 libc/main 加载）。

这样：
- 过滤器由 loader 自己安装，**每次 exec 都是新进程新装**，无重装竞态；
- exec 路径仍由 TRAP 的 `execve` 分支翻译，新 image 的 PT_INTERP 仍是 shim；
- 不需要 openat2，不需要 USER_NOTIF 的 O_PATH 模拟。

## 产物与哈希

| 文件 | sha256 |
|---|---|
| `guest-path-probe-exec.apk` | `fb7175a03fecafe9266d56f2cf714ce3ec7149b904744085e6151e46fc569846` |
| `path_trap_jni.c` | `fc2de76efd7425468f99a72ba8eed4a64f9086952f6f465b312d7d7728b1a7f5` |
| `MainActivity.java` | `013c200196cc8bb70bd2d5008c0a39b041dfe0142e6c2e7a2362c60f380423af` |

## 复现

```sh
cd /home/a1/twoyi-selfhost/path-trap/android-probe
OUT_APK=guest-path-probe-exec.apk ./build.sh
adb install -r build/guest-path-probe-exec.apk
adb shell am start -n com.twoyi.sandboxprobe/.MainActivity
adb shell cat /data/data/com.twoyi.sandboxprobe/files/exec_probe_report.txt
```

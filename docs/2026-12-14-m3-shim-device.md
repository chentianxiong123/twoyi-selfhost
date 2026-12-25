# M3 设备验收：13 guest loader shim 3× 通过（2026-12-14）

## 0. 一句话结论

**已证**：在 Android 13 / API 33 / arm64 真机、普通 App UID 10450、SELinux Permissive 下，
`loader_shim` 经 **进程内跳转**（不 `execve`）进入 stock AOSP 13
`/system/bin/bootstrap/linker64`，由 shim 的 seccomp TRAP 完成 guest 路径重定向，
linker 自举并加载完 `/system/bin/true` 的全部 NEEDED，最终 guest 子进程
`exit_group(0)`，父进程 `wait4` 收到 `WIFEXITED && WEXITSTATUS==0`。
**3 次连续运行全部 PASS**，TRAP 序列一致（仅 ASLR 地址不同）。

这证明「13 guest 的 ELF 解释器入口 + 路径层」这条最小链路在手机上成立；
它**不**证明 init/zygote/ART/system_server/HAL/SurfaceFlinger 可启动（见 §7）。

## 1. 目标与边界

- 目标：验证 M3 的启动链——APK assets 提取 guest rootfs → `fork()` → 子进程 shim
  安装 filter/handler → 跳 guest linker → linker 用 guest 路径加载 guest `true`。
- 设备写入边界【已证】：**只写 `/data`**。本轮所有设备写入位于
  `/data/data/com.twoyi.sandboxprobe/files/`（guest rootfs、报告）与
  `/data/local/tmp/`（strace）。**未 remount、未改系统分区、未写 `/system` `/vendor` `/apex`**。
  root 仅用于诊断（adb 以 root shell 读取/抓 trace），不是产品运行前提。
- 测试程序：`com.twoyi.sandboxprobe`，targetSdk 35 / minSdk 29，UID 10450，
  `untrusted_app`；SELinux Permissive（宿主当前状态，非产品假设）。

## 2. 已证结论

【已证，设备 3×】

1. shim 在 App 子进程内完成 13 stock linker 的 handoff：`AT_BASE` 指向
   `system/bin/bootstrap/linker64`，`AT_PHDR/AT_ENTRY/AT_PHNUM` 指向 guest main。
2. seccomp TRAP 路径层可用：`openat/newfstatat/faccessat/readlinkat`（`args[0]==AT_FDCWD`）
   被 shim 捕获，按 guest root 重写后以 dirfd 相对方式重放，不再递归 trap。
3. guest linker 能解析 `ld.config`、打开 guest 库、完成 `libcrypto` 等依赖加载，
   `/proc/self/exe` 的伪造（`/system/bin/bootstrap/linker64`）被 linker 接受。
4. guest `/system/bin/true` 真正执行到退出，退出码 0；不是「linker 报到错就停」。
5. 全流程无需 `execve` guest ELF：跳转在 App 进程内完成，规避了
   Enforcing 下 app_data_file 直接执行限制这一类问题。
6. 原始 trace 中可见 guest 侧 bionic/debuggerd 尝试安装自己的 SIGSYS handler，
   被 filter 拦截后 shim handler 保持有效，后续路径 trap 仍正常返回。

【已证，strace 直接证据】guest PID 18361 末端：

```text
18361 exit_group(0)                     = ?
18361 +++ exited with 0 +++
7107  <... wait4 resumed> [{WIFEXITED(s) && WEXITSTATUS(s) == 0}], 0, NULL) = 18361
```

完整片段见 `docs/device-evidence/2026-12-14-m3-strace-excerpt.txt`
（源：设备 `/data/local/tmp/shim-trap3.strace`，870,629 B / 9,910 行，
SHA-256 `bd8789689c505f29c900cd493cc79ac7e9beb06ddb924d92e1a570e50aba70d0`）。

## 3. 两个真实根因（都已修，均有设备证据）

### 3.1 RET_TRAP 的 PC 语义：不能再 +4

【已证】arm64/Android 13 上 `SECCOMP_RET_TRAP` 进入 `SA_SIGINFO` handler 时，
`ucontext.uc_mcontext.pc` **已经指向 `svc` 之后的下一条指令**。原 handler 做了
`pc += 4`，会把返回点再跳过一条指令，linker 恢复后执行错位指令并崩溃。

修复：handler 只把返回值写入 `regs[0]`，然后直接 `rt_sigreturn`，**不改 pc**。
这与既有 `path_trap.c` 的语义一致。

同时把 syscall 号来源改为 `info->si_syscall`（不再读 `regs[8]`），避免在
guest 寄存器上下文里取到被改写的值。

### 3.2 guest linker 会覆盖 SIGSYS handler

【已证，strace】13 linker 启动后会安装 bionic/debuggerd 的 SIGSYS/SIGTRAP handler：

```text
18361 rt_sigaction(SIGSYS, {sa_handler=0x7d2682ea0c, sa_mask=~[], sa_flags=SA_ONSTACK|SA_RESTART|SA_SIGINFO|0x800}, NULL, 8) = 31
18361 --- SIGSYS {si_signo=SIGSYS, si_code=SYS_SECCOMP, si_call_addr=0x7d268e4288, si_syscall=__NR_rt_sigaction, si_arch=AUDIT_ARCH_AARCH64} ---
```

若不拦截，后续任何路径 TRAP 都会被 debuggerd handler 接走，进入
`tombstoned_crash` 流程（旧失败 trace 已证：`connect("/dev/socket/tombstoned_crash")`
后再次 trap 并死亡）。

修复：filter 额外 trap `rt_sigaction` 且 `args[0] == SIGSYS`，handler 直接返回 0，
**不真正安装** guest 的 handler，保持 shim handler 常驻。

### 3.3 启动不变量（修复的前置项，此前已定位）

【已证】入口必须满足内核装载 interpreter 时的约定：

- `x0 == sp`（`__dl___linker_init` 第一条指令 `ldr x10, [x0], #8` 读 `argc`）；
- 初始栈必须是内核的连续布局：`argc, argv[], NULL, envp[], NULL, auxv[]`，
  中间不能插对齐填充，否则 linker 会把错误字读成 env/auxv；
- `sp` 16 字节对齐。

这两项在 2026-12-13 已修，是本次能进入 linker 的基础。

## 4. 代码改动

`path-trap/loader-shim/loader_shim.c`【已证，人工审阅】：

- `jump_to()`：用寄存器变量固定 `x0=sp`，`br entry`；
- `build_stack()`：按内核布局连续排布 argv/envp/auxv；
- `sigsys_handler()`：`info->si_syscall` 取号；只写 `regs[0]`，不推进 pc；
  `rt_sigaction(SIGSYS)` 返回 0；
- 诊断输出改为 raw `write` + `raw_hex`，SIGSYS handler 内不调用
  `snprintf`/`malloc` 等非 async-signal-safe 函数；
- filter：arch 校验 + 四类路径 syscall（`args[0]==AT_FDCWD`）+ `rt_sigaction(SIGSYS)`。

## 5. 3× 设备证据

运行方式：安装 `guest-path-probe-shim-m3.apk`，启动 App，读取两份报告。
每轮重新 `am force-stop` + `am start`，独立进程。

| 轮次 | 报告 | 大小 | SHA-256 |
|---|---|---:|---|
| 1 | `docs/device-evidence/2026-12-14-m3-trap-run1.txt` | 5,333 B | `ac07577b794518a7215bd2764cd4c2e636f2ab9e1973b59e964775566ae98842` |
| 2 | `docs/device-evidence/2026-12-14-m3-trap-run2.txt` | 5,333 B | `578ecfe78c6ead914026d518190527a2fc8b142158427161d0889011e2533618` |
| 3 | `docs/device-evidence/2026-12-14-m3-trap-run3.txt` | 5,333 B | `05560f76e0665126bd8307768bcf984ee0c83084950b62012466794ce8e2ac9d` |

三轮共同字段：

```text
SHIM pid=... status=0x0 exited=1 exit=0
SUMMARY PASS
TRAP nr=0x38 path=/dev/__properties__/u:object_r:build_prop:s0 -> 55
```

哈希不同只因 ASLR 基址不同；TRAP 的 syscall 序列与返回值一致。

产物：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `path-trap/android-probe/build/guest-path-probe-shim-m3.apk` | 4,770,415 B | `f8f1b083e882feeb1dfc468642bd89719d11b760aef76cc9780dfd68f2ec1214` |
| `path-trap/android-probe/build/guest-path-probe-shim-m3-notrap.apk` | — | `e8f28685907c97454a3fe0818c3a022ba52799339205b16716b9d4f69419b77c` |

两个对应 `.idsig` 也保存在 `build/`。

## 6. 交叉校验

【已证，本地 QEMU user（仅对照 handoff，不测 seccomp）】

```bash
timeout 20 qemu-aarch64 -L /usr/aarch64-linux-gnu \
  /tmp/twoyi-lead-20261214/handoff-after \
  path-trap/android-probe/assets/guest13-flat \
  /tmp/twoyi-lead-20261214/recheck.report
```

结果：进入 linker，打印 `/linkerconfig` 警告与 `libcrypto.so not found`，`rc=1`，
无 SIGSEGV。该模式为 `SHIM_NO_TRAP`。QEMU 在宿主内核按宿主 arch 判定 seccomp，
**不能**作为 TRAP 证据；TRAP 只以真机 3× 为准。

## 7. 未验证与结构风险

【未验证】

- 只验证了 `/system/bin/true`。init、zygote、ART、system_server、HAL、
  SurfaceFlinger 均未跑。
- `execve` 尚未接入 loader shim（P1 的 exec TRAP 有独立 3× 证据，但未与本 shim 组合）。
- guest 用 `rt_sigprocmask` 阻塞 SIGSYS 的行为未测试。
- 当前路径策略仍是简化版：`/proc` `/dev` `/sys` 透传宿主；`/proc/self/exe` 伪造为
  `bootstrap/linker64`；其余落 guest root。符号链接、`dirfd` 相对操作、`..` 之外的
  边界语义未系统覆盖。
- zygote 原有 seccomp 与 shim filter 叠加，某些 guest syscall 可能被原策略 KILL。
- SELinux 目前是 Permissive；Enforcing 下 `untrusted_app` 的实际访问集合未验证。

【推断】

- `true` 能跑通说明「stock 13 linker + 最小 rootfs + TRAP 路径层」的**启动语义**
  是自洽的；向 init/zygote 推进的主要风险在 syscall 集合、SELinux、Binder 与图形，
  而不在 linker handoff 本身。

## 8. 下一步

1. ~~把 `execve` 的 TRAP handler 接进 loader shim，验证 guest 内 fork/exec 链。~~
   已完成，见 `docs/2026-12-14-m4-exec-in-process-handoff.md`（3× 真机 PASS；
   边界：单线程动态 PIE guest）。
2. 以 `init` 为目标扩展最小 rootfs 与 syscall 白名单，记录第一批被原有
   zygote seccomp 拒绝的 syscall。
3. 系统化路径语义：符号链接解析、`O_PATH`/`readlinkat(fd,"")`、`/proc/self/fd`
   canonicalize、`..` 拒绝规则。
4. 在 Enforcing 环境复测（另行安排，不改系统分区）。

## 9. 证据索引

- 本文件
- `docs/device-evidence/2026-12-14-m3-trap-run{1,2,3}.txt`
- `docs/device-evidence/2026-12-14-m3-strace-excerpt.txt`
- `docs/2026-12-14-m4-exec-in-process-handoff.md`（M4：execve 二次 handoff）
- `docs/2026-12-13-m3-shim-device-handoff.md`（旧断点，已被本文取代）
- `docs/2026-12-13-loader-shim-m2b.md`（无 TRAP handoff 基线）

# M4 真机验收：guest 内 `execve` 的进程内二次 handoff（2026-12-14）

## 0. 一句话结论

**已证**：在 Android 13 / arm64 真机、App UID 10450、SELinux Permissive 下，
guest 程序在 shim 子进程里对**另一个 guest 路径**发起 `execve`，shim 的 `execve` TRAP
能截住它，并在**同一进程内**重新加载 guest main + stock linker、按新 argv/envp 重建栈、
二次跳转到 linker 入口，第二次启动后的参数、环境变量、路径层全部可用。
**3 次冷启动全部 PASS**，PID、报告长度、标记序列一致（仅 ASLR 地址不同）。

这证明「动态链接 PIE guest 的单线程 `execve`」可以在不真正 `execve` 的情况下完成；
它**不**证明多线程 exec、`posix_spawn` 的完整 libc 状态、init/zygote/ART 可启动、
Enforcing 可用（见 §6）。

## 1. 本轮目标与边界

- M3 只跑通 `/system/bin/true`，全流程没有 `execve`。M4 补的是 guest 内 fork/exec 链：
  guest launcher `fork()` → 子进程 `execve` guest 目标 → 目标校验 argv/envp 与文件读取后返回退出码。
- 设备：`Redmi/marble`，`13/TKQ1.221114.001/V14.0.27.0.TMRCNXM`，内核
  `5.10.149-android12-9-00001-gda3d81545d1d-ab9545656`，`arm64-v8a`。
- 写入边界【已证】：**只写 `/data`**。所有设备写入位于
  `/data/data/com.twoyi.sandboxprobe/files/`（guest rootfs、报告）。
  **未 remount、未改 `/system` `/vendor` `/apex`**；root 只用于 adb 读取文件，不是运行前提。
- 测试 App：`com.twoyi.sandboxprobe`，UID 10450（`u0_a450`），`untrusted_app`；
  宿主 SELinux 当前 **Permissive**，属于设备现状，不是产品假设。

## 2. 两个把旧结论带偏的诊断缺陷（都已修）

上一轮我曾据此认为「exec 后 TRAP handler 丢失、路径层失效」。这个结论是错的，
原因是两处测试缺陷叠加，当时的证据本身不可用。

### 2.1 报告写入多写了 1 个 NUL，JNI 侧截断

旧代码用 `raw_put("\nTRAP nr=0x", 11)` 这类**手写长度常量**写报告，常量比字面量长 1，
于是每次写入都把字符串结尾的 `\0` 一并写出。旧 JNI 用固定 4096 字节 `read()` 后当 C
字符串拼接，遇到第一个 `\0` 就截断：报告看起来「写到 `TRAP nr=0xdd` 就结束」，
其实是 NUL 截断，不是 handler 失效。

修复：

- `loader_shim.c` 统一改成 `RAW_PUT_LITERAL(lit)`（`sizeof(lit) - 1`），全文件不再出现手写长度。
- `path_trap_jni.c` 改为 `fstat` 取真实大小 → 整块读取 → 校验 `used == size` 且
  `memchr(buf, 0, used) == NULL`，任何嵌入 NUL 或短读都直接判 `SUMMARY FAIL`。

### 2.2 旧的「静态对照」根本没走 kernel exec

旧用例标为静态对照、退出码 42 表面正确，但 `SHIM_NO_TRAP` 环境变量实际没有被设置，
`execve` TRAP 走了和动态用例相同的**进程内 handoff**，于是 `exec-exit` 是被二次跳转
跑起来的，42 这个退出码根本不代表「kernel exec 成功」。加上 2.1 的截断，旧 JNI 只看
「退出码对 + 报告非空」就给 PASS，属于假阳性。

修复：显式拆成 4 个用例，每个用例有自己的预期退出码/信号，并且 JNI 必须在校验到
对应标记序列后才给 PASS：

| 用例 | 入口 | 预期 | 目的 |
| --- | --- | --- | --- |
| `BASELINE` | `shim_run_root(root, "system/bin/true")` | exit 0 | M3 回归 |
| `STATIC_EXIT` | `exec-launcher` → kernel exec `/system/bin/exec-exit` | exit 42 | 真实 kernel exec 的对照 |
| `STATIC_TRAP` | `exec-path-trap`（先写 `STATIC_BEFORE_OPENAT`，再 openat） | SIGSYS(31) | 证明 kernel exec 后 handler 被重置 |
| `DYNAMIC_FORK` | guest `fork()` → 子进程 `execve` 动态目标 | exit 7 | 本轮主结论 |

`STATIC_*` 通过 `SHIM_KERNEL_EXEC_CONTROL` 走 `openat(guest_root_fd)` +
`execveat(fd, "", AT_EMPTY_PATH)`，是**只给对照用**的分支：它证明 kernel exec 这条路
能起来，但也证明它会重置已捕获信号——这正是 guest 不能走 kernel exec 的原因。

## 3. 代码改动

- `path-trap/loader-shim/loader_shim.c`
  - seccomp filter 增加 `SYS_execve` → `SECCOMP_RET_TRAP`；handler 里按 `regs[0]`
    取路径（execve 与 openat 的参数位置不同）。
  - 新增 `shim_exec_guest()`：在 TRAP handler 里定位 guest main 与
    `system/bin/bootstrap/linker64` → `elf_load()` 两者 → 用 argv/envp 重建栈 →
    打印 `EXEC_*` 阶段标记 → `jump_to()` 二次进入 linker。
  - `execve` 路径先过同一套 `translate()`：落在 guest root 内才允许二次 handoff，
    命中宿主前缀或越界一律拒绝（负 errno）。
  - 静态对照分支 `SHIM_KERNEL_EXEC_CONTROL`；不再使用 `SHIM_NO_TRAP` 这类隐式开关。
- `path-trap/android-probe/jni/path_trap_jni.c`
  - 4 个显式用例 + `shim_evidence()` 标记校验：`TRAP nr=0xdd` 必须对应目标路径，
    `EXEC_PID` 必须存在且不等于 shim 父 pid，`EXEC_*` 阶段必须完整，
    动态用例还要求最终 guest `openat("/system/bin/exec-dynamic-launcher")` 成功。
  - `fork()` 子进程 `_exit(2)` 兜底；`waitpid` 处理 `EINTR`；同时接受「正常退出」与「预期信号」。
- `path-trap/android-probe/src/.../MainActivity.java`
  - 新增 `--ez shim_only true`：只跑上面 4 例并落盘 4 份报告，跳过会访问宿主
    `/system/bin/toybox` 的旧探针，避免干扰。
- `path-trap/android-probe/build.sh` + `guest-fixtures/`
  - 新增 `exec_launcher.c`、`exec_exit.S`、`exec-path-trap.S`、
    `exec_dynamic_launcher.c`、`exec_dynamic_return.c`，构建时注入 guest root 的
    `system/bin/` 并置可执行位。

fixture 的行为：

- `exec-dynamic-launcher`：`fork()` → 子进程 `execve("/system/bin/exec-dynamic-return",
  {"exec-dynamic-return", "m4-arg"}, {"PATH=/system/bin", "M4_TEST=guest"})` →
  父进程 `waitpid` 并原样上送退出码（96/97/98 分别表示 wait 失败、fork 失败、
  exec 返回）。
- `exec-dynamic-return`：校验 `argc==2`、`argv[0]`/`argv[1]`、`getenv("M4_TEST")`，
  再 `open("/system/bin/exec-dynamic-launcher")` 读 4 字节校验 ELF magic，
  全部通过返回 7；失败分别返回 91–94。
- `exec-launcher`（静态对照）：按参数决定 exec `exec-exit` 还是 `exec-path-trap`。
- `exec-path-trap`：先把 `STATIC_BEFORE_OPENAT` 写到 stdout（对照分支已把 stdout
  接到报告文件，所以能跨 kernel exec 留下），随后 `openat(AT_FDCWD, "/system/bin/true")`。
- `exec-exit`：`exit_group(42)`。

## 4. 3× 设备证据

三轮均为：`adb shell am force-stop` → `am start -S -W ... --ez shim_only true` →
等 4 秒 → 从设备抓 4 份报告。

| 轮次 | baseline | static exit | static trap | dynamic fork | EXEC_PID（父 pid） |
| --- | --- | --- | --- | --- | --- |
| run1 | pid 12939 exit 0 | pid 12941 exit 42 | pid 12942 SIGSYS 31 | pid 12943 exit 7（7707 B） | 0x3291（12945） |
| run2 | pid 13007 exit 0 | pid 13009 exit 42 | pid 13011 SIGSYS 31 | pid 13012 exit 7（7707 B） | 0x32d5（13013） |
| run3 | pid 13074 exit 0 | pid 13077 exit 42 | pid 13078 SIGSYS 31 | pid 13079 exit 7（7707 B） | 0x3318（13080） |

四份报告全部 `SUMMARY PASS`，UID 均为 10450，报告无嵌入 NUL；三份证据文件各 772 行，
基线/静态/动态报告字节数（5334 / 3808 / 3834 / 7707）三轮完全一致。

静态对照（run1）关键片段：

```text
SHIM pid=12941 status=0x2a00 exited=1 exit=42 ... expected_exit=42 ... uid=10450 bytes=3808
TRAP nr=0xdd path=/system/bin/exec-exit
EXEC_KERNEL_CONTROL
SUMMARY PASS
```

```text
SHIM pid=12942 status=0x1f exited=0 exit=-1 signaled=1 signal=31 ... expected_signal=31 ... bytes=3834
TRAP nr=0xdd path=/system/bin/exec-path-trap
EXEC_KERNEL_CONTROL
STATIC_BEFORE_OPENAT
SUMMARY PASS
```

读法：`exec-exit` 真的被 kernel 执行并退出 42；`exec-path-trap` 在 exec 之后还能写
stdout，说明它确实在新映像里跑起来了，但随后的受保护 `openat` 直接触发 SIGSYS
（默认动作 = 终止），证明 kernel exec 把 shim 的 SIGSYS handler 重置了。

动态用例（run1）关键片段：

```text
SHIM pid=12943 status=0x700 exited=1 exit=7 ... expected_exit=7 ... uid=10450 bytes=7707
TRAP nr=0xdd path=/system/bin/exec-dynamic-return
EXEC_GUEST_BEGIN
EXEC_GUEST_ENTER
EXEC_PID=0x3291
EXEC_LOAD_MAIN
EXEC_LOAD_LINKER
EXEC_LOAD_DONE
EXEC_STACK_DONE
EXEC_HANDOFF exe=/system/bin/exec-dynamic-return entry=0x7d254042f0
...
TRAP nr=0x38 path=/system/bin/exec-dynamic-launcher -> 55
SUMMARY PASS
```

读法：`fork()` 出的子进程（pid 12945）发起 `execve`，TRAP 在**该子进程内**完成二次
加载并跳到 linker；第二次启动后参数与环境变量校验通过（否则退出码不会是 7），
并且 guest 打开自己的 ELF 成功（返回宿主 fd 55），最后 `exit(7)` 由 guest 父进程
`waitpid` 原样上送。

## 5. 交叉校验

- 三份证据文件 sha256：
  - run1 `1e987022cae563c9ea1a3118d7d9f963c556200a30cb9d0c2698ac1a9247f915`
  - run2 `3bc87904ca88bf93cabed6a8cd3a716398d8ed4ac6e3068501a089f8e6845e90`
  - run3 `3229be764972d3ae1bd760b1e03e6e10a59298ad0d620dc86af13d2bc3ebdd6d`
- `EXEC_PID` 每轮都与 shim 父进程不同；run2/run3 恰好是父 pid + 1，run1 是 + 2
  （中途有别的临时进程占掉了一个 pid），不影响断言。
- 设备上当前 4 份文件大小 5464 / 3943 / 3968 / 7839 字节，与「JNI 头 + 报告字节数 +
  `SUMMARY` 行」逐项相符，说明落盘的是完整内容。
- 构建产物 `path-trap/android-probe/build/guest-path-probe-exec-m4.apk`，
  SHA-256 `334dcc906d081150377f5928bf99208e81dd594e59e067078e2a585ce40db0fd`
  （不入库，可由 `build.sh` 重建）。

## 6. 结论边界

【已证，真机 3×】

- 单线程、动态链接 PIE guest 的 `execve` 可以在同一进程内完成 guest linker 二次 handoff。
- 第二次启动后的 argv、envp、guest 路径层都可用；guest 能读回自己的 ELF。
- kernel exec 对照可行但会重置 SIGSYS handler（`STATIC_TRAP` 直接 SIGSYS），
  所以 guest 执行必须走进程内 handoff。
- 报告链路（shim 裸写 + JNI 汇总）不再有 NUL 截断，校验失败会显式 FAIL。

【未验证】

- 多线程程序 `execve`：POSIX 要求 exec 后只保留调用线程，当前实现直接跳到新映像，
  旧线程、旧 TLS、旧 mmap 区域都没有按进程语义清理。
- 完整 libc `posix_spawn`/`system()` 路径，以及 `vfork`、`clone` 后 exec 的组合。
- init、zygote、ART、system_server、HAL、SurfaceFlinger 的启动。
- Enforcing 下 `untrusted_app` 的实际访问集合（当前 Permissive）。
- 与原有 guest seccomp 策略叠加时，是否会有 syscall 被 KILL。
- `execveat`、脚本 shebang、`/proc/self/fd/N` 作为 exec 路径等变体。

【结构风险（推断）】

- 现在的二次 handoff 沿用「在旧地址空间里再 mmap 一份 main+linker」的做法，
  地址空间只增不减；连续多次 exec 会累积映射，真实进程需要进程级隔离或地址空间重置策略。
- 静态对照说明 kernel exec 才是语义最完整的路径，但它重置 handler；后续若要在
  Enforcing 下走 kernel exec，需要换用能跨 exec 存活的机制（如挂载命名空间 +
  仅限 guest root 的可执行策略），这属于另一条路线。

## 7. 下一步

1. 多线程 exec：先测「一个线程 exec、其它线程存在」时的行为与泄漏，决定是否要
   在 handoff 前做地址空间/线程清理。
2. 连续 exec 链（A→B→C）与 `posix_spawn`，确认映射累积和 fd 继承语义。
3. 把路径策略补齐（符号链接、`O_PATH`、`readlinkat(fd,"")`），再向 `init` 推进。
4. Enforcing 复测按另一条线安排（不改系统分区）。

## 8. 证据索引

- 本文件
- `docs/device-evidence/2026-12-14-m4-handoff-run{1,2,3}.txt`（本轮，3×）
- `docs/2026-12-14-m3-shim-device.md`（M3 基线）
- `docs/device-evidence/2026-12-14-m4-exec-run{1,2,3}.txt`、
  `docs/device-evidence/2026-12-14-m4-exec-posttrap-run{1,2,3}.txt`
  ——**已作废**：受 §2 两处缺陷影响，仅作历史记录，勿引用其 PASS 结论。

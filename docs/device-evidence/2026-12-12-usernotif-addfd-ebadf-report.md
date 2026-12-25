# USER_NOTIF ADDFD 对 O_PATH 源 fd 返回 EBADF —— 定位与最小修复

日期：2026-12-12  
结论：**不是 USER_NOTIF 不可用，也不是 listener / request id / SELinux / UID / 路径解析问题。失败条件是"被注入的源 fd 以 O_PATH 打开"**。本机内核 5.10.149 的 `SECCOMP_IOCTL_NOTIF_ADDFD` 用 `fget()` 取源 fd，而 `fget()` 以 `FMODE_PATH` 做掩码，O_PATH fd 被视为"不存在" → `EBADF`。该实现自 5.10 到 6.12 上游一致，换内核不会改变结论；修复放在 broker 侧。

---

## 1. 设备与环境

| 项 | 值 |
|---|---|
| 设备 | `192.168.31.124:5555`（trycloud/局域网 adb） |
| 型号 / 代号 | Redmi 23049RAD8C / `marble` |
| 系统 | Android 13 / API 33，MIUI `V14.0.27.0.TMRCNXM` |
| fingerprint | `Redmi/marble/marble:13/TKQ1.221114.001/V14.0.27.0.TMRCNXM:user/release-keys` |
| 内核 | `Linux 5.10.149-android12-9-00001-gda3d81545d1d-ab9545656 #1 SMP PREEMPT` |
| ABI | arm64-v8a（abilist: arm64-v8a, armeabi-v7a, armeabi） |
| App UID | `u0_a450` = 10450（`dumpsys package com.twoyi.sandboxprobe`: userId=10450） |
| App targetSdk / minSdk | 35 / 29 |
| SELinux | `getenforce` = **Permissive**；App 进程 `u:r:untrusted_app:s0:c194,c257,c512,c768`；adb root shell `u:r:ksu:s0` |
| boot_id | `4f68434a-2a5e-42f1-9621-09ece71c2379` |

设备上只写了 `/data`（`/data/local/tmp` 与 App 私有目录），未 remount、未改系统分区。

## 2. 原始失败（既有证据，复现一致）

诊断 APK 的 `USER_NOTIF FAIL e=9 s=50 addfd src=104 req=1 errno=9`：

- 第一次 ADDFD（`/system` 的 `O_PATH|O_DIRECTORY` 打开）就失败；相对路径请求 `openat(dirfd, "marker")` 根本没发生。
- 同一次失败里：source fd=104 的 `F_GETFD` 正常、`fstat` 正常、request id 有效。

## 3. 最小对照（同一 listener/request 框架）

### 3.1 App 内（uid 10450，`-DPROBE_NO_OPATH_FIX` = 未修版本）

| case | source fd | F_GETFD | fstat | id_valid | ADDFD rc | errno |
|---|---|---|---|---|---|---|
| 文件 `O_RDONLY` | 102 | 0x1 | ok, 0100600, isdir=0 | 0 | 101 | 0 |
| 目录 `O_RDONLY\|O_DIRECTORY` | 102 | 0x1 | ok, 040700, isdir=1 | 0 | 101 | 0 |
| 目录 `O_PATH\|O_DIRECTORY` | **104** | **0x1** | **ok, 040700, isdir=1** | **0** | **-1** | **9 (EBADF)** |

三个 case 的前两项（普通文件、目录 O_RDONLY）都在 ADDFD 之后完成了 `openat(dirfd, "etc/marker")` 并读回 `guest-root\n`，即 USER_NOTIF + ADDFD + 目录 fd 映射链路本身是通的。唯一差异是源 fd 的 `O_PATH`。

原始报告：`2026-12-12-usernotif-addfd-report-before.txt`

### 3.2 独立原生复现（root，绕开 App/SELinux/uid，证明是内核行为）

静态 aarch64 测试程序（源码：`2026-12-12-usernotif-addfd-native-repro.c`）：自建 listener，子线程 `openat`，supervisor 逐个字段打印后 ADDFD。

| case（root） | src fd | F_GETFD | fstat | id_valid | ADDFD | errno |
|---|---|---|---|---|---|---|
| 文件 `O_RDONLY` | 5 | 1 | ok 0100777 | 0 | 6 | 0 |
| 目录 `O_RDONLY\|O_DIRECTORY` | 5 | 1 | ok 040777 | 0 | 6 | 0 |
| 目录 `O_PATH\|O_DIRECTORY` | 5 | 1 | ok 040777 | 0 | **-1** | **9** |
| 文件 `O_PATH` | 5 | 1 | ok 0100777 | 0 | **-1** | **9** |
| 目录 `O_PATH`（无 O_DIRECTORY） | 5 | 1 | ok 040777 | 0 | **-1** | **9** |

→ 失败与"目录"无关，与 `uid`/`SELinux`/`App`/`listener` 无关；**只要 srcfd 是 O_PATH 就 EBADF**。

## 4. 根因（内核源码）

`kernel/seccomp.c`（android12-5.10 与本机 5.10.149；5.15/6.1/6.6/6.12 同为该写法）：

```c
kaddfd.file = fget(addfd.srcfd);
if (!kaddfd.file)
        return -EBADF;
```

`fget()` 不是"任意 fd"，而是"可用于普通 I/O 的 file"：

```c
/* fs/file.c */
struct file *fget(unsigned int fd) { return __fget(fd, FMODE_PATH); }
/* __fget_files_rcu(): if ((file->f_mode & mask) == 0) file = NULL; */
```

O_PATH fd 的 `f_mode` 含 `FMODE_PATH`，恰好命中掩码 → `fget()` 返回 NULL → `EBADF`。  
这也解释了为什么 `fcntl(F_GETFD)`、`fstat()`、`ID_VALID` 全部正常：它们直接查 fd 表，不经过 `fget()` 的掩码。

即：**ADDFD 在设计上只接受"可真读写"的源 fd，O_PATH 不在支持范围**，不是本机缺陷。

## 5. 最小修复（broker 侧，不重写）

在构造待注入 fd 前把 `O_PATH` 归一化掉（`O_DIRECTORY`/`O_NOFOLLOW` 保留），源 fd 仍由原来的 `guest_root_open` 解析：

```c
int inject_flags = guest_flags;
#ifndef PROBE_NO_OPATH_FIX
if (inject_flags & O_PATH) {
    /* seccomp ADDFD 用 fget() 取 srcfd，FMODE_PATH 被掩掉 -> EBADF */
    inject_flags &= ~O_PATH;          /* O_PATH -> O_RDONLY */
}
#endif
source_fd = guest_root_open(guest_root_fd, resolved_path, inject_flags, mode);
```

改动位置：`path-trap/android-probe/jni/path_trap_jni.c` 的 `notif_run_case()`（修复 hunk 共 4 行；其余为该次实验新增的诊断输出）。

对原始 `path_trap_jni-usernotif-dirfd-ebadf.c` 的**纯最小补丁**（3 行有效改动，`patch -p0` 可直接应用）见 `2026-12-12-usernotif-addfd-minimal-fix.patch`；`after` APK 就是该变换加上诊断输出后的构建。

**代价/边界**：注入的是可读 fd 而不是 O_PATH：

- 目录：`O_RDONLY|O_DIRECTORY`，作为 `dirfd` 与 O_PATH 等价（`openat`/`fstatat`/`fchdir` 等都可用），但要求目录有 `r` 权限；
- 文件：`O_RDONLY`，语义比 O_PATH 宽（guest 可 `read`），且无读权限时会 `EACCES`；
- 内核没有"注入 O_PATH fd"的通道，要严格保持 O_PATH 语义只能对这类请求回 `-ENOTSUP` 让 guest 走 fallback，但那会牺牲 dirfd 场景。当前自研运行层以 dirfd 相对路径为目标，取"归一化"。

## 6. 修复后结果（通过变体连续 3 次）

`guest-path-probe-usernotif-addfd-after.apk`（`o_path-normalized`）：

| 次数 | 文件 O_RDONLY | 目录 O_RDONLY\|O_DIRECTORY | 目录 O_PATH\|O_DIRECTORY | SUMMARY |
|---|---|---|---|---|
| run1 | PASS（ADDFD 101/0） | PASS（ADDFD 101/0，req2 104/0） | PASS（归一化后 ADDFD 101/0，req2 106/0） | pass=3 fail=0 |
| run2 | 同上 | 同上 | 同上 | pass=3 fail=0 |
| run3 | 同上 | 同上 | 同上 | pass=3 fail=0 |

三次除 request id 外逐字节一致。原始报告：`...report-after-run1/2/3.txt`；界面截图：`2026-12-12-usernotif-addfd-pass.png`。

## 7. 复现命令

```sh
# 构建（before = 保留原行为，after = 归一化）
cd /home/a1/twoyi-selfhost/path-trap/android-probe
EXTRA_CFLAGS=-DPROBE_NO_OPATH_FIX OUT_APK=guest-path-probe-before.apk ./build.sh
EXTRA_CFLAGS=                      OUT_APK=guest-path-probe-after.apk  ./build.sh

# 安装 + 运行 + 取报告
D=192.168.31.124:5555
adb -s $D install -r build/guest-path-probe-before.apk      # 或 after
adb -s $D shell am force-stop com.twoyi.sandboxprobe
adb -s $D shell am start -W -n com.twoyi.sandboxprobe/.MainActivity
sleep 5
adb -s $D shell cat /data/data/com.twoyi.sandboxprobe/files/usernotif_addfd_report.txt
```

原生复现（root，仅写 /data）：

```sh
NDK=/usr/local/android-sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin
$NDK/aarch64-linux-android29-clang -O1 -static -std=c11 -o ntest ntest.c
adb -s 192.168.31.124:5555 push ntest /data/local/tmp/ntest
adb -s 192.168.31.124:5555 shell 'mkdir -p /data/local/tmp/groot/dir; printf "guest-root\n" > /data/local/tmp/groot/file; chmod -R 777 /data/local/tmp/groot'
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ntest /data/local/tmp/groot file 0'        # 0 = O_RDONLY
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ntest /data/local/tmp/groot dir 65536'      # O_RDONLY|O_DIRECTORY
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ntest /data/local/tmp/groot dir 2162688'    # O_PATH|O_DIRECTORY
```

## 8. 产物与 SHA-256

| 文件 | SHA-256 |
|---|---|
| `path_trap_jni-usernotif-addfd-diagnostics.c`（源码） | `c1df1cb9b76e49eb99dc2438ff39959e156e56cee066735d928c4638efe8cccd` |
| `guest-path-probe-usernotif-addfd-before.apk` | `47e78a98d70b7dc56dfa282400732b825ece9b27ec18cbb2eac3cc779d66f93a` |
| `guest-path-probe-usernotif-addfd-after.apk`（修复版） | `48ea49bc7c6a6d2bd4a66793fc54e19efbe0a3ae532d21cd396fdb77a0733fce` |
| `2026-12-12-usernotif-addfd-native-repro.c` | `90ab7af1ee9cb884e05dec3eecf7ab1da0a3d4b1f0fa4fb901cb15aa4fa2c635` |
| `2026-12-12-usernotif-addfd-diagnostics.patch`（诊断+修复全量 diff） | `d8ec32c25d74c06f1dc2ae4a62df7b31f8c3e3f341c494e8db7b3dddb2949147` |
| `2026-12-12-usernotif-addfd-minimal-fix.patch`（纯最小修复） | `b0bd740a5f146028610ea58f09fc9336c0dc2e113c959c6e45daf53522ee67f4` |
| `...report-before.txt` | `2fbe0c42841fc39ac78789a0b233291252d4c8796973d50f6f7d48c2a3d37a86` |
| `...report-after-run1.txt` | `5bc84009f644b1238a1f08feec2636996c690ef6320baec9cdac46839919a782` |
| `...report-after-run2.txt` | `266c572d71628ec9aee8148a1848b476be43bf071a463b8bb4b652910d4fead7` |
| `...report-after-run3.txt` | `cf6ef091cff19db8e9a25f8461cbee822375e57edfa45bebbb4eec19260e5ea1` |
| `2026-12-12-usernotif-addfd-pass.png` | `58fb8dea93fe528412d53208f792cbf058d9eb49f74f7c88217764414bfadb9d` |

已排除的假设（均有对照证据）：

1. listener fd 失效 / request id 过期 —— `ID_VALID=0`，且同一 listener 下另外两个 case 成功；
2. 路径解析/目录映射 —— resolved 路径正确，`fstat` 显示目标就是 `/system`（040700，isdir=1）；
3. SELinux/UID —— root 原生程序（`u:r:ksu:s0`）同样只对 O_PATH 失败；
4. ADDFD 整体不可用 —— 普通文件与 O_RDONLY 目录均连续成功；
5. "目录 fd 不能注入" —— O_RDONLY 目录成功，且注入后可作 dirfd 完成相对 `openat`。

## 9. 附带发现（未修，超出本次范围）

`p0/guest_root.c` 的 `guest_root_open()` 在正常完成路径上只 `close(current)`，`parents[]` 中仍打开的祖先目录 fd 没有关闭（只有 `..` 回退和绝对符号链接路径会关闭），即每解析一个含中间目录的路径会泄漏 `depth-1` 个 fd。与本次 EBADF 无关（泄漏只会累积到 `EMFILE`），建议单独立项修。

# proot 在假根设备上的实测（musl-static aarch64，2026-12-25）

## 0 结论先说

**proot 现在就能用，不需要等任何前置条件。**

- ptrace 通路在 `untrusted_app` 域**实测可用**（ATTACH / TRACEME / `/proc/PID/mem` 全部通过）。
- proot 已交叉编译成 **musl-static aarch64、ET_EXEC、820856 B**，在设备上**不经 shim 直跑**。
- `-0`（假 root）模式跑通：`uid=0(root)`、`git 2.45.4`、`node v20.15.1`、`npm 10.9.1`、`>/dev/null`、guest `/etc/passwd`。
- 配方已固化：`path-trap/proot/build-proot.sh`，PC 仓库 commit **462ef32**。

**定位**：proot 不是 shim 的替代品，是**并行路线**。
两者**不能叠加**（shim 已把 guest 路径翻成宿主路径，proot 会再按自己的 rootfs 翻一次 → 双重翻译）。
但 proot 补上了 shim 的两个 P0 缺口：**`/dev` 绑定**和**假 root（uid 0）**。

---

## 1 机制验证：ptrace 到底能不能用

探针 `proot.c`（musl-static，经 shim 跑，`$R/tmp/proot`）：

| 检查 | 结果 |
|---|---|
| 父进程 `PTRACE_ATTACH` 子进程 | `rc=0` ✅ |
| `/proc/<pid>/mem` `O_RDWR` | `fd=3` ✅ |
| `/proc/<pid>/maps` `O_RDONLY` | `fd=3` ✅ |
| 子进程 `PTRACE_TRACEME` | `rc=0` ✅ |
| `PTRACE_GETREGSET`（探针参数写错，非权限） | `EFAULT 14` |

即：Android 13 的 zygote seccomp 白名单**没有封 ptrace**，app 域可以 trace 自己的子进程。
这一条是 proot 全部能力的基石，此前的「proot 是死路」判断在此被推翻。

---

## 2 构建：三个必须踩对的坑（已写进脚本注释）

1. **talloc 2.4.3**
   - 不做交叉 waf（要 cross-answers 文件，几十项）。
   - 用本机 gcc 跑一次 `./configure --disable-python` 生成 `bin/default/config.h`，再拿它交叉编 `talloc.c`。
   - 编译必须带 `-D__STDC_WANT_LIB_EXT1__=1`，否则 `replace.h` 直接 `#error`。
2. **必须内嵌 proot 的 loader**
   - `loader/loader.c` + `loader/assembly.S`，aarch64 的 `LOADER_ADDRESS = 0x2000000000`（`src/arch.h`），要显式 `-Wl,-Ttext=0x2000000000`。
   - 第一次我塞了**空 blob**，结果 **连静态 ELF 都 `Exec format error`** —— proot 对每个 exec 都会注入 loader，空 loader 必 ENOEXEC。
3. **链接器必须显式指定**
   - 漏 `--ld-path=/usr/bin/aarch64-linux-gnu-ld` → `无法辨认的仿真模式: aarch64linux`。
4. 其它
   - `cli/care.c` 必须排除，否则 `queue_item` 未定义（care 依赖 libarchive，跳过）。
   - `build.h` 手写（`HAVE_PROCESS_VM 1`、`HAVE_SECCOMP_FILTER 1`）。
   - 38 个 `.c` + `talloc.o` + `loader_blob.o` + musl crt/libc/libgcc。

产物：`type=EXEC`、无 `PT_INTERP`、`820856 B`。脚本末尾自检这两条。

---

## 3 设备实测（`$R/tmp/proot`，`PROOT_TMP_DIR=$R/tmp`）

| 命令 | 结果 |
|---|---|
| `proot --version` | ✅ 直跑（不经 shim） |
| `-r $R /bin/sh -c 'echo'`（非 `-0`） | ❌ `vpid 1: terminated with signal 31`（SIGSYS） |
| `-0 -r $R /bin/sh -c 'echo C-OK'` | ✅ `C-OK` rc=0 |
| `-0` + `busybox id` | ✅ `uid=0(root) gid=0(root) groups=3003,9997,20327,50327` |
| `-0` + 静态 `node` | ✅ `uid=0 gid=0` |
| `-0 -l -b /dev -b /proc -b /sys -w /` | ✅ `git 2.45.4` / `node v20.15.1` / `npm 10.9.1` / `echo hi > /dev/null` / guest `/etc/passwd` |
| 非 `-0` + 静态 `node -e` | ✅ `NONZERO-OK` |
| 非 `-0` + 动态 `busybox` | ❌ SIGSYS |
| 不带 `-b /dev` | ❌ git 报 `could not open '/dev/null'` |
| `-l`（link2symlink）`ln` | ❌ `Operation not permitted` rc=1 |
| `-l` `cp -al a b` | ⚠️ `rc=0` 但 `b/f` **不存在**（悬空链接） |
| 不带 `-l` `ln` | ❌ `Permission denied` rc=1（与 shim 同） |
| PATH 未设时 `ls`/`cat` | ❌ `not found`（proot 不注入 PATH，需自己 `export PATH=/bin:/usr/bin`） |

---

## 4 为什么非 `-0` 会 SIGSYS，`-0` 不会

- tracee（busybox）继承 zygote 的白名单 seccomp，白名单外 syscall 返回 `RET_TRAP` → 内核直接发 SIGSYS。
  - **shim 能活**，是因为它自己装 `RET_TRAP` filter 并带 SIGSYS handler 翻译后 replay。
  - **proot 的 tracee 没人兜** → 直接被杀。
- 非 `-0` 时 proot 开 seccomp 加速（`ptrace acceleration (seccomp mode 2) enabled`），未被它拦截的 syscall 直达内核 → 踩白名单（如 439 `faccessat2`）→ SIGSYS。
- `-0`（fake_id0 扩展）时 proot 对每个 syscall 都 ptrace 拦截并改写，白名单外调用被替换掉 → 不触发。

→ **在 app 域用 proot，必须带 `-0`。**

---

## 5 与 shim 的对比（决定何时用哪个）

| 能力 | shim（loader_shim） | proot |
|---|---|---|
| 路径翻译 | ✅ 需逐 syscall 补（已补 D-1/D-5/D-7、execveat/faccessat2） | ✅ 完整 |
| 假 root / uid 0 | ❌ seccomp 拦 `setuid`（D-6） | ✅ `-0` |
| 绑定挂载 | ❌ 无（`/dev` 整体判给宿主，D-8） | ✅ `-b /dev -b /proc -b /sys` |
| 硬链接降级 | ❌ EACCES（SELinux 禁 `app_data_file` 硬链接） | ⚠️ `-l` 存在但会**悬空** |
| 白名单外 syscall | ✅ 自己的 SIGSYS handler 兜住 | ❌ 非 `-0` 即死 |
| 单进程开销 | 极低（一个 seccomp filter + handler） | 高（每个 syscall 两次 ptrace 停） |
| 动态 guest ELF | ✅ 经 guest `ld-musl` | ✅ 内嵌 loader |
| 静态 guest ELF | ✅ | ✅ |

**建议分工**：
- 日常跑 guest 程序（node/npm/git/脚本）→ **shim**（开销小、已验证 18/18）。
- 需要 root 语义（装包写 `/usr`、`chown`、`chmod` 任意）、需要 `/dev`、需要 bind mount → **proot -0**。
- 永远不要「shim 里跑 proot」或「proot 里跑 shim」。

---

## 6 用法模板

```sh
R=/data/user/0/com.example.pi/rt
export PROOT_TMP_DIR=$R/tmp            # 不设会报 "can't create temporary file"
$R/tmp/proot -0 -l -b /dev -b /proc -b /sys -r $R -w / /bin/sh -c '
  export PATH=/bin:/usr/bin
  ...
'
```

已知无害噪音：`can't chdir(...) in the guest rootfs` + `default working directory is now "/"`
（宿主 cwd 不在 guest 内；加 `-w /` 即可）。

---

## 7 待办（不阻塞主线）

1. `link2symlink` 悬空风险：`cp -al` 会静默产悬空链接（比 EACCES 更危险）→ 若想默认开 `-l`，先验 `tar`/`rsync --link-dest`/`git clone`。
2. proot 下网络（`npm install`）未测。
3. proot 的 `/proc/self/*` 行为与 shim 合成方案的差异（PROMPT ①）。
4. `-0` 下 `chown`/`mknod` 是否被 fake_id0 正确吞掉（写 `/usr` 的真实需求）。
5. proot 二进制目前只在 `$R/tmp/proot`，要长期用应挪到 `$R/usr/bin/proot` 并纳入 `build-proot.sh` 发布流程。

---

## 附：本轮同时完成的两处 shim 补丁（commit 12e67f8）

- `execveat(281)`：只拦 `AT_FDCWD`，复用 execve 分支（arg 偏移 1）；fd 相对/`AT_EMPTY_PATH` 放行（fd 已是翻译后宿主文件）。实测 `ev2 sb → T1-OK AA`、`bad → ENOENT`、`rel → rc=0`。
- `faccessat2(439)`：app seccomp 自己对 439 `RET_TRAP`，replay 439 会无限递归（实测反复 `TRAP nr=0x1b7`）。故 `flags==0` 降级成 `faccessat(48)`（语义等价），`flags!=0` 返回 `ENOSYS`（不静默给错答案）。实测 `faccessat2[guest] rc=0`、`[missing] ENOENT`、`flags ENOSYS`。
- 回归 18/18。

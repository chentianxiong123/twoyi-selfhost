# loader_shim_aarch64 缺陷排查报告（2026-12-21）

> **全部问题（12 条 shim 缺陷 + 8 条环境/打包问题）的汇总与可修性判定，见：**
> `两仪-问题总表-可修性判定-20261223.md`
> 能力边界实测见：`两仪-假根能力边界-实测-20261223.md`

> 结论先行：shim 有两个致命缺陷。
> **BUG-7（最致命）**：shim 内部的 root dirfd 暴露在 guest 可见的 3/4 号 fd 上，
> 任何程序执行 `closefrom()` 后**所有路径翻译永久失效**（全部 `EBADF`）—— OpenSSH、绝大多数 daemon 必中。
> **BUG-1**：shim 只翻译了一部分 syscall 的路径（open/stat/readdir/access/realpath/execve 等），
> 而 **mkdir / rename / unlink / chmod / utimes / symlink / mkdtemp / statfs / chdir 全部未翻译**（直接拿 guest 路径去访问宿主）。
> 后果：任何"需要建目录 / 改名 / 删除 / 软链"的程序（npm、git init、pip、编译器等）在假根里必然失败。
> 这不是 npm 的问题，是 shim 的翻译表不完整。

---

## 0. 复现环境

| 项 | 值 |
|---|---|
| 设备 | Android 13 (API 33)，Kernel 5.10 |
| 域 / uid | `untrusted_app` / 10327 |
| 假根 | `$R = /data/user/0/com.example.pi/rt`（musl / Alpine 3.20） |
| shim | `./loader_shim_aarch64`（86KB，用法 `--root $R <exe_rel> [args]`） |
| 被测 guest | `$R/usr/bin/node` = v20.15.1（Alpine 官方 musl 包） |
| 调用方式 | `HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/node -e '<js>'` |

---

## 1. 缺陷清单（按严重度）

> 完整清单（含 S1–S12 / E1–E8 编号与可修性判定）见 `两仪-问题总表-可修性判定-20261223.md`。

### 🔴 BUG-1：一半的 path syscall 未做 root 前缀翻译（致命）

**现象**：同一路径，open 能落进假根，mkdir 却落到宿主。

```
guest: /tmp/t1  →  宿主 $R/tmp/t1        （open/openat 已翻译 ✅）
guest: /tmp/m1  →  宿主 /tmp/m1          （mkdir 未翻译 ❌ → ENOENT，因为宿主无 /tmp）
```

**证据 A（翻译 ✅）**：`open` 建文件后 `existsSync` 为 true，宿主侧 `$R/tmp/t1` 真实存在。
**证据 B（未翻译 ❌）**：`mkdir /tmp/m1` 返回 ENOENT；而 `mkdir <宿主绝对路径>/tmp/hd1` 却 **成功** ——
说明 mkdir 拿到的是**原样路径**，根本没加 `$R` 前缀。

**实测矩阵**（`fs.writeSync(1)` 直出，避免日志缓冲）：

| 操作 | guest 路径 `/tmp/...` | 判定 |
|---|---|---|
| `open` / `writeFileSync` / `readFileSync` | OK | **已翻译** |
| `stat` / `lstat` / `readdir` | OK | **已翻译** |
| `access` | OK | **已翻译** |
| `realpath` | OK | **已翻译** |
| `truncate`（走 open） | OK | **已翻译** |
| `copyFile`（走 open） | OK | **已翻译** |
| `execve`（spawn 子进程） | OK | **已翻译** |
| **`mkdir` / `mkdirat`** | **ENOENT** | ❌ **未翻译** |
| **`mkdtemp`** | **ENOENT** | ❌ **未翻译** |
| **`rename` / `renameat`** | **ENOENT** | ❌ **未翻译** |
| **`unlink` / `unlinkat`** | **ENOENT** | ❌ **未翻译** |
| **`chmod` / `fchmodat`** | **ENOENT** | ❌ **未翻译** |
| **`utimes` / `utimensat`** | **ENOENT** | ❌ **未翻译** |
| **`symlink`** | **ENOENT** | ❌ **未翻译** |
| **`statfs`** | **ENOENT** | ❌ **未翻译** |
| **`chdir`** | **ENOENT** | ❌ **未翻译** |

> 修复方向：**不要逐个 syscall 打补丁**，改成"凡是参数含 path 的 syscall 统一走同一个 `translate_path()`"。
> 需要覆盖（aarch64 号）：openat(56) mkdirat(34) unlinkat(35) renameat(38) fchmodat(53) utimensat(88)
> symlinkat(36) readlinkat(78) fstatat(79) faccessat(48) linkat(37) truncate(45) chdir(49) statfs(43)
> execve(221) chroot(51) mknodat(33) …… 建议直接在 seccomp ptrace 或 LD_PRELOAD 层做**通用前缀改写**。

---

### 🔴 BUG-2：`mkdirSync(path, {recursive:true})` 挂死（进程不返回）

**复现**（8 秒硬超时，rc=124）：

```bash
HOME=/tmp timeout 8 ./loader_shim_aarch64 --root $R usr/bin/node -e \
  'const fs=require("fs");fs.writeSync(1,"start\n");try{fs.mkdirSync("/var/tmp",{recursive:true});fs.writeSync(1,"ok\n")}catch(e){fs.writeSync(1,"err "+e.code+"\n")}process.exit(0)'
# 输出只有 "start"，然后被 timeout 杀 → 死循环/无限重试
```

**原因推测**：`/var` 在宿主是只读（mkdir → EROFS），libuv 的 recursive mkdir 在 EROFS 上会向上重试父目录，
而 shim 的路径翻译在"未翻译的 mkdir"下把每次重试都导向宿主只读根 → **无限重试不退出**。
（非 recursive 的 `mkdir("/var/tmp")` 立刻返回 ENOENT，说明死循环只发生在 recursive 的父级回溯里。）

**影响**：任何用 `mkdir -p` 语义的程序（npm 建缓存目录、`node_modules`、tar 解包、包管理器）都会**整条命令挂住**，
表现为"命令看起来卡死了"——这就是排查过程中"老阻塞"的元凶。

---

### 🟠 BUG-3：guest 环境变量泄漏宿主值（"割裂"的直接来源）

```
process.env.TMPDIR = /data/user/0/com.example.pi/files      ← 宿主路径，guest 不该看到
process.env.HOME   = /tmp                                  ← 这个是调用方传的（OK）
os.tmpdir()        = /data/user/0/com.example.pi/files      ← 后果：npm 的 tmp 目录跑出假根
process.cwd()      = /data/data/com.example.pi/files/home/pi-cwd/20261121   ← 宿主路径直接露给 guest
```

**后果**：
1. `os.tmpdir()` 返回宿主路径 → npm/cacache 把临时文件写进宿主树 → 再被 BUG-1 的未翻译 rename 弄成 ENOENT；
2. 任何报错栈里都出现 `/data/data/com.example.pi/...` 一长串宿主路径 —— 假根的"统一世界"当场破功。

**修复**：shim 启动时应**重写/清除** guest 可见的 `TMPDIR/TEMP/TMP/HOME/PWD/OLDPWD`，并让 `getcwd(2)` 返回 guest 视角路径（而不是原样透传宿主 cwd）。

---

### 🟡 BUG-4：`chdir` 未翻译 + `getcwd` 透传宿主

`chdir("/tmp")` → ENOENT；即便成功，`process.cwd()` 也仍返回宿主绝对路径。
→ 所有相对路径的程序（git 的 `-C`、make、npm 的 prefix 解析）都会基于**宿主 cwd** 计算，进一步放大 BUG-1。

### 🟠 BUG-5：挂死的子进程不可中断（`spawnSync({timeout})` 杀不掉）

用 node 的 `spawnSync(..., {timeout:8000})` 去跑触发 BUG-2 的命令，**60 秒都不返回**；
只有外层 shell 的 `timeout` 才能收掉。说明 shim 拉起的进程对信号处理/进程组回收有问题。

**影响**：任何超时保护机制（node 自己的 timeout、上层重试逻辑、CI 的 job timeout）都失效，
表现为"命令永远卡着"。修复 BUG-2 后建议顺带核对信号转发（SIGTERM/SIGKILL/进程组）。

### 🟡 BUG-6：宿主绝对路径被强行加 root 前缀（设计需明确）

```bash
# 脚本放在宿主目录，用宿主绝对路径调用：
HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/node \
  /data/data/com.example.pi/files/home/pi-cwd/20261121/t/shim-selftest.js
# → Error: Cannot find module '/data/data/com.example.pi/files/home/...' (MODULE_NOT_FOUND)
```

即 `open` 对**任何**绝对路径都加 `$R` 前缀 → 宿主文件在 guest 里**完全不可达**。
隔离语义本身是对的（guest 看不到宿主），但：
- 报错信息里回显的是**原路径**，看不出"被翻译过"，极易误判为文件不存在；
- 需要访问宿主时没有任何显式通路（如 `/host` 绑定挂载）。

**建议**：① 报错时把翻译后的真实路径也带出来；② 提供显式只读绑定（如 `--bind /host:/data`）供需要时使用。

---

## 2. 这些缺陷如何解释之前的所有现象

| 之前的现象 | 真实原因 |
|---|---|
| `npm install semver` → `ENOENT /tmp/.npm/_cacache/tmp/6396a8e5` | BUG-1：`mkdtemp` 未翻译（宿主无 /tmp） |
| `npm install` → `EEXIST rename /tmp/.npm/_cacache/tmp/...` | BUG-1：`rename` 未翻译 |
| `git init /tmp/myrepo` → `cannot mkdir: No such file or directory` | BUG-1：`mkdir` 未翻译 |
| `git --version` 却正常 | 只读场景不需要 mkdir/rename/unlink ✅ 与判断一致 |
| `python3` 能跑、stdlib 全通 | 纯读+open，未踩未翻译 syscall ✅ |
| 命令"老阻塞"、要 `timeout` 才回来 | BUG-2：recursive mkdir 死循环 |
| `os.tmpdir()` 是宿主路径 | BUG-3：环境变量泄漏 |
| 目录里全是 `/data/data/...` 长串 | BUG-3/4：cwd 与 env 透传 |

---

## 3. 给修 bug 的人的验收标准

修完后，下面这条自测脚本**必须全绿**（已放在 `t/shim-selftest.js`）：

```bash
HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/node t/shim-selftest.js
```

覆盖：mkdir / mkdir -p / mkdtemp / rename / unlink / symlink / chmod / utimes / statfs / chdir /
recursive-mkdir-只读路径不挂死 / env 不泄漏 / cwd 是 guest 视角。

**当前实测结果（修复前基线）**：`失败 12 项 ❌`

```
✓ write+read guest   ✓ stat guest   ✓ readdir guest   ✓ access guest   ✓ truncate
✗ mkdir guest(ENOENT)  ✗ rename  ✗ unlink  ✗ mkdtemp  ✗ symlink+readlink
✗ chmod  ✗ utimes  ✗ statfs  ✗ chdir
✗ cwd 是 guest 视角  ✗ TMPDIR 不泄漏宿主  ✗ os.tmpdir() 不泄漏宿主
✓ spawn 子 node
（挂死项单独跑：rc=124）
```

最终业务验收（三连）：

```bash
# 1) git 能完整干活
HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/git init /tmp/r && \
HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/git -C /tmp/r commit --allow-empty -m x

# 2) npm 能装包
HOME=/tmp NODE_EXTRA_CA_CERTS=/etc/ssl/certs/ca-certificates.crt \
  ./loader_shim_aarch64 --root $R usr/bin/node /usr/lib/node_modules/npm/bin/npm-cli.js \
  install semver --prefix /tmp/np

# 3) 装完能 require
HOME=/tmp ./loader_shim_aarch64 --root $R usr/bin/node -e 'console.log(require("/tmp/np/node_modules/semver").valid("1.2.3"))'
```

---

## 6. 附加发现（2026-12-23 补测）：exec 例外会**无重启自己失效**

排查过程中 shim 突然全员 `Permission denied`（连宿主 runtime 的 bionic node 也是），而 `uptime` 显示**没重启**（13h）。
AVC 日志揭真相：

```
avc: granted { execute }          for loader_shim_aarch64  ← 旧 patch 还在
avc: denied  { execute_no_trans } for loader_shim_aarch64  ← 缺这个 perm
```

**两个坑**：
1. `ksud sepolicy patch "... execute execute_no_trans"` **只吃第一个 perm**（输出里 perm 只有 `execute`），必须**分两条命令**打。
2. 规则会**在运行中失效**（不是重启才失效）→ 不能指望“打一次管到底”。

**自持修法（已落地，不靠重打包）**：`/data/adb/post-fs-data.d/99-exec.sh`

```sh
#!/system/bin/sh
ksud sepolicy patch "allow untrusted_app app_data_file file execute"
ksud sepolicy patch "allow untrusted_app app_data_file file execute_no_trans"
```

→ 每次开机自动补回，不用改 APK 的 `targetSdk`。（`targetSdk=28` 仍是更彻底的方案，但这条能立刻止血。）

---

## 7. 🔴🔴 BUG-7（2026-12-23 新发现，**比 BUG-1 更致命**）：内部 root fd 暴露在 guest fd 空间，`closefrom()` 后路径翻译永久瘫痪

> 一句话：shim 把自己持有的 **root dirfd 放在 guest 可见的 3/4 号 fd** 上。
> 任何程序执行 `closefrom(STDERR_FILENO+1)`（daemon/ssh/npm 的标准动作）就会把它关掉，
> 从此**所有** path syscall 一律返回 `EBADF`，且**不可恢复**。

### 症状

```
$ ./loader_shim_aarch64 --root $R usr/sbin/sshd -t
/etc/ssh/sshd_config: Bad file descriptor        ← 空配置、-f /tmp/x 也一样
$ ./loader_shim_aarch64 --root $R usr/bin/ssh -V
No user exists for uid 10327                     ← 其实是 getpwuid 的 fopen 拿到 EBADF
```

### 直接证据（shim 自带 `SHIM_DEBUG=1 SHIM_REPORT=1`）

```
TRAP nr=0x38 path=/dev/null            -> 6     ← 正常
TRAP nr=0x38 path=/proc/17693/fd       -> 6     ← 这就是 closefrom() 在扫 fd 表
TRAP nr=0x38 path=/etc/ssl/openssl.cnf -> -9    ← EBADF！
TRAP nr=0x38 path=/etc/ssh/sshd_config -> -9    ← EBADF！
```

`0x38 = 56 = openat`；`-9` 是 **shim 自己返回的**，不是内核。
OpenSSH 源码对照：`load_server_config()` 里 `fopen()` 失败 → `perror(filename)`（servconf.c:2651）；
而 `closefrom()` 调用点：`ssh.c:692`、`session.c:1504/1638`、`readconf.c:557`、`readpass.c:280`。

### 最小复现（6 行，musl python 经 shim）

```python
import os
print(os.open('/etc/passwd', os.O_RDONLY))        # 5  ✅
fds = [int(x) for x in os.listdir('/proc/self/fd')]
print(fds)                                        # [0,1,2,3,4,5,6] ← 3/4 是 shim 的内部 fd！
for fd in fds:
    if fd > 2:
        try: os.close(fd)
        except OSError: pass
os.open('/etc/passwd', os.O_RDONLY)               # OSError: [Errno 9] Bad file descriptor ❌
```

实测：`closefrom` 之后 `/etc/passwd`、`/etc/ssh/sshd_config`、`/usr/bin/node` **全部 EBADF**。
关键旁证：guest 进程自己只 open 过 1 个 fd，`/proc/self/fd` 却列出 0~6 —— 多出来的 3/4 就是 shim 的 root dirfd。

**不可恢复**：事后用 `dup2(/dev/null, 3)` / `dup2(/dev/null, 4)` 想占回 3/4 号 fd 也无效，
连 `open("/dev/null")` 都直接 EBADF → 进程级 workaround 不存在，必须改 shim。

### 建议修法（按性价比排序）

1. **内部 fd 挪到高位 + `O_CLOEXEC`**：例如 `dup2(rootfd, 1000)`，并在所有内部 fd 上加 `FD_CLOEXEC`；
2. **拦截 fd 生命周期 syscall**：`close(57)/close_range(436)/dup3(24)/fcntl(F_DUPFD)`，遇到内部 fd 返回成功但不真关；
3. **兜底自愈**：翻译时若 `openat(rootfd, …)` 返回 `EBADF`，就用记录下来的 root **路径**重新 `open(O_PATH|O_DIRECTORY)` 一次再重试（一行兜底，能救所有 closefrom 程序）；
4. 顺带：`EBADF` 应该映射成日志里的显式 `[shim] rootfd lost`，而不是伪装成普通 errno。

### 影响面

| 程序 | 是否中招 | 原因 |
|---|---|---|
| OpenSSH `ssh` / `sshd` | ❌ 完全不可用 | `ssh.c:692` `closefrom()` |
| 绝大多数 daemon（nginx、cron、supervisord…） | ❌ | 启动即 closefrom |
| npm | 部分 | 某些路径会关 fd |
| busybox / sed / dash / python / node 脚本 | ✅ | 不 closefrom |

---

## 8. SSH 能力实测（2026-12-23）：协议栈在假根里**完全可用**，只有 OpenSSH 二进制被 BUG-7 挡

OpenSSH 9.7p1（Alpine 官方 musl 包）已装进 `$R`，二进制/库/CA 都正常：

- ✅ `ssh -V` → `OpenSSH_9.7p1, OpenSSL 3.3.7`（但 `getpwuid` 因 BUG-7 失败）
- ✅ `ssh-keygen -q -t ed25519 -N "" -f /etc/ssh/ssh_host_ed25519_key` **成功生成主机密钥**
- ❌ `sshd -t` / `ssh` 全部因 BUG-7 的 EBADF 中断

**绕开 OpenSSH 二进制、验证协议栈与网络能力**：用纯 JS 的 `ssh2`（musl node 跑在假根里做服务端，宿主 bionic node 做客户端）：

```
服务端（假根内，musl node v20.15.1）: LISTENING 127.0.0.1:2222，运行时用 crypto 生成 RSA 主机密钥
客户端（宿主 bionic node）           : 完整 KEX + AES-GCM + password 认证 + channel open + exec
CLIENT GOT: hello from fake root; cmd=whoami; node=v20.15.1
```

→ **结论**：假根的网络栈、musl node 的 crypto（含 AES-GCM）、socket/listen、SSH 协议栈全部 OK。
`sshd` 跑不起来**纯粹是 shim BUG-7**，不是能力缺失。修掉 BUG-7 后 OpenSSH 即可用（还需 `/etc/passwd` 里有对应 uid、`/var/empty` 存在 —— 两者已就绪）。

---

## 9. 🔴 BUG-8：`accept`(202) 未实现，但 `accept4`(242) 可用（监听能力不对等）

监听本身没问题，**但取决于程序调哪个 syscall**：

```
$ busybox nc -l -p 8098      # 宿主连上去后：
nc: accept: Function not implemented

SHIM 轨迹：TRAP nr=0xca unknown -> -26        # 0xca = 202 = accept，未处理
```

对比实测：

| 程序 | 监听 | 说明 |
|---|---|---|
| musl **node** + `ssh2`（SSH 服务端） | ✅ 完整握手/认证/exec | libuv 走 `accept4`(242) |
| musl **python** `-m http.server` | ✅ 宿主 curl 拿到 `hi from fake root` | musl `accept()` → `accept4` |
| **busybox nc -l** | ❌ `accept: ENOSYS` | 直接命中 `accept`(202) |

→ shim 应把 `accept`(202) 补齐（转发到 `accept4(fd,addr,len,0)` 即可，一行）。

---

## 10. 🔴 BUG-9 / BUG-10 / BUG-11（2026-12-23 新增）

### BUG-9：路径含 `..` 一律 EACCES(13)

```
/usr/lib/../include        → EACCES
/tmp/../etc/passwd         → EACCES
/usr/include/./stdio.h     → OK（`./` 正常，只有 `..` 死）
```

后果：**gcc 的内置 include 路径带 `..`** → `cc1: error: ...: Permission denied`，必须 `-nostdinc -isystem` 绕开。
建议：做规范化时按组件处理 `..`（而不是遇到就拒），规范化后仍需校验不越出 root。

### BUG-10：`posix_spawn` / vfork 子进程必崩

```
os.posix_spawn('/bin/busybox',['busybox','true']) → 子进程 exit 139 (SIGSEGV)
fork + execv('/bin/busybox')                      → exit 0  ✅
```

后果：**gcc 驱动器 6/6 全挂**（rc=132 SIGILL，它用 posix_spawn 起 cc1/as）；所有用 `posix_spawn` 的程序同样中招。
推测根因：vfork 共享地址空间时 shim 的 trap 重写逻辑与子进程冲突。

完整的边界矩阵见 `两仪-假根能力边界-实测-20261223.md`。

### BUG-11：`bind()` 的 unix socket 路径不翻译

```python
s.bind('/tmp/x11.sock')                  → FileNotFoundError (ENOENT)
s.bind('<宿主绝对>/rt/tmp/x11.sock')      → OK，roundtrip 正常
```

`bind(200)` 的 `sockaddr_un.sun_path` 是路径，但 shim 只翻译裸路径参数。
**影响**：X11 display socket（`/tmp/.X11-unix/X0`）、docker、systemd socket activation。
**修法**：在 `bind`/`connect` 里判断 `AF_UNIX` 并翻译 `sun_path`，同时重算长度字段。

---

## 11. 已确认"能用"的部分（不需要修）

- ✅ musl node v20.15.1 / npm 10.9.1（Alpine 官方包）能启动、能解析依赖
- ✅ Python 3.13.18（stdlib 全通）
- ✅ git 2.45.4（只读操作、`--version`、`log`、`diff` 可用）
- ✅ busybox / dash / sed
- ✅ HTTPS + CA（`NODE_EXTRA_CA_CERTS=/etc/ssl/certs/ca-certificates.crt`）
- ✅ 包安装通路：宿主 `curl` 下 `.apk` → 宿主 `tar` 解进 `$R`（不需要 apk 工具；`apk` 需先 `apk add --initdb`）

---

## 12. BUG-1 补充实测（2026-12-24，含一次真实事故）

### 12.1 事故：文档搬迁被 BUG-1 打断

今天把 16 个 `.md` 从假根搬到 192.168.31.204，脚本流程是「上传 → 比对字节数 → 删本地」。前两步全过，第三步崩：

```
Error: ENOENT: no such file or directory, unlink '/tmp/docs/ANDROID-DEPLOY-agentlink.md'
    at Object.unlinkSync (node:fs:1884:11)
```

**文件明明存在**（`statSync` 刚读过它，上传也成功了），`unlinkSync` 却报 ENOENT。
原因就是 BUG-1：`unlink` 没翻译路径 → 内核去找宿主的 `/tmp/docs/...` → 不存在。
**最后只能回宿主用 `rm` 删。**

> 这不是理论缺陷，是第一次**咬到生产流程**：凡是「假根内建目录 / 建软链 / 删除 / 改名」的动作，现阶段一律必须回宿主做。

### 12.2 补测矩阵（补 BUG-1 原表漏掉的项）

| 操作 | syscall | 结果 | 落点（宿主侧验证） |
|---|---|---|---|
| `rmdir` / `rmdir -r` | `unlinkat(AT_REMOVEDIR)` | **ENOENT** | ❌ 未翻译 |
| `ln`（硬链接） | `linkat` | **ENOENT** | ❌ 未翻译 |
| `ln -s` | `symlinkat` | **ENOENT** | ❌ 未翻译 |
| `readlink` | `readlinkat` | **ENOENT** | ❌ 未翻译 |
| `mknod` | `mknodat` | 未测（预期同） | — |
| `df /` | `statfs` | **显示宿主 `/dev/block/dm-9`** | ❌ 未翻译（比 ENOENT 更隐蔽：**静默给错答案**） |
| `mkdir /root/a/b` | `mkdirat` | **EROFS** | ❌ 落到**宿主只读根** → 第二个证据点 |
| `touch /tmp/t1` | `openat(O_CREAT)` | ✅ OK | ✅ `$R/tmp/t1` 存在（走 open 所以躲过） |
| `cp /tmp/u8 /tmp/u7` | `openat` 双向 | ✅ OK | ✅ 同上 |
| `cd /tmp && pwd` | `chdir`/`getcwd` | ✅ 本机通过 | ⚠️ 与 BUG-4 记录不一致，需重测（可能已修或取决于调用方式） |

### 12.3 两条新证据的价值

1. **`EROFS` 这条链**：`mkdir /root` → 落到宿主 `/`（Android 只读根）→ `EROFS`。
   这比 `ENOENT` 更有说服力：**宿主 `/root` 不存在时是 ENOENT，存在但只读时是 EROFS**，两种错都指向同一件事——路径没加 `$R` 前缀。
2. **`statfs` 静默给错答案**：`df /` 报宿主分区，不报错。
   ⇒ 这类「不报错但答错」的 syscall 比 ENOENT 危险得多，排查时不能只看 errno，要**对宿主侧做交叉验证**。

### 12.4 结论不变，但优先级要提

BUG-1 仍是**第一优先级**，而且现在有了真实事故支撑。在它修好之前，本项目所有「建目录 / 建软链 / 删除 / 改名」都必须走宿主动手 —— 这也解释了之前那条历史包袱「**每次装包后必须把绝对软链手工改成相对**」：因为**假根里根本建不了软链**。

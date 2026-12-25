# Alpine 在假根里能不能跑 · fake-root 决策（2026-12-25 实测）

设备：`com.example.pi`（uid 10327 / `untrusted_app`），rootfs `$R=/data/user/0/com.example.pi/rt`
shim：`shim_sa8`（323896 B，md5 `afdab09297d9ebc180aa6920ea423d2c`），全部经 `--root $R` 运行
proot：`$R/usr/bin/proot`（820856 B），`-0 -b /dev -b /proc -b /sys -r $R -w /`

---

## 一句话结论

**Alpine 已经跑起来了，而且能自举（gcc -O2 编译出可执行程序并运行）。**
唯一系统性障碍是 **SELinux 禁止在 `app_data_file` 上建硬链接**，因此"用硬链接去重"的包（典型：`tzdata`）装不上；这不是 shim/proot 的缺陷，proot `-l` 也绕不过。

---

## 1. apk 全链路实测

| 步骤 | 命令（经 shim） | 结果 |
|---|---|---|
| 版本 | `sbin/apk --version` | `apk-tools 2.14.14, compiled for aarch64` ✅ |
| 索引（无 keys） | `apk update` | `WARNING: UNTRUSTED signature` ❌ |
| 索引（跳过验签） | `apk update --allow-untrusted` | `v3.20.10-127-g63f2a2a01af`，**5544 packages** ✅ |
| 装公钥 | `apk add --allow-untrusted alpine-keys` | 4 个 `.pub` 落地 ✅ |
| 索引（有 keys） | `apk update` | ✅ trusted 通过 |
| 下载单包 | `apk fetch -o /tmp zlib` | `zlib-1.3.2-r0.apk` 54157 B ✅ |
| 多包 + 依赖 | `apk add --allow-untrusted curl` | 12 个包 ✅ |
| 新装程序运行 | `curl --version` | `curl 8.14.1 (aarch64-alpine-linux-musl)`，OpenSSL/3.3.7、zlib/1.3.2、brotli/1.1.0、zstd/1.5.6、c-ares、libidn2、libpsl、nghttp2 全部加载 ✅ |
| HTTPS 联网 | `curl -w '%{http_code}' https://dl-cdn…/APKINDEX.tar.gz` | `http=200`，2.60 s ✅（需先补 `cert.pem`） |
| 已装规模 | `apk info \| wc -l` | 31 包 / 372 M ✅ |

### 坑 A：`/etc/apk/keys/` 是空的

`$R/etc/apk/keys/` 目录存在但 **0 个文件** → `apk update` 报 `UNTRUSTED signature`。
修复：`apk add --allow-untrusted alpine-keys`（4 个公钥：`524d27bb / 58199dcc / 616a9724 / 616adfeb`），之后 `apk update` 正常验签。

### 坑 B：ca-certificates 的 `.post-install` 没建 `/etc/ssl/cert.pem`

装完 curl 后 HTTPS 报 `curl: (77) error setting certificate file: /etc/ssl/cert.pem`。
`/etc/ssl/certs/ca-certificates.crt`（189475 B）存在，但 `cert.pem` 缺失。
修复：`ln -s certs/ca-certificates.crt $R/etc/ssl/cert.pem` → `http=200`。
（busybox 的 trigger 能正常执行，说明脚本机制本身没坏，是 ca-certificates 自己那条脚本的问题，待查。）

### 坑 C：被 `timeout` 杀掉的 apk 会留下锁，之后全部超时

现象：`apk fetch tzdata` → `ERROR: tzdata-2026b-r0: operation timed out`；`apk add zlib` 也报同样错误。
根因：`$R/lib/apk/db/lock` 残留（进程被杀，锁没清）。
修复：`rm -f $R/lib/apk/db/lock` → 立刻恢复（tzdata 195824 B 下载成功）。
**注意**：这个坑会伪装成"网络问题"或"包太大"，先看 lock。

### 坑 D（根本性）：硬链接被 SELinux 拒绝 → `tzdata` 装不上

```
ERROR: tzdata-2026b-r0: failed to rename usr/share/zoneinfo/US/.apk.<hash> to usr/share/zoneinfo/US/Alaska
```

- `proot -v 9` 抓到 apk 解包用 `linkat(dirfd, tmp, dirfd, final, 0)`。
- **宿主 toybox tar 直接解包同一个 `.apk` 也失败**：`tar: can't link 'usr/share/zoneinfo/Africa/Accra' -> 'usr/share/zoneinfo/Africa/Abidjan': Permission denied`。
- → 这是 **SELinux `app_data_file` 禁硬链接**（即 D-2），与 shim/proot 无关。
- proot `-0 -l`（link2symlink）**仍失败**（G-3 再次确认：`-l` 不是万能补丁）。
- 同理 `apk add gcc musl-dev` 在 `usr/bin/gcc` 等已存在符号链接时 → `Failed to create …: Permission denied`。
- 可行的绕过（未实施，留作方案）：宿主 `tar -xzf --hard-dereference` 手动解包（把硬链接当副本），或给 shim 加**显式开关**的 linkat 降级（默认关，且必须打日志，不许静默成功）。

---

## 2. 自举：gcc -O2 编译 + 运行 ✅

`$R/usr/bin/aarch64-alpine-linux-musl-gcc` 本来就在（1709224 B，2025-02-25 装），只是 `gcc` / `cc` 这两个别名悬空。

```
$ ./shim_sa8 --root $R usr/bin/aarch64-alpine-linux-musl-gcc --version
aarch64-alpine-linux-musl-gcc (Alpine 13.2.1_git20240309) 13.2.1 20240309

$ ./shim_sa8 --root $R bin/sh -c 'export PATH=/usr/bin:/bin
  aarch64-alpine-linux-musl-gcc -O2 /tmp/h.c -o /tmp/h && /tmp/h'
compile rc=0
GCC-SELFHOST-OK
```

**这就是"假根能自养"**：rootfs 内的 gcc 能编译出动态 musl 程序，编译产物在同一个 shim 环境下直接可跑。

---

## 3. fake-root 决策：不静默假装

### 实测：proot `-0` 的伪造边界

| 在 proot `-0` 下 | rc | 宿主真实落地 |
|---|---|---|
| `id -u` | `0` | 10327 |
| `chown 0:0 f` | **0** | 仍 `10327:10327` ← 说谎 |
| `chmod 700 f` | 0 | 真 700 ✅ |
| `mknod n1 c 1 3` | **0** | **文件不存在** ← 更危险 |

### 原则

> **可以伪装"身份查询"，不能伪装"特权操作的结果"。**

- 伪装 `getuid/geteuid/getgid/getegid` → 安全（安装脚本的 uid 检查能过）。
- 伪装 `chown/mknod/mount/setuid` 的返回值 → 禁止（程序会走到错误分支，静默失败）。

### 落地方案

1. **默认：如实**。shim 下 `id -u` = 10327，`chown`/`mknod` 明确 `EPERM`。程序该报错就报错。
2. **按需：proot `-0`**，但必须显式：参数名写明是假的、启动横幅打印 `fake-root: uid 0 (real 10327), chown/mknod/mount NOT real`、文档点名哪些是假的。
3. **可选增强（未实现，约 30 行）**：给 shim 加 `SHIM_FAKE_ROOT=1`，只把 `getuid(174)/geteuid(175)/getgid(176)/getegid(177)` 在 handler 里写回 0，其余全真实。好处：拿到安装脚本 uid 检查的通行证，又不会出现 `mknod` 假成功。

---

## 4. 结论与待办

- **Alpine 用户态在假根里已完整可用**：apk 索引/下载/依赖解析/多包安装/HTTPS/gcc 自举全通。
- **唯一系统性缺口是硬链接**（SELinux 策略），影响面 = 用硬链接去重的包（tzdata 最典型）。
- 待办：
  1. 查 ca-certificates `.post-install` 为何没建 `cert.pem`（可能脚本里 `chown`/`install` 失败）。
  2. 决定硬链接方案：`tar --hard-dereference` 手动解包 vs shim 显式 linkat 降级。
  3. `apk add gcc musl-dev` 需先清理已存在的 `usr/bin/gcc*` 悬空符号链接再装。
  4. 实现 `SHIM_FAKE_ROOT`（若采用）。

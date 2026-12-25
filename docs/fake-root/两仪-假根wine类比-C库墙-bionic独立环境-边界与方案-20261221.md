# 假根（shim 假 Linux 根）—— wine 类比 · C 库墙 · bionic 独立环境 · 边界与方案

日期：2026-12-21 · 环境：Android 13 (API33) / kernel 5.10 / untrusted_app uid 10327
关联文档：`pi-住进musl-路线判断-20261220.md` · `两仪-seccomp实测-20261220.md` · `两仪-musl工具链patch与路径-讨论纪要-20261206.md`
本轮实测：`loader_shim_aarch64`（shim）+ `$R`（假根）+ 宿主 bionic node + 99/293/96 syscall 判定桩

---

## 一、一句话定位

**假根 = wine 的思路（假根 + 路径翻译 + 身份伪造），但宿主从"宽松 Linux"换成"Android untrusted_app 的 seccomp + SELinux 双重墙"。**

- wine 骗的是"Windows 用户态"，假根骗的是"Linux（musl）用户态"。
- wine 只需骗用户态；假根还要先骗内核（seccomp）再骗 Android（SELinux exec 例外）。
- 所以假根比 wine 难一档：敌人从 1 个（API 翻译）变成 3 个（seccomp + SELinux + ABI 物理边界）。

| | wine | 假根 |
|---|---|---|
| 跑什么 | Windows 程序 on Linux | Linux(musl) 程序 on Android untrusted_app |
| 中间层 | Win API → Linux syscall | guest 路径/身份 → 宿主 syscall（shim 逐条翻译） |
| 假根 | `~/.wine/drive_c` | `$R`（Alpine musl rootfs） |
| 身份伪造 | guest 以为在 `C:\Users\...` | guest 以为在 `/usr/bin/node` |
| 多出的敌人 | 无 | seccomp（99/293 等）+ SELinux exec 例外 + ABI 边界 |

---

## 二、三条 C 库的生死：不是"glibc 不行"，是"启动脚法踩没踩 99/293"

### 2.1 实测：99/293/96 在 untrusted_app 上的 seccomp 动作

用 `t/mkelf16.js` 生成 syscall 判定桩（宿主 node 生成 aarch64 静态 ELF，走 shim 进假根跑）：

| syscall | 号 | seccomp 动作 | 说明 |
|---|---|---|---|
| `set_tid_address` | 96 | **放行** | 桩 exit=0 |
| `set_robust_list` | 99 | **拦**（SIGSYS） | glibc 启动必调 |
| `rseq` | 293 | **拦**（SIGSYS） | glibc≥2.35 启动必调 |

### 2.2 三个 C 库对照

| C 库 | 启动时调的线程清理机制 | 踩 99/293 吗 | 这台机器 |
|---|---|---|---|
| bionic（宿主 node） | `__set_tid_address`（96） | 不踩 | 活 |
| musl（假根） | `set_tid_address`（96）；robust mutex 自实现，不用内核 99 | 不踩 | 活 |
| glibc（标准） | `set_robust_list`（99）+ `rseq`（293） | **踩两颗** | 死（SIGSYS，main 前） |

**结论**：
- 墙是同一堵（seccomp 拦 99/293），但 bionic/musl 的"启动脚法"绕开了墙，glibc 正撞在墙上。
- **"glibc 进不来"的准确说法**：shim 的 PT_INTERP 机制能把 glibc 的 `ld-linux` 装进内存（"能进来"），但 glibc `__libc_start_main` 一上来发 99/293 就 SIGSYS（"活不了"）。**"能装进来" ≠ "能跑"。**
- **不是"只有 glibc 这样"**：判据是"发不发 99/293"，不是"是不是 glibc"。uClibc、`--disable-rseq` 的阉割版 glibc 都不发，都能活。

### 2.3 三条绕法（不拆墙）

| 路 | 适用 | 代价 |
|---|---|---|
| **路 1（默认）**：用 musl/Alpine 等价物 | 90% 场景，`apk add` 直接装 | 零 |
| **路 2**：NDK 重编成 bionic/musl | 只有 glibc 版的开源工具 | 中 |
| **路 3**：阉割版 glibc（`--disable-rseq`+关 robust） | 闭源、必须 glibc | 高（多线程隐患） |
| 兜底：shim 假返回 99/293 | 单线程、不想重编 | 不稳（robust mutex 实际没注册） |

---

## 三、"能跑 bionic 又有独立环境身份"—— bionic 独立沙箱

### 3.1 你要的本质

不是"bionic 在宿主裸跑"（那跟宿主无区别，不是沙箱），而是：
**跑 bionic 二进制（宿主 linker 直接 exec、天生合法），但身份/文件系统跟宿主隔开 = 真沙箱。**

### 3.2 三条隔离维度与现状

| 隔离维度 | 宿主 bionic 直跑（现状） | 真沙箱要什么 |
|---|---|---|
| 文件系统 | 直接见宿主全部 `/data`、179 行 mounts | 只见一个假根 |
| 身份（uid/gid） | `uid=10327`（宿主 app） | 独立 guest uid（或假 root） |
| 网络 | 宿主网络栈 | 独立 netns（可选） |

### 3.3 实测：换身份/换根的两个 syscall 全被 seccomp 拦

宿主 bionic node 直接调：
```
setuid(0) → "Bad system call"   （SIGSYS，seccomp 拦，连 EPERM 都不是）
```
`setuid`/`setgid`/`chroot` 三个"换身份/换根"syscall，**untrusted_app 身份下全被 seccomp 拦、且无对应 capability**。

**所以"独立身份"这半句在纯 untrusted_app 身份下物理做不到。**

### 3.4 三条能落地的路（按真沙箱程度排）

| 路 | 做法 | 能拿到的隔离 | 门槛 |
|---|---|---|---|
| **A. bionic 假根（文件隔离）** | NDK 编 bionic 工具 + 一个 bionic rootfs 目录 + 路径翻译层（同 musl shim 同构，换根到 bionic rootfs） | 文件 ✅ / 身份 ❌ / 网络 ❌ | 中，不需 root、重启不蒸发 |
| **B. root 下真沙箱** | 趁 su：`unshare --user --map-root-user --mount` + `pivot_root`，ns 内 uid=0 | 文件 ✅ / 身份 ✅ / 网络 ✅ | 要 root，重启没了 |
| **C. 独立 Android 实例** | 真·另一台设备/虚拟机/全套命名空间 | 全 ✅ | 重，非进程内可搭 |

**推荐 A**：bionic 假根 = musl 假根的镜像，NDK 编、宿主 linker 跑、免 exec 例外、免 149MB、不需 root、重启不蒸发，最划算。它给的是"bionic + 独立文件系统"（身份仍宿主），比"跟宿主完全一样"强。

---

## 四、假根现在的边界（实测，非记忆）

### 4.1 完善（能住人）

```
✅ exec + spawn          子进程全通（node spawnSync busybox 实测）
✅ fs 读写               /tmp /etc /bin 翻译正确（/tmp → $R/tmp 实测 marker 命中）
✅ 网络 http/https       TLS 通（NODE_EXTRA_CA_CERTS 指 /etc/ssl/certs 后 registry 200）
✅ 线程 worker_threads   通
✅ ESM / require / npm   装包路径走通
✅ /proc/self/{exe,maps,cmdline}   已伪造（exe 返回 85931 字节 guest node ELF，maps 0x10000000 起）
```

### 4.2 真洞（按代价排）

| 洞 | 代价 | 说明 |
|---|---|---|
| `/proc/self/status` 的 `Name:` 字段 | **极小**（几行 C） | maps/exe/cmdline 都伪造了，漏了 status 的 Name 行（显示 `loader_shim_aar...`） |
| npm cacache 的 mkdtemp | **小** | npm"先 mkdtemp 再 rename"跟 shim 目录语义撞，反复 ENOENT/EEXIST；非 shim 洞，是 npm 行为。修：`$R/.npm` 预建完整子树或固定 `npm_config_cache` |
| exec 例外不持久 | **中**（重打包） | `ksud sepolicy patch` 是 live 的，重启蒸发。根治 = targetSdk=28 自持 |
| glibc 进不来 | **大**（做不了） | 99/293 物理墙，只认 musl/bionic/阉割 glibc |

### 4.3 当前 `$R` 环境全貌（实测）

| 组件 | 来源 | 版本 | 备注 |
|---|---|---|---|
| `bin/busybox` | Alpine 3.20 | 1.36.1-r18 | musl 静态 |
| `bin/dash`/`sed` | Alpine | 0.5.12 / GNU 9.0 | musl |
| `bin/py`→python3.13 | CPython standalone | 3.13.18 | musl 静态 |
| `usr/bin/node` | Alpine community | v20.15.1 | musl 动态，需 shim |
| `usr/lib/node_modules/npm` | Alpine | 10.9.1 | 跟 node 走 |
| `lib/{ld-musl,libc.musl,libssl3,libcrypto3,libz}` | Alpine | — | node/npm 依赖 |
| `etc/{passwd,hosts,ssl/certs}` | 我造 | — | 假根内容 |
| `bin/toybox`（已清） | 宿主 bionic | — | **bionic 混入，已删** |

**注意**：宿主 bionic node v26（`files/runtime/bin/node`，系统 linker 直跑）与 `$R` musl node v20 是**两个世界**，不混用。

---

## 五、性能：shim 几乎无损耗（实测）

| 测试 | shim node（musl v20） | 宿主 node（bionic v26） | 结论 |
|---|---|---|---|
| 纯计算循环 1e7 | 222 ms | 292 ms | shim 反而更快（node 版本差） |
| fs 密集 100 次小文件读写 | 130 ms | 270 ms | shim 更快 |

**shim 只对被拦的 syscall 付"翻译"钱，计算/普通 syscall 直通，整体不慢。** 之前"卡住"是 npm cacache 的 mkdtemp bug，不是 shim 慢。

---

## 六、路线建议（优先级）

1. **先定 exec 例外自持**（targetSdk=28 重打包）——这是"长期不塌"的根，musl 档的钥匙变成自己的。
2. **搭 bionic 假根（路 A）**——NDK 编最小 bionic 工具 + bionic rootfs + 路径翻译层，免 root/免 exec 例外/免 149MB，给"bionic + 独立文件系统"。
3. **堵两个"极小"洞**——status 的 `Name:` + npm cacache 路径，一个下午，假根彻底干净。
4. **glibc 检测 + 自动建议**——shim 认 C 库（链 `libc.so.6`?→glibc），glibc 直接报"启动必死，给 musl/NDK 替代"，把边界固化。

glibc 那堵墙不拆（拆 = 给 untrusted_app 拆系统一道安全边界，不可自持、不可控，代价远超"多编个 musl 版"）。

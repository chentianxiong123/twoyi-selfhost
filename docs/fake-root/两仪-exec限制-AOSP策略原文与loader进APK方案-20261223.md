# exec 限制的真实范围：AOSP 策略原文 + "loader 进 APK" 方案

> 日期：2026-12-23
> 起因：确认"把 loader 打进 APK、由 `System.loadLibrary` 直接启动"之后，是不是就不再受 exec 限制。
> 结论：**是**。被 targetSdk 掐掉的只有 `execve` 和 `mprotect-to-exec`，`mmap(PROT_EXEC)` 对所有 untrusted app 都是允许的。
> 证据来源：AOSP `platform/system/sepolicy` 官方 git（`android13-release` / `android14-release` / `main` 三个分支都一致）。

---

## 一、AOSP 策略原文

### 1.1 所有 untrusted app 都有 `execute`（不分 targetSdk）

`private/untrusted_app_all.te`（android13-release / android14-release / main 三个分支同一条）：

```
# Some apps ship with shared libraries and binaries that they write out
# to their sandbox directory and then execute.
allow untrusted_app_all privapp_data_file:file { r_file_perms execute };
allow untrusted_app_all app_data_file:file     { r_file_perms execute };
auditallow untrusted_app_all app_data_file:file execute;
```

`untrusted_app_all` 是**基类属性**，`untrusted_app` / `untrusted_app_25/27/29/30/32` 全部继承它。
⇒ **`mmap(PROT_EXEC)` 一个 `$R/bin/xxx` 文件，在任何 targetSdk 下都合法。**

### 1.2 只有 targetSdk 26–28 多两条

`private/untrusted_app_27.te`：

```
allow untrusted_app_27 { apk_data_file app_data_file asec_public_file }:file execmod;
allow untrusted_app_27 app_data_file:file execute_no_trans;
auditallow untrusted_app_27 app_data_file:file { execute execute_no_trans };
```

`private/untrusted_app_29.te`（targetSdk = 29）：

```
$ grep -c app_data_file untrusted_app_29.te
0
```

**一条都没有。**

### 1.3 APK 内的 .so 永远可执行

`public/global_macros`：

```
define(`x_file_perms', `{ getattr execute execute_no_trans map }')
```

`private/app.te`：

```
allow appdomain apk_data_file:file { getattr open read ioctl lock map x_file_perms };
```

⇒ `apk_data_file` 有 **`execute` + `execute_no_trans` + `map`**，任何 targetSdk 都能 `System.loadLibrary`（也都能 execve APK 里的文件）。

---

## 二、权限矩阵（决定性表格）

| 动作 | 需要的 SELinux 权限 | targetSdk 28<br>(`untrusted_app_27`) | targetSdk 35<br>(`untrusted_app_29/30`) |
|---|---|---|---|
| `System.loadLibrary("loader")`（APK 内） | `apk_data_file: execute` | ✅ | ✅ |
| `mmap($R/bin/x, PROT_EXEC)` | `app_data_file: execute` | ✅ | ✅ |
| `mmap($R/bin/x, PROT_READ)` → `mprotect(PROT_EXEC)` | `app_data_file: execmod` | ✅ | ❌ |
| `execve($R/bin/x)` | `app_data_file: execute_no_trans` | ✅ | ❌ |

**被 targetSdk 掐掉的只有最后两行。** 第三行的 `execmod` 缺失是一条容易踩的暗坑：**不能"先映射只读、再改权限"**。

### 2.1 seccomp 与 SELinux 是两套东西

上表的差异**全部来自 SELinux**。seccomp 黑名单（`set_robust_list(99)`、`rseq(293)`、`setuid/setgid/setresuid`、`chroot(51)`、`mount(40)`、`accept(202)`、`io_uring_setup(425)`）**与 targetSdk 完全无关**，任何方案都躲不开，只能由 shim 抓 `SIGSYS`。

---

## 三、对架构的结论

### 3.1 原方案（exec 链）

```
launcher(APK) --execve--> $R/bin/loader_shim_aarch64 --execve--> $R/bin/sh
                              ↑                          ↑
                        需要 execute_no_trans      需要 execute_no_trans
                        （targetSdk 28 或 KSU 补丁）    （同上）
```

失败面 = **每一个 musl 程序**。

### 3.2 新方案（loader 进 APK，全程不 execve）

```
launcher(APK) --System.loadLibrary--> libloader.so（apk_data_file，永远可执行）
                                        |
                                        | mmap($R/bin/sh, PROT_EXEC)   ← app_data_file: execute，任何 targetSdk 都行
                                        | 构造 auxv / TLS / stack，跳 _start
                                        v
                                      guest 代码在进程内跑起来
```

失败面 = **只有 libloader.so 自己**（而它在 APK 里，永远能加载）。

**收益三连：**
1. 不依赖 KSU sepolicy 补丁（不会运行时失效）；
2. 不依赖 targetSdk 28（targetSdk 可回 35，图形新特性全开，Play 政策合规）；
3. 启动链只剩一次 `dlopen`，而不是"每次 exec 都赌一次"。

### 3.3 这正好解释了两仪 / 光速为什么敢用 35/36

| 产品 | targetSdk | 机制 |
|---|---|---|
| 两仪 TwoYi | 36 | `libloader.so`(9.4MB) + `libtwoyi.so`(143KB)，`assets/rootfs.tar.zst` 975MB；`last_kmsg.txt` 无任何内核启动日志 |
| 光速虚拟机 | 35 | `libuserkernel64.so`(8.8MB) + `libloader.so` + `libtranslator.so`，客户端 Android 7.1.2 |

两者**从不 execve**，所以 targetSdk 可以跟着 Google Play 走。这不是巧合，是唯一可行解。

---

## 四、实现约束（从权限表直接推出来的）

1. **必须 mmap 时就带 `PROT_EXEC`**。`execmod` 没给，`mprotect(PROT_EXEC)` 会 EACCES。不能"先只读映射、解析完再提权"。
2. **不能 execve，任何情况都不行**。要替换掉的 execve 调用点：
   - shell 执行脚本（shebang）→ 进程内解释；
   - `posix_spawn` / `vfork` → `fork` + 进程内 load；
   - npm 的 `bin/` shim、gcc 驱动（`cc1`/`as`/`ld` 三次 exec）→ 进程内 load；
   - `su -c`、`make`、`git` 的 hook → 同上。
3. **静态 ET_EXEC 要自己加载**。`fork` 后地址空间是干净的，但基址（0x400000）、`auxv`、TLS 都得自己铺。这是**工作量**，不是权限问题。
4. **动态 ELF** 更简单也更难：需要自己实现 `ld.so`（`PT_DYNAMIC` 解析、符号解析、`R_AARCH64_*` 重定位、`DT_NEEDED` 递归），但一旦做出来，`execve` 就彻底不需要了。
5. **`fork` 是允许的**（`clone(220)` 不在黑名单），所以"每个 guest 进程一个真实子进程"的模型成立 —— 只要子进程**不 exec**。

---

## 五、还剩下的墙（与 targetSdk 无关，躲不掉）

| 限制 | 现状 | 可修性 |
|---|---|---|
| seccomp 黑名单 | `set_robust_list` `rseq` `setuid/setgid/setresuid` `chroot` `mount` `accept` `io_uring` `futex(op)` | B（shim 模拟，`set_robust_list` 只需 3 行） |
| 跨 app 私有数据 | Termux / 两仪 的 `/data/data/*` 读不到 | C（只能用 `/proc/1/root` 只读偷看） |
| 身份隔离 | `setresuid` 恒 EPERM，永远 10327 | **D（物理不可能）** |
| `/dev` `/proc` `/sys` | passthrough 到宿主；kgsl / dri / input 关着 | B（`$R/dev-virt/` 假设备 + mmap 桥） |
| 真 GPU | `/dev/fb0` 不存在，`/dev/kgsl-3d0` 被拒 | C（只能 llvmpipe） |
| 真音频 | 同上层 | C |

---

## 六、待做的判定实验

把上面的"读源码推断"变成"本机实测"：

```
1. 写 t/loader-test.c：
   - 静态编译一个 hello（ET_EXEC）
   - loader 侧：open + mmap(PROT_READ|PROT_EXEC) + 构造 auxv + 跳 e_entry
2. 把 loader 编成 .so，塞进 APK，用 System.loadLibrary 启动
3. 撤掉 /data/adb/post-fs-data.d/99-exec.sh，重启
4. 跑 loader → 期望打印 hello
```

- 成功 ⇒ targetSdk 28 与 KSU 补丁**都可以删掉**，架构定稿为 3.2。
- 失败 ⇒ 看 avc 日志是 `execute` 还是 `execmod` 被拒，再决定退路（保留 targetSdk 28）。

---

## 七、一句话

> **execve 是唯一被 targetSdk 掐掉的开关，而 `mmap(PROT_EXEC)` 从来没人拦。**
> 把 loader 打进 APK、让它自己 map、自己跳，targetSdk 28 和 KSU 补丁就都成了历史包袱 —— 这也是两仪（36）和光速（35）敢跟着 Google Play 走的全部原因。

# Enforcing 下的预测：mmap/jump 能活，execveat 会死

> 2026-12-23 · 来源：AOSP `platform/system/sepolicy` 官方 git 原文（`android13-release` / `android14-release` / `main` 三分支一致）
> 用途：给 `twoyi-selfhost` 的 M3/M4 补一个 **Enforcing 预判**，避免用一轮实验去发现一个可以从策略原文推出来的结论。
> 等级：**推断（有源码依据，未在本机 Enforcing 实测）**。本机当前 SELinux 状态 = Enforcing + KSU 补丁在位，未做对照实验。

---

## 0. 一句话

**M3 的「进程内 mmap + 跳 guest linker」在 Enforcing 下预计照样通；
M4 的「`execveat(fd,"",AT_EMPTY_PATH)` 二次交接」在 Enforcing 下预计 EACCES。**

原因是 AOSP 只掐掉了 `execve` 需要的那个权限位，没掐 `mmap(PROT_EXEC)`。

---

## 1. 策略原文（三分支逐字一致）

### 1.1 所有 untrusted app 都有 `execute`

`private/untrusted_app_all.te`（`untrusted_app_all` 是基类属性，`untrusted_app_25/27/29/30/32` 全部继承）：

```
# Some apps ship with shared libraries and binaries that they write out
# to their sandbox directory and then execute.
allow untrusted_app_all privapp_data_file:file { r_file_perms execute };
allow untrusted_app_all app_data_file:file     { r_file_perms execute };
auditallow untrusted_app_all app_data_file:file execute;
```

⇒ **`mmap($R/xxx, PROT_EXEC)` 在任何 targetSdk 下都合法。**

### 1.2 只有 targetSdk 26–28 多两条

`private/untrusted_app_27.te`：

```
allow untrusted_app_27 { apk_data_file app_data_file asec_public_file }:file execmod;
allow untrusted_app_27 app_data_file:file execute_no_trans;
auditallow untrusted_app_27 app_data_file:file { execute execute_no_trans };
```

`private/untrusted_app_29.te` 里 `app_data_file` 出现 **0 次**（`grep -c` 实测）。

### 1.3 APK 内的 .so 永远可执行

`public/global_macros`：`define(\`x_file_perms', \`{ getattr execute execute_no_trans map }')`
`private/app.te`：`allow appdomain apk_data_file:file { getattr open read ioctl lock map x_file_perms };`

⇒ loader 以 `.so` 打进 APK、由 `System.loadLibrary` 启动，**任何 targetSdk 都成立**。

---

## 2. 权限矩阵

| 动作 | 需要 | targetSdk 28<br>`untrusted_app_27` | targetSdk 35<br>`untrusted_app_29/30` |
|---|---|---|---|
| `System.loadLibrary`（APK 内） | `apk_data_file: execute` | ✅ | ✅ |
| `mmap(app_data_file, PROT_EXEC)` | `app_data_file: execute` | ✅ | ✅ |
| `mmap(PROT_READ)` → `mprotect(PROT_EXEC)` | `app_data_file: execmod` | ✅ | ❌ |
| `execve` / `execveat(AT_EMPTY_PATH)` | `app_data_file: execute_no_trans` | ✅ | ❌ |

---

## 3. 对 M3 / M4 的具体预测

### M3（进程内 handoff，`shim_run_root()` → `jump_to()`）

- 只用到 `mmap(PT_LOAD, PROT_READ|PROT_EXEC)` + 跳 `br entry`。
- **预测：Enforcing 下 PASS，行为与 Permissive 一致。**
- 风险点（不是权限，是语义）：guest linker 若对**文件映射**做 `mprotect(PROT_EXEC)`（先 `PROT_READ` 后提权），会撞 `execmod` → EACCES。
  bionic linker 常规路径是**映射时就带 p_flags 的 X**（`ElfReader::LoadSegment` 直接 `mmap(prot)`），RELRO 只做**降权**（`mprotect(PROT_READ)`），所以预计不触发。
  但这条要用 `strace -f -e trace=mmap,mprotect` 在 Enforcing 下确认一次（若出现 `mprotect(...PROT_EXEC)` 且 EACCES，就是撞上了）。

### M4（`execveat(fd, "", argv, envp, AT_EMPTY_PATH)` 二次交接）

- `execveat` 的权限检查点与 `execve` 相同，查的是**被执行的文件的 `execute_no_trans`**，与走哪个 syscall 无关。
- **预测：Enforcing 下 `execveat` 返回 `EACCES`**（avc: `denied { execute_no_trans } for ... scontext=u:r:untrusted_app_29:s0 tcontext=u:object_r:app_data_file:s0`）。
- Permissive 下通过 ≠ 产品可用。M4 若要在 Enforcing 上活，必须换成：
  - **进程内 load**（fork 子进程 → 子进程自己 mmap 下一个 ELF → 跳），即 M3 的做法复用到每个新进程；或
  - 把被执行的 ELF 放进 **APK**（`apk_data_file` 有 `execute_no_trans`）——只能用于固定小工具，不能用于 guest rootfs。

### 附带预测：`openat`/`readlinkat`/`newfstatat`/`faccessat` TRAP

与 targetSdk 无关，只要路径翻译对、不出现 `..`，Enforcing 下同样成立（SELinux 只看最终解析到的目标，shim 已经把目标改成 guest root 下的真实路径，而 `app_data_file` 的 `read/write/create` 权限所有 app 都有）。

---

## 4. 两个必须核对的偏差源

1. **本机不是 AOSP**。实测我们进程的域是 `u:r:untrusted_app:s0:c71,c257,c512,c768`（**没有版本后缀**），说明 MIUI 的 `seapp_contexts` 把各 targetSdk 都映射到通用 `untrusted_app`。若某 ROM 真这么做，则"targetSdk 28 有 execute、29 没有"这条差异**在本机可能根本不存在**（但实测我们在无补丁时 exec 失败，说明差异以别的形式存在）。
   ⇒ 落地前必须抓一次 `avc` 日志确认被拒的**具体权限名**（`execute` 还是 `execute_no_trans`）。
2. **KSU 补丁会掩盖差异**。本机当前有 `ksud sepolicy patch "allow untrusted_app app_data_file file execute"` + `execute_no_trans`，两条都在。任何在补丁在位时做的 Enforcing 实验都**无法证伪**上述预测，必须先撤补丁。

---

## 5. 最小验证方案（一轮，10 分钟）

```sh
# 1. 撤补丁（不重启则立即生效，但会随时失效；要干净就重启）
rm /data/adb/post-fs-data.d/99-exec.sh && reboot

# 2. 跑 M3 APK（guest /system/bin/true）
am start -n com.twoyi.sandboxprobe/.MainActivity
cat /data/data/com.twoyi.sandboxprobe/files/shim_probe_report.txt   # 期望 SUMMARY PASS

# 3. 跑 M4 APK（execveat 二次交接）
cat /data/data/com.twoyi.sandboxprobe/files/exec_probe_report.txt   # 期望 EACCES

# 4. 取 avc
dmesg | grep -E "avc.*denied.*(execute|execmod)" | tail -5
```

判读：

| 现象 | 结论 |
|---|---|
| M3 PASS，无 avc | §3 预测成立，M3 可直接进 Enforcing 产品线 |
| M3 PASS，有 `mprotect` EACCES | guest linker 走了"先读后提权"，需在 shim 里把 `mprotect(PROT_EXEC)` 降级为"映射时已带 X" |
| M4 EACCES + avc `execute_no_trans` | §3 预测成立，M4 必须改成进程内 load |
| M3 也 EACCES + avc `execute` | 该 ROM 连 `execute` 都不给 → 只能靠"APK 内 loader + 目标也进 APK"或 KSU 补丁 |

---

## 6. 结论

- Enforcing 对 **M3 是零风险**（`execute` 全域常开），对 **M4 是确定性失败**（`execute_no_trans` 只给 ≤28）。
- 所以 M4 的正确形态从一开始就不该是 `execveat`，而是"**fork 后子进程自己 load 再跳**"——和 M3 同一套代码，只是多一层 fork。
- 顺带：`execmod` 缺失意味着**任何时候都不能把文件映射成只读再提权成可执行**，loader 必须 `mmap` 时就带 `PROT_EXEC`。这条写进 loader 的硬约束。

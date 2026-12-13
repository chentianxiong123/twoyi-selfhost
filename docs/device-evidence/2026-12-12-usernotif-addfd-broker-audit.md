# 只读审查：USER_NOTIF / ADDFD broker（seccomp 接口与并发）

日期：2026-12-12  
范围：只读审查，不修改共享主线代码。材料为
`device-evidence/path_trap_jni-usernotif-dirfd-ebadf.c`（下称 broker，行号均指该文件）与
`twoyi-selfhost/p0/guest_root.c`；内核依据为 android12-5.10 GKI 的 `kernel/seccomp.c`、`fs/file.c`、`include/uapi/linux/seccomp.h`。
设备实验只写 `/data/local/tmp`（root shell），未改系统分区。

分级：**【代码可证】**= 读 broker + 内核 UAPI 源码即可判定；**【需实验】**= 代码不足以下结论，给出最小验证（已执行的标注结果）；**【未知】**= 现有材料无法判定。

> 结论先行：broker 的 **RECV→ADDFD→SEND 顺序、ADDFD 字段、listener 传递、源 fd 关闭时机**都符合 UAPI；
> 已确认的 EBADF 归因是 **O_PATH 源 fd 被内核 `fget()` 以 `FMODE_PATH` 掩掉**，而非 id 过期、listener 关闭或映射失败。
> 同时发现若干**与本次 EBADF 无关**的健壮性缺陷（未应答通知导致 join 死锁、ADDFD 成功后改错导致 fd 泄漏、缺少 ID_VALID、32 位 arch 缺口）。

---

## 0. 判断总表

| # | 判断 | 分级 |
|---|---|---|
| J1 | RECV→（解析）→ADDFD→SEND 的调用顺序正确；SEND 先于 ADDFD 会被内核拒绝 | 代码可证 + 已实验 |
| J2 | ADDFD 字段（id/srcfd/newfd_flags，newfd=0、flags=0）与 5.10 UAPI 匹配 | 代码可证 |
| J3 | RECV 前清零 `struct seccomp_notif` 是必需的，broker 已做 | 代码可证 |
| J4 | `response` 的 id/val/error 语义正确，flags 留 0 | 代码可证 |
| J5 | listener fd 以值经 pipe 传递，同进程内成立；跨进程需 SCM_RIGHTS | 代码可证 |
| J6 | listener 只在 guest 返回后关闭，不会与 supervisor 的 ioctl 形成 use-after-close | 代码可证 |
| J7 | 源 fd 在 ADDFD 返回后立即 close 是安全的（内核另持引用并等安装完成） | 代码可证 + 已实验 |
| J8 | broker 在 ADDFD 前不会关闭/复用 source_fd | 代码可证 |
| J9 | `errno=9` 来自 ADDFD ioctl，而不是 fd-map 的 `-EBADF` 分支 | 代码可证 |
| J10 | ADDFD 的 EBADF 在内核里只有 `fget(srcfd)` 一个来源，且在 notif 查找之前 | 代码可证（内核源码） |
| J11 | 源 fd 是 O_PATH 时 `fget()` 必失败（FMODE_PATH） | 内核源码可证 + 已实验 |
| J12 | 过滤器线程继承正确：guest 在 install 之后创建，supervisor 线程未被过滤 | 代码可证 |
| J13 | recv/send 的 id 在 ADDFD 时是否仍有效，代码未校验 | 需实验（已测：有效） |
| J14 | 发生 EBADF 的那一次运行 id 是否有效 | 未知（当时未插桩） |
| J15 | 厂商内核是否与 android12-5.10 完全一致 | 未知（未反汇编 vmlinux；行为实验一致） |
| J16 | 通知未应答时（EPROTO/部分 RECV 失败）会 join 死锁 | 代码可证 |
| J17 | ADDFD 成功后置 `response.error=-EMFILE` 会向 guest 报错但 fd 已装入 | 代码可证 |
| J18 | 缺少 ID_VALID，取消竞态只能靠 ADDFD/SEND 的 ENOENT 兜底 | 代码可证 |
| J19 | USER_NOTIF 过滤器无 arch 校验，32 位 compat 下 nr 语义有歧义 | 代码可证（当前 APK 无 32 位组件） |
| J20 | 路径串用 `process_vm_readv` 逐字节拷贝，存在同进程其他线程改写路径的 TOCTOU 窗口 | 代码可证 |

---

## 1. 接口顺序与字段

### J1 顺序：RECV → 解析 → ADDFD → SEND（【代码可证】+【已实验】）

- `poll` L129–131 → `RECV` L135 → 读路径 L143–152 → 解析 L157–173 → `guest_root_open` L175 → `ADDFD` L186 → `SEND` L203。
- 内核依据（android12-5.10 `seccomp_notify_addfd`）：取到 notif 后要求 `state == SECCOMP_NOTIFY_SENT`，否则 `-EINPROGRESS`；而 `RECV` 正是把状态从 INIT 置为 SENT 的地方。`SEND` 把状态置为 REPLIED。因此 **ADDFD 必须夹在 RECV 与 SEND 之间**，broker 的顺序正确。
- 最小验证（已执行，见 §7）：在 `RECV` 之后先 `SEND` 再 `ADDFD`，得到 `ADDFD rc=-1 errno=115 (EINPROGRESS)`。
- 推论：本次 `errno=9` 不可能是"SEND 抢跑"导致；抢跑只会给 115/ENOENT。

### J2 ADDFD 字段（【代码可证】）

- broker L181–185：`id=request.id`、`srcfd=source_fd`、`newfd_flags=O_CLOEXEC`，`newfd=0`、`flags=0`。
- UAPI（`struct seccomp_notif_addfd`：u64 id、u32 flags、u32 srcfd、u32 newfd、u32 newfd_flags；sizeof=24）与内核校验：
  - `newfd_flags & ~O_CLOEXEC` → EINVAL：broker 只传 O_CLOEXEC，合规；
  - `flags & ~SECCOMP_ADDFD_FLAG_SETFD` → EINVAL：broker 传 0，合规；
  - `newfd && !(flags & SETFD)` → EINVAL：broker 传 0，合规。
- ioctl 命令编码的 size 为 24，等于内核 `SECCOMP_NOTIFY_ADDFD_SIZE_LATEST`，不会被 EINVAL 拒绝。
- 结论：字段错误可以被排除。若字段错，错误码会是 EINVAL/EFAULT，而不是 EBADF。

### J3 RECV 前清零（【代码可证】）

- android12-5.10 的 `seccomp_notify_recv()` 先 `check_zeroed_user(buf, sizeof(unotif))`，非零直接 `-EINVAL`。
- broker L133–134 `memset(&request, 0, sizeof(request))` 满足要求；这是"必须"而非可选。

### J4 response 字段（【代码可证】）

- L140–142 `memset` + `response.id = request.id`；成功时 L192 `response.val = target_fd`；失败时 `response.error = -errno`；`flags` 保持 0（不使用 CONTINUE）。
- 内核 `seccomp_notify_send()`：`flags` 只允许 CONTINUE，且 CONTINUE 时 error/val 必须为 0。broker 的用法合规。
- 注意：错误应答必须调用 SEND，否则目标线程一直阻塞；broker 在 ADDFD 失败分支确实继续走到 L203，正确。

---

## 2. listener FD 传递

### J5 以值传递（【代码可证】）

- L32 消息结构存 `int listener_fd`；worker 在 L93 写入，supervisor 在 L119 读出。
- 同一进程/线程组共享 `files_struct`，fd 编号在任意线程都指向同一 `struct file`，因此按值传递成立。
- 消息 24 字节 < `PIPE_BUF`，单次 `write` 原子，配对的 `read(sizeof(msg))` 能拿到完整结构。
- 边界：若将来 broker 移到独立进程，fd 编号无意义，必须改用 `SCM_RIGHTS`；这是设计约束，不是当前缺陷。

### J6 listener 生命周期（【代码可证】）

- worker 在 L101 `pthread_join(guest)` 之后才 L103 `close(listener)`；guest 返回的前提是它那笔通知已被 SEND（或进程死）。
- supervisor 对 listener 的最后一次使用是 L203 的 SEND；不存在"SEND 期间 worker 已 close"的窗口。
- 反证：若 listener 被提前关闭，L135 的 RECV 就会失败，错误阶会停在 `s=2/3`，而不是截图里的 `s=50`（L205 设置）。因此 listener 竞态可排除。

---

## 3. source FD 生命周期

### J7 ADDFD 后立刻 close 源 fd 是安全的（【代码可证】+【已实验】）

- 内核 `seccomp_notify_addfd()`：先 `fget(srcfd)` 取自己的引用，然后挂到 notif 的 addfd 队列并 `wait_for_completion`；目标线程侧 `seccomp_handle_addfd()` 调 `receive_fd_replace()` 装入目标 fd 表后才 `complete()`。
- 即 **ADDFD ioctl 返回时，注入已完成**，broker L188 再 `close(source_fd)` 不会影响注入结果。
- 最小验证（已执行，§7）：ADDFD 成功后先 close 源 fd、再 SEND；guest 拿到 fd=6，`fstat` 为 0100777/040777，`/proc/self/fd/6` 指向正确路径，普通文件还能读回内容。

### J8 ADDFD 前不会关闭/复用源 fd（【代码可证】）

- L175 打开 → L180 `fstat` → L181–185 填 addfd → L186 ioctl → L188 才 close。中间没有其他 close。
- `guest_root_open()` 只关闭自己的中间目录/父目录（guest_root.c L75/L95/L131），不关闭 `result`（L109 的最终 `openat` 返回值）。
- `target_fd` 不会等于 `source_fd`：ADDFD 的自动分配取"最低空闲 fd"，源 fd 正在使用中。
- 提醒：代码没有在 ADDFD 前做 `fcntl(F_GETFD)` 自检；"源 fd 仍有效"这一点严格说需要实验（见 J13 的插桩结果）。

---

## 4. 已知 EBADF 现象的分级归因

### J9 EBADF 来自 ADDFD，不是 fd-map（【代码可证】）

- 两个 `-EBADF` 出口的文案不同：
  - L166 fd-map 未命中：`notif_debug = "fd-map miss req=... fd=... path=..."`；
  - L189 ADDFD 失败：`notif_debug = "addfd src=%d req=%u errno=%d"`。
- 截图/旧报告是后者（`addfd src=104 req=1 errno=9`），且 `s=50` 对应 L205 的 `50+handled`。
- 因此：路径解析成功、request 已收到、应答流程已进入 ADDFD 失败分支。**"解析失败/映射缺失"可排除。**

### J10 EBADF 在内核里的唯一来源（【代码可证（内核源码）】）

android12-5.10 `seccomp_notify_addfd()` 的执行顺序是：

1. size/flag 校验；
2. `kaddfd.file = fget(addfd.srcfd); if (!kaddfd.file) return -EBADF;`
3. 加锁、`find_notification()`（不存在 → ENOENT）、状态检查（非 SENT → EINPROGRESS）。

也就是说：

- **EBADF 在 id 查找之前返回**，所以"id 过期/取消"不可能表现为 EBADF（那会是 ENOENT/EINPROGRESS）；
- addfd 路径中再没有其他 `-EBADF`；目标侧安装失败是 EMFILE（`get_unused_fd_flags`）。

推论：`errno=9` ⇒ `fget(srcfd)` 失败。

### J11 为什么 fget 会失败（【内核源码可证】+【已实验】）

`fs/file.c`：

```c
struct file *fget(unsigned int fd) { return __fget(fd, FMODE_PATH); }
/* __fget_files_rcu(): if ((file->f_mode & mask) == 0) file = NULL; */
```

O_PATH fd 的 `f_mode` 含 `FMODE_PATH`，命中掩码 → 视为不存在。broker L175 把 guest 的 `args[2]`（这里含 `O_PATH|O_DIRECTORY`）原样交给 `guest_root_open`，后者 L107–109 以其打开最终对象，因此拿到的是 O_PATH fd。

- 代码可证部分：**broker 不做任何 O_PATH 归一化**；ADDFD 的 srcfd 就是那个 O_PATH fd。
- 需要设备实验、且已执行的部分（A 交付 + 本次复核）：同代码路径下 `F_GETFD=0x1`、`fstat` 正常、`ID_VALID=0`，仅把 flags 换成 `O_RDONLY` 即成功；O_PATH 普通文件同样 EBADF。
- 因此 J9/J10/J11 合起来：**EBADF 的充分必要解释是"源 fd 为 O_PATH"，与目录、uid、SELinux、broker 映射无关。**

### J12 过滤器继承与 broker 自身（【代码可证】）

- L88 在 `notif_worker_main` 线程内 `SYS_seccomp(... NEW_LISTENER)`；L96 才 `pthread_create(guest)`。seccomp 过滤器按线程继承，**guest 继承过滤器，顺序正确**。
- supervisor 是 JNI 调用线程（MainActivity 主线程），由它在 L116 创建 worker；主线程从未安装过滤器，所以 L175 的 `guest_root_open` **不会 self-trap**。
- `runProbe` 的 RET_TRAP 过滤器也只在它自己的 worker 线程安装（L399/L459），不在主线程，二者互不影响。
- 脆弱点：如果将来在"持有 USER_NOTIF 过滤器的线程"上调用 broker，supervisor 自己的 `openat` 会被自己的过滤器拦下 → 自锁。当前调用路径安全，但这是隐性前置条件。

### J13/J14 id 有效性（【需实验】/【未知】）

- broker 完全没有 `SECCOMP_IOCTL_NOTIF_ID_VALID`。代码只能保证"ADDFD 用的 id 就是 RECV 拿到的 id"，不能保证"此刻仍有效"。
- 已执行的等价重跑（A 交付）记录 `id_valid=0`；本次用新诊断构建复测同样为 0。
- **但 2026-12-12 17:27 那张原始截图没有 ID_VALID 记录**，严格说那次运行 id 是否有效属于【未知】；不过即使无效，按 J10 也只会得到 ENOENT/EINPROGRESS，不会 EBADF。
- 最小验证办法：在 L186 前对 `request.id` 调一次 `SECCOMP_IOCTL_NOTIF_ID_VALID`，把返回值与 errno 记录进结果串。

### J15 厂商内核一致性（【未知】）

- 判断 EBADF→fget 是用 android12-5.10 源码推的；本机 vmlinux 未反汇编（kallsyms 地址被清零）。
- 行为实验（三种 flags 对照、O_PATH 文件/目录对照）与源码预测完全一致，可作为旁证，但不能宣称"厂商内核无任何私有改动"。

---

## 5. 取消竞态与其他并发问题

### J18 缺少 ID_VALID 的兜底行为（【代码可证】）

- 目标线程在 RECV 之后被执行 `SIGKILL`（整组）或通知被中断时，内核 `seccomp_do_user_notification()` 走 `interrupted`：移除通知、未处理的 addfd 得到 `-ESRCH`。
- 之后 broker 的 ADDFD 会因 `find_notification()` 失败得到 ENOENT；SEND 同样 ENOENT。broker 把二者都当普通错误（L203/L205），直接终止整轮探测。
- 影响：**误报为探测失败，而非"目标已取消"**；不会挂死（SEND 立即失败）。当前实现"能跑"，但错误分类不精确。
- 最小验证办法：用独立子进程做目标，RECV 后 `kill(SIGKILL)`，再 ADDFD/SEND，观察 ENOENT。

### J16 未应答通知 → join 死锁（【代码可证】，与 EBADF 无关）

- 若在已收到通知后、SEND 之前因非应答原因跳出循环，例如 `RECV` 返回错误、或 L137 `request.data.nr != SYS_openat` 置 EPROTO，broker 会 L210 `pthread_kill(worker, SIGUSR1)` 然后 L218 `pthread_join(worker)`。
- 但 guest 仍阻塞在那笔通知上；SIGUSR1 发给 worker（handler 在 L42 只置标志），不能唤醒 guest；listener 又要等 worker join 后才关闭（L103）。→ **supervisor 等 worker、worker 等 guest、guest 等 SEND，三角死锁**。
- 现有流程里 ADDFD 失败仍会 SEND（L203），所以本次现象不触发；但 EPROTO/RECV 异常会触发。
- 最小验证办法：临时把 L137 改成强制 `error=EPROTO; break;`（仅本地实验构建），观察是否卡在 join。**（这条是审查结论，不建议改主线。）**

---

## 6. 其他代码级发现（均已分级，非本次 EBADF 原因）

| 项 | 位置 | 说明 | 分级 |
|---|---|---|---|
| J17 ADDFD 成功后改错 | L194–199 | 目录表满（>32）时在 **ADDFD 已成功** 后设 `response.error=-EMFILE`：guest 收到 EMFILE，但 fd 已装入其 fd 表 → 泄漏，且与返回值矛盾 | 代码可证 |
| J19 无 arch 校验 | L72–82（USER_NOTIF 过滤器） vs L331–357（RET_TRAP 过滤器有 AUDIT_ARCH） | 32 位 compat 线程的 syscall nr 语义不同，nr==56 不等价于 arm64 openat；当前 APK 只有 arm64-v8a，未触发 | 代码可证（条件性） |
| J20 路径 TOCTOU | L143–152 | 逐字节 `process_vm_readv`，同进程其他线程可在拷贝期间改写字符串；建议一次性读入固定缓冲并校验 NUL 终止（现状已限长 PATH_MAX） | 代码可证 |
| 源 fd 预检缺失 | L175–186 | 未在 ADDFD 前记录 `F_GETFD`/确认非 O_PATH；本次 EBADF 只能靠内核 errno 暴露 | 代码可证 |
| `request.pid` 未用 | L135 之后 | 用 `getpid()` 读目标内存，只在"目标与 broker 同进程"时成立；跨进程 broker 必须用 `request.pid`（UAPI 给的是目标 tid） | 代码可证（设计约束） |
| `guest_root_open` 泄漏 | guest_root.c L63/L127–131 | 正常完成路径只 `close(current)`，`parents[]` 中祖先 fd 未关；每个多级路径泄漏 depth-1 个 fd | 代码可证（另一模块，A 已记录） |
| `O_CREAT` 不支持 | guest_root.c L53–55 | `guest_root_open` 直接 `ENOTSUP`，带 O_CREAT 的 guest openat 会失败 | 代码可证（范围限制） |
| 错误阶粒度 | L205/L222 | `s=50+handled` 只能定位到"第几笔应答失败"，不区分 RECV/ADDFD/SEND；`notif_debug` 也只在部分分支写 | 代码可证 |

---

## 7. 本次审查做的设备实验（最小、可复现）

工具：`2026-12-12-usernotif-addfd-api-order-test.c`（静态 aarch64，root shell，只写 `/data/local/tmp`）。与 broker 同构：worker 线程装 USER_NOTIF 过滤器 → 创建 guest 线程 → 主线程 RECV/ADDFD/SEND。

```sh
NDK=/usr/local/android-sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin
$NDK/aarch64-linux-android29-clang -O1 -static -std=c11 -o ctest api-order-test.c
adb -s 192.168.31.124:5555 push ctest /data/local/tmp/ctest
adb -s 192.168.31.124:5555 shell 'mkdir -p /data/local/tmp/groot/dir; printf "guest-root\n" > /data/local/tmp/groot/file; chmod -R 777 /data/local/tmp/groot'
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ctest life  /guest/file 0'
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ctest life  /guest/dir 65536'
adb -s 192.168.31.124:5555 shell '/data/local/tmp/ctest order /guest/file 0'
```

结果（原样）：

- `life` 普通文件（ADDFD 后、SEND 前关闭源 fd）：
  `ADDFD rc=6 errno=0` → `close(src)` → `SEND rc=0` → `guest rc=0 fd=6 mode=0100777 link=/data/local/tmp/groot/file data=guest-root`
  ⇒ J7 成立：源 fd 关闭不影响注入。
- `life` 目录 `O_RDONLY|O_DIRECTORY`：`ADDFD rc=6`，guest `fd=6 mode=040777`，`read` 返回 -EISDIR（预期）。
- `order`（RECV 后先 SEND 再 ADDFD）：`EARLY SEND rc=0`，`ADDFD rc=-1 errno=115 (EINPROGRESS)`
  ⇒ J1 成立：broker 的"ADDFD 先于 SEND"是硬约束，当前顺序正确。

设备：Android 13/API 33，arm64-v8a，kernel 5.10.149-android12-9，SELinux Permissive（本次为 root shell，故与 App 的 untrusted_app 域不同；A 交付中已在 uid 10450 下复核过同样结论）。

---

## 8. 对已知 EBADF 的归因（按任务要求分级）

**可由现有代码确认：**

1. broker 把 guest 的 `O_PATH|O_DIRECTORY` 原样传给 `guest_root_open`（L175 + guest_root.c L107–109），不存在任何归一化；
2. ADDFD 的 srcfd 就是该 `openat` 的返回值，且 ADDFD 前没有 close（L175→L186→L188）；
3. `errno=9` 确实来自 ADDFD ioctl（L186–189 的文案与 `s=50` 阶），不是 fd-map 分支；
4. ADDFD 字段/顺序/listener/id 传递均合规，错误码不可能是 EINVAL/ENOENT/EINPROGRESS 的误报；
5. 内核 addfd 的 EBADF 只有 `fget(srcfd)` 一处，且发生在 id 有效性检查之前（android12-5.10 源码）；
6. `fget()` 以 `FMODE_PATH` 过滤 O_PATH（`fs/file.c`），所以"源 fd 是 O_PATH"是唯一自洽解释。

**需要设备实验（部分已完成，均有记录）：**

- 源 fd 在 ADDFD 时仍有效：A 交付 `F_GETFD=0x1`、`fstat ok`（baseline 代码本身不打这两个值）；
- 该通知的 id 有效：A 交付 `ID_VALID=0`；
- O_PATH 是触发条件：A 交付三变体 + O_PATH 文件/目录对照；
- 源 fd 关闭时机：本次 `life` 实验；
- SEND/ADDFD 顺序约束：本次 `order` 实验（EINPROGRESS=115）。

**仍未知：**

- 17:27 原始那一次运行没有 ID_VALID 记录（等价重跑是 0，但不能反推那一次）；
- 厂商 vmlinux 是否与 GKI 逐行一致（行为一致，未反汇编）；
- 目标进程内是否有其他线程异常操作 fd 表（无证据，也无法从当前材料排除到 100%）；
- 取消竞态下本机 addfd/send 的具体 errno 组合（源码预测 ENOENT，未实测）。

---

## 9. 产物

| 文件 | 说明 |
|---|---|
| `2026-12-12-usernotif-addfd-broker-audit.md` | 本审查 |
| `2026-12-12-usernotif-addfd-api-order-test.c` | §7 的最小验证工具源码 |
| `2026-12-12-usernotif-addfd-ebadf-report.md` | 相邻的 A 交付（根因实验与修复），本审查引用其数据 |

---

## 10. 追加判断（2026-12-13）：ADDFD 对符号链接的语义缺口

**J21【已证】USER_NOTIF/ADDFD 不能忠实服务 linker 的 `O_PATH|O_NOFOLLOW` 符号链接第一跳。**

- Android 13 linker trace 的第一跳是 `openat(dirfd,"true",O_PATH|O_NOFOLLOW)` → `fstat` → `readlinkat(fd,"")="toybox"`（`path-trap/android13-true.strace:20-22`）。
- 内核事实（3×设备实验，`path-trap/opath_symlink_semantics.c`）：只有 `O_PATH|O_NOFOLLOW` 能拿到“符号链接自身”；`O_RDONLY|O_NOFOLLOW` 返回 `ELOOP`；跟随则拿到目标文件、`readlinkat(fd,"")` 返回 `ENOENT`。
- ADDFD 的 `fget()` 拒收 O_PATH，因此没有非 O_PATH 的等价物；`inject_flags &= ~O_PATH` 只对普通文件/目录成立，对符号链接是**语义性失配**，不是偶发 EBADF。
- 现有 3 个 USER_NOTIF 用例不含符号链接，3/3 PASS 不覆盖真实 linker 路径。
- 影响：P1 路径层应改为 **TRAP（handler 在 guest 进程内执行真实 openat/readlinkat）** 或 loader；USER_NOTIF 仅保留给非 O_PATH 的打开/注入。详细证据与任务 C 合约见 `2026-12-13-usernotif-opath-symlink-semantics.md`、`../2026-12-13-task-c-linker-path-fd-contract.md`。


# 2026-12-10 · libloader 版本差异与自主实现评估

## 结论先行

- 【已证】旧版 0.5.4 的 `libloader.so` 可以做静态分析：文件 51,040 字节，AArch64，NDK r21d，剥离符号，动态未定义函数 17 个。
- 【已证】0.7.5 的同名库不是旧版的简单重编：文件 147,768 字节，NDK r28b，动态未定义函数 88 个；新增了线程、进程、socket、目录遍历、`readlink`、`syscall` 等调用。
- 【已证】两版库都没有 `.debug_*`/`.symtab` 等调试符号；0.7.5 的 `.data` 含二进制样式常量和运行时构造字符串，明文可见度显著低于 0.5.4。
- 【推断】“作者以前开源”说明宿主调用链和机制可研究，不等于 0.7.5 的 loader、ROM 或完整运行时源码公开。
- 【已证，2026-12-10 续接】Ghidra 已导出 112 个识别函数，从原 ELF 和逐字节 XOR/等价整数表达式恢复 41 组完整字符串；这部分编码不需要外部密钥。其他数据变换、完整保护范围仍【未验证】。
- 【已证，静态】已还原 loader 的直接 rootfs / broker 两条初始 ELF 加载分支及选择条件，拿到 broker 客户端 attach 与打开 ELF 的字段约束。完整 libc bridge、自主替换和 Android 13 启动仍【未验证】。

本轮详细字段、函数地址、复现脚本与边界见 [loader075 启动与 broker 协议静态规格](2026-12-10-loader075启动与broker协议-静态规格.md)。

## 证据

### 1. 开源仓库的边界

远端 `twoyi/twoyi` 当前为 archived，HEAD `dd052a07a812e742ec7583da393466ccc066a8b1`（2023-04-20）。仓库含：

- `app/rs/src/lib.rs`、`input.rs`：宿主启动和输入代码；
- Java `RomManager`：ROM 解包、loader 软链和路径；
- `app/src/main/jniLibs/arm64-v8a/libloader.so`：**二进制**，不是 loader 源码；
- README 明确写着 ROM 当时“无法从源码编译”，只能使用预编译 rootfs。

因此，公开仓库足以复现宿主调用顺序，不能直接重编现有 loader 或 ROM。

### 2. 0.5.4 loader

文件：`~/twoyi-work/a0/evidence/libloader054.so`，从 0.5.4 APK 原件提取。

- SHA-256：`da4b609d90374b28495412b3d08653570a8fe2eac28f2792721bbd14acfa4b2f`
- 17 个动态未定义函数：`dlopen/dlsym/dlclose/dlerror/open/read/lseek/mmap/munmap/mprotect/memcpy/memset/sprintf/_exit/__libc_init/__cxa_atexit/__errno`
- 没有 `clone/unshare/mount/chroot/ptrace/execve` 导入。

“17 个导入、无 namespace/chroot”这一结论只适用于这份 0.5.4 库，不能自动套到 0.7.5。

### 3. 0.7.5 loader

文件：`~/twoyi-work/a0/apk-res/resources/lib/arm64-v8a/libloader.so`，来自 0.7.5 APK。

- SHA-256：`666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106`
- 88 个动态未定义函数；除 linker 基础调用外，包含 `fork`、`clone`、`syscall`、`socketpair`、`sendmsg`、`recvmsg`、`getaddrinfo`、`pthread_*`、`readlink`、`opendir/readdir` 等。
- 未发现 `unshare`、`mount`、`chroot`、`pivot_root`、`ptrace`、`execve` 的动态导入。仅凭导入表不能排除直接 syscall 或内部调用，但目前没有证据把它定性为 namespace 容器。
- `.rodata` 有明文 `TWOYI_ROOTFS_EXEC=GRB_V2:CODE_OPEN:EXEC_SEALED`；`.data` 有大量非文本常量。反汇编可见多处 `eor/and/madd` 解码或校验样式，以及通过 `getenv`、`socketpair`、`sendmsg/recvmsg` 读取运行时配置的代码。

这些现象证明 0.7.5 比旧版复杂，**不单独证明使用了密码学加密或不可分析的混淆**。

### 4. 公开的宿主启动契约

开源 `app/rs/src/lib.rs` 给出：

```text
working_dir = /data/data/io.twoyi/rootfs
Command::new("./init")
  .current_dir(working_dir)
  .env("TYLOADER", loader_path)
  .spawn()
```

Java `RomManager` 创建 `dataDir/loader64` 到 APK native library 的软链，并准备 `rootfs/dev/{input,socket,maps}`。这是自主宿主第一版必须满足的外部契约。

## 对“自己做一套”的判断

- 【已证】可以不依赖两仪 APK 来重写宿主 App；公开代码已经给出启动、目录、输入和生命周期的基本接口。
- 【已证，公开仓库】仓库根目录是 Mozilla Public License 2.0；README 同时明确 ROM 当时不能从源码构建，只能使用预编译 ROM。许可证与 ROM 可构建性是两个问题，不能把前者写成后者。
- 【推断】可以把 0.5.4/0.7.5 loader 当作行为样本，另写一个最小 ELF loader/path layer；第一阶段只需让一个动态链接 guest 程序启动并验证 `/system`、`/vendor`、`/apex` 路径重定向。
- 【未验证】自主 loader 是否能承载 Android 13 的 init、zygote、system_server；现有 13 镜像还包含 Twoyi 定制 HAL、库和 framework，需逐项替换或保留。

## 5. 0.7.5 loader 的调用点复核（2026-12-10）

### 5.1 这轮静态跟踪的结论

- 【已证】在 0.7.5 AArch64 反汇编中，导入的 `syscall` 只有一个直接调用点，位于 `0x16340`。它前面的寄存器运算还原出 syscall number `134`，其参数寄存器形状为 `signo, act, oldact, 8`。按 Linux AArch64 syscall ABI，134 是 `rt_sigaction`；这处调用用于信号处理接口，不是 namespace/chroot 操作。反汇编里没找到直接 `svc` 指令。
- 【已证】0.7.5 同时导入 `fork`、`clone`、`syscall` 和 socket/线程函数。当前全文搜索没有找到对 `fork@plt` 或 `clone@plt` 的直接 `bl` 调用点；导入表本身不足以证明这些函数会在运行时执行，也还没有排除函数指针/间接调用。
- 【已证】`socketpair` 调用点的参数还原为 `AF_UNIX=1`、`SOCK_SEQPACKET | SOCK_CLOEXEC=0x80005`、`protocol=0`。之后能找到 `sendmsg` 与 `recvmsg` 调用。
- 【推断】这条链路建立本地序列包 socket 并交换结构化消息；具体两端角色、消息结构和它与 guest 执行的关系仍【未验证】。
- 【已证】公开仓库中的旧 `libloader.so` 与 0.5.4 APK 抽出的 loader 大小都为 51,040 字节，但 SHA-256 分别为 `87bc619bf91d55c55791917c06966f876b76a2850a14889261f4e293cfa53bcd` 和 `da4b609d90374b28495412b3d08653570a8fe2eac28f2792721bbd14acfa4b2f`，因此不是字节级同一文件；这不能单独说明两者的源码版本或功能差异。

### 5.2 目前仍未还原的部分

- 【已证】0.7.5 的 `getenv` 有多个调用点；可见明文包括 `/system/bin/linker64` 和 `TWOYI_ROOTFS_EXEC=GRB_V2:CODE_OPEN:EXEC_SEALED`。环境变量名/值有些由数据区构造，直接 `strings` 未能恢复。
- 【未验证】`/system`、`/vendor`、`/apex` 的具体映射、`open/readlink/opendir` 调用与映射表的关系、socket 消息协议，以及 0.7.5 是否运行时执行相关配置分支。静态导入和明文字符串不够下结论。
- 【已证】当前证据没有显示使用密码学加密；同时也没有证明数据变换只是普通编译状态或可忽略的混淆。准确说法仍是“存在运行时构造/校验逻辑，性质未定”。

### 5.3 方法效率与工具选择

前一阶段用 `readelf`、`objdump`、`strings`、`rg` 做格式与符号初筛很有效；进入跨基本块的寄存器追踪、间接调用和数据引用后，手工 grep/反汇编就不够高效。下一步用 Ghidra 的 AArch64 反编译、交叉引用、函数图和可保存项目追踪入口、环境变量构造与路径操作；必要时再用 Android 真机/模拟器做运行时验证。Ghidra 官方 12.2 发布包为 569,712,708 字节，SHA-256 `2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67`；Debian 已有 OpenJDK 21 和约 49 GB 可用空间。

### 5.4 可复现定位

```bash
cd ~/twoyi-work
rg -n -F '<syscall@plt>' a0/evidence/libloader075.dis
rg -n -F '<socketpair@plt>' a0/evidence/libloader075.dis
rg -n -F '<sendmsg@plt>' a0/evidence/libloader075.dis
rg -n -F '<recvmsg@plt>' a0/evidence/libloader075.dis
rg -n -F '<getenv@plt>' a0/evidence/libloader075.dis
```

记录的关键调用点为 `0x16340`（`syscall`）、`0x16c4c`（`socketpair`）、`0x176e8`（`sendmsg`）、`0x17814`（`recvmsg`）。反汇编及 APK 原件均留在 Debian，不需要把大文件拷回本机。

## 6. Ghidra 续接结果（2026-12-10）

- 【已证】工程在 `~/twoyi-work/a0/ghidra075`，Ghidra 12.2 + JDK 25.0.5.1。已成功导出关键函数及 112 个识别函数，无须重新导入。
- 【已证】恢复配置名 `TWOYI_LINKER_BOOT_DATA_FD`、`TWOYI_GRB_ATTACH_VERSION`、`TWOYI_GUEST_UID/GID`、`TWOYI_CODE_REPORT_FD`。存在可静态求值的逐字节编码，先前“编码性质未定”对这部分已收敛。
- 【已证】boot FD 配置缺失/空时，直接打开 `/data/data/io.twoyi/rootfs`，以目录 FD + guest 路径去掉开头 `/` 的方式 openat，随后核对实际文件路径。非空时走 broker attach。只证明初始 ELF 加载路径，不能扩大为全部 guest 文件重定向。
- 【已证】broker attach 为 32 字节请求/响应（`B1F2`），通过临时 Unix SEQPACKET socketpair 传 FD；后续打开 ELF 请求 3192 字节、响应 2184 字节（`TBD1`）。成功 FD 要求普通非空文件、CLOEXEC、seals 精确为 0x0f。
- 【已证】fork/clone GOT 指针由 `_INIT_0` 复制到函数表；尚未证明实际执行。完整 bridge 表如何交给 guest、broker 服务端位置和运行效果仍【未验证】。
- 【已证】脚本、精选伪代码、恢复字符串和 SHA-256 在本机 `loader-tools/`、`loader-evidence/`，完整工程和全量导出在 Debian。命令均已退出。

## 下一步

1. 还原 host libc bridge 的符号、表布局及 guest linker 交接块，避免只完成 ELF 映射却遗漏运行 ABI。
2. 定位 boot FD 创建者与 broker 服务端，对照本轮客户端字段。
3. 补齐 linker/libc 的路径和执行契约，再做单个动态 guest ELF 的自主加载实验；完整 Android 13 启动不提前宣称成功。
4. 随后盘点 Android 13 镜像中的定制 HAL、库和 framework 依赖，按实际实验结果确定保留与替换范围。
5. 【已完成，静态】补充 13 图形与控制面边界：0.7.5 host handler 接受 minor≤5，13 guest 请求 minor=6 且指纹 A 不同；13 `TwoyiControlService` 为 abstract `twoyi_hal` 上的 17/1 + JSON 控制协议。
6. 【进行中】继续查图形 endpoint 初始化及后续帧/FD ABI；随后将 13 定制 framework/HAL 按“保留、适配、自写、暂缓”列成可验收清单。
7. 【已完成，静态】`SystemServer` 在 Activity Manager ready 阶段启动 13 `TwoyiControlService`；0.7.5 framework JAR 样本未发现同名类/协议标记，不能把两版控制通道直接视为兼容。

以上是静态分析阶段结果；没有安装 APK、运行 loader 或启动 Android 13。

## 7. bridge 第二检查点：自主 loader 已有可核对接口

【已证，静态】0.7.5 loader 重建初始栈，并通过 auxv tag 8（AT_FLAGS）传递 host 函数表。8.1 linker/libc 的 38 个读取偏移及顺序完全一致；loader 对应写表、内部 56 字节交接数据及最终换 SP/跳转已核对。新增恢复 213 字节，第一轮 1079 字节全部保持。

【推断】自主实现可以按“映射 ELF、重建栈、匹配 bridge”拆出可执行原型验收，不需要因为 loader 闭源就预设无法重建。【未验证】完整 bridge 行为、Android 13 ABI、实际启动；不能把 8.1 样本接口直接推广到 13。

证据与复现见 [libc bridge 与启动交接静态规格](2026-12-10-loader075-libc-bridge与启动交接-静态规格.md)。

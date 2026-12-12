# loader075：host libc bridge 与启动交接契约（第二检查点）

> 2026-12-10。全部离线静态分析；未执行 ARM64 目标代码、未启动 Android，未验证 Android 13 兼容性。

## 1. 目标与结论

我继续为自主 loader 恢复可核对的宿主—guest 接口，不重做 A-0。

- **【已证，静态】** loader 将 host 函数表地址放入新启动栈的 **auxv tag 8（AT_FLAGS）**。这里重用了标准 ELF 字段，value 是地址，不能按普通 flags 解释。
- **【已证，静态】** 0.7.5 自带 Android 8.1 的 linker64 与 libc.so 各有初始化函数，扫描 auxv 找 tag 8，然后读取表指针。两个独立二进制的 **38 个读取偏移、顺序完全一致**，可与 loader 构造表互证。
- **【已证，静态】** loader 重建 argc/argv/envp/auxv，最后换 SP 并跳到已映射 ELF 的入口。
- **【推断】** 自主 loader 的原型可围绕“映射 ELF、重建初始栈、提供匹配 bridge”制定验收。完整运行仍需要路径、exec、线程、信号、broker 等行为，不能由此推导系统已可启动。
- **【未验证】** 当前 Android 13 资产是否接受相同 bridge。8.1 的 ABI 不能直接套到 13。

## 2. 样本、拓扑与证据

原始样本与重活在 Debian `~/twoyi-work/`；本机仅保留小脚本与精选证据。下文除注明，地址均为 ELF VA；loader 的 Ghidra 地址需加 `0x100000`。ELF VA 不是文件偏移。

| 样本 | 字节数 | SHA-256 |
|---|---:|---|
| a0/apk-res/resources/lib/arm64-v8a/libloader.so | 147768 | 666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106 |
| extract/075/rootfs/system/bin/linker64 | 1360080 | 0069dc067b9fcb282fbe85fdbd8112e348486540cf7ca9a511d0b7ddeb79f34f |
| extract/075/rootfs/system/lib64/libc.so | 1096744 | b62991e46998d06938546181d37d7a784cac2d2857f2a5590dc3bbbda5881d28 |

【已证】guest linker 的 .symtab 有 6550 条记录，包含空项、文件、数据、函数等，不是 6550 个函数。可按名字定位，减少盲反编译。

证据在本机 `loader-evidence/`、Debian `a0/evidence/`：

- `loader075-handoff.dis`：新栈、最终跳转与 guest 入口的原始指令。
- `linker075-libc-bridge.dis`、`libc075-bridge.dis`：两个接收者的原始指令。
- `loader075-bridge-consumers.json`：38 个消费者、读取地址、表偏移和目标符号。
- `loader075-bridge-table.json`：观察到的 67 个位置及赋值；**不是完整 ABI 已恢复的声明**。
- `loader075-decoded-round2.json`：恢复字节片段、地址与 hex。
- `loader075-round2-checks.json`、`loader075-round2-sha256.txt`：检查结果与校验清单。

## 3. 启动交接契约

### loader 内部数据 → 新 auxv

【已证，静态】主函数 `0x7598` 在映射后填入 7 个 u64，由 `0x15a44` 写入新栈：

| 内部字节偏移 | 值 | 新 auxv tag |
|---|---|---|
| 0x00 | host bridge 地址，指向 loader 0x2fa40 | 8，AT_FLAGS |
| 0x08 | 主 ELF 的 program header 地址 | 3，AT_PHDR |
| 0x10 | program header 单项大小 | 4，AT_PHENT |
| 0x18 | program header 项数 | 5，AT_PHNUM |
| 0x20 | 主 ELF 入口 | 9，AT_ENTRY |
| 0x28 | guest executable 路径；复制后指向副本 | 31，AT_EXECFN |
| 0x30 | 解释器基址；无解释器时为 0 | 7，AT_BASE |

证据：`loader075-survey.c` 的 `*puVar26 = PTR_DAT_00129da8` 起始段及 `FUN_00115a44`。ELF relocation `0x29da8` 的 addend 是 `0x2fa40`，把 GOT、真实表与新栈连起来。

【已证，静态】`0x15a44` 重建 `argc → argv → NULL → envp → NULL → auxv → AT_NULL`；过滤原 auxv 的 tag 3、4、5、7、8、9、31，重新写入上表值。不是把内部 56 字节块原样交给 guest。

### guest 接收者

【已证，静态】linker 入口 `__dl__start`（0x237d0）先 `mov x0, sp`，再调用 `__dl___linker_init`（0x1c35c），最后 `br x0`。

`__dl___linker_init` 在 `0x1c4ac` 调 `__dl____libc_init`（0xbb2d4）。后者从 KernelArgumentBlock 的 +24 取 auxv，扫描 tag 8，取 value 为表指针，读取下表 38 个位置。独立 guest libc.so 的对应函数是 `___libc_init`（0x82aa0），执行同序偏移读取。脚本比较原始反汇编，不靠自动恢复的 C 参数。

### 最终寄存器转移

【已证，静态】loader 的 `0x25840`：

```asm
mov sp, x1       // 重建的初始栈
mov x1, x0       // 已映射入口
mov x0, x2
br  x1
```

上游 `0x107b4` 设置 x2 为 loader+0x13260。该值进入 x0 后，本样本 linker 的 _start 立刻用 SP 覆盖 x0。**辅助函数设计用途未验证**，不根据 Ghidra 的伪参数擅自命名。

## 4. 38 个已核对的消费者

【已证，静态】表基址为 loader `0x2fa40`。构造函数和 helper 在 `0x2fa40–0x2fc50` 区域写入连续 67 个八字节位置；这只是观察到的区域，尚不是带版本/长度的完整结构定义。

消费者名来自 guest linker 符号，表中去掉包装前缀；完整名字、读取指令地址在 JSON。FUN_/PTR_ 为含 image base 的 Ghidra 名称。

| 表内偏移 | guest 消费者 | loader 写入来源 |
|---|---|---|
| 0x58 | calloc | PTR_calloc_00129dc0 |
| 0x60 | free | PTR_free_00129db8 |
| 0x68 | mallinfo | PTR_mallinfo_00129e70 |
| 0x70 | malloc | PTR_malloc_00129db0 |
| 0x78 | malloc_usable_size | PTR_malloc_usable_size_00129e78 |
| 0x80 | memalign | PTR_memalign_00129dc8 |
| 0x88 | posix_memalign | PTR_posix_memalign_00129e80 |
| 0x90 | pvalloc | 0 |
| 0x98 | realloc | PTR_realloc_00129e88 |
| 0xa0 | valloc | 0 |
| 0x1c0 | iterate | FUN_0012176c |
| 0x1c8 | malloc_disable | extraout_x11 / FUN_001224fc |
| 0x1d0 | malloc_enable | FUN_00122b90 |
| 0x200 | mallopt | FUN_00124584 |
| 0x208 | aligned_alloc | FUN_00124e2c |
| 0x170 | clone | PTR_clone_00129e28 |
| 0x150 | getpid | PTR_getpid_00129e08 |
| 0x158 | gettid | PTR_gettid_00129e10 |
| 0x1d8 | register_atfork | FUN_00123330 |
| 0x1e0 | unregister_atfork | FUN_00123610 |
| 0x148 | pthread_getattr_np | PTR_pthread_getattr_np_00129e00 |
| 0xf0 | pthread_create | PTR_pthread_create_00129ec0 |
| 0x120 | pthread_detach | pthread_detach（原指令） |
| 0xf8 | pthread_cleanup_push | PTR___pthread_cleanup_push_00129eb8 |
| 0x100 | pthread_cleanup_pop | PTR___pthread_cleanup_pop_00129ec8 |
| 0x108 | pthread_exit | pthread_exit（原指令） |
| 0x128 | pthread_getcpuclockid | *(undefined **)(extraout_x10 + 0xdd8) / PTR_pthread_getcpuclockid_00129dd8 |
| 0x160 | pthread_gettid_np | PTR_pthread_gettid_np_00129e18 |
| 0x118 | pthread_join | pthread_join（原指令） |
| 0xa8 | pthread_key_clean_all | FUN_0012108c |
| 0xb0 | pthread_key_create | PTR_pthread_key_create_00129e90 |
| 0xb8 | pthread_key_delete | PTR_pthread_key_delete_00129e98 |
| 0xc0 | pthread_getspecific | PTR_pthread_getspecific_00129ea0 |
| 0xc8 | pthread_setspecific | PTR_pthread_setspecific_00129ea8 |
| 0x110 | pthread_kill | pthread_kill（原指令） |
| 0x1e8 | cxa_thread_atexit_impl | loader ELF 0x23fcc 包装函数（原指令） |
| 0x168 | fork | PTR_fork_00129e20 |
| 0x178 | exit | PTR_exit_00129e30 |

【已证，静态】fork/clone 指针既被 loader 写表，也被 guest 初始化函数取走；比“只看到导入”多证实了接收链路。**实际执行、clone flags、进程重启仍未验证**，不能推出 namespace。

【已证，静态】pvalloc/valloc 等槽在 loader 中初始为 0；后续改写、fallback 和使用条件未验证。不能把 38 个位置都当“必须非空”的要求。

## 5. 字符串恢复与工具链

【已证，静态】新脚本保留第一轮 1079 字节全部结果，新增 213 字节。共输出 56 个连续地址片段，不把片段数当完整字符串数。新增 13 个完整名称：

```text
libc.so                    /system/lib64/libc.so
malloc_iterate             malloc_disable              malloc_enable
__register_atfork          __unregister_atfork
libdl.so                   /system/lib64/libdl.so
__loader_dlopen            dlopen
mallopt                    aligned_alloc
```

另有 `__` 与 `xa_thread_atexit_impl` 尾部两个片段，中间一字节来自 Ghidra 命名为 uRam 的复制赋值。脚本不把未知宽度 uRam 当 byte；对应消费者符号已独立证实为 __cxa_thread_atexit_impl，自动解码结果仍保留缺口。

【已证，静态】这些名称不需要外部密钥即可由样本常量恢复；不推广成整个产物没有其他保护。

沿用 Ghidra 12.2 / JDK 25.0.5.1 的已完成反编译，不重新导入。新增脚本仅用 Python 3 标准库，调用 Debian 已装 AArch64 GNU objdump/readelf。实际版本记录见 `loader075-round2-tool-versions.txt`。

```bash
ssh debian
cd ~/twoyi-work/a0
python3 tools/decode_loader_bytes_round2.py \
  apk-res/resources/lib/arm64-v8a/libloader.so \
  evidence/loader075-survey.c > evidence/loader075-decoded-round2.json
python3 tools/extract_bridge075.py
sha256sum -c evidence/loader075-round2-sha256.txt
```

extract_bridge075.py 重新提取消费者、验证两份 guest 的 38 个读取偏移/顺序一致，并检查第一轮恢复字节全部保持。没有执行 guest。表 JSON 中少数 helper 注记来自人工读原指令，不是自动识别的函数签名。

## 6. 踩坑与决策

- **字节名字漏解**：旧脚本只认 DAT_，漏了 bRam/cRam。扩展这两类，继续拒绝宽度未核对的 uRam。
- **等号后换行**：Ghidra 会多行赋值。允许空白时必须排除 ==，否则会误吞条件和下一条赋值。已用保留第一轮全部 1079 字节的检查防回归。
- **伪代码“空函数”**：0x1341c 的 C 输出只有 return，原指令却操作 w8/w9/w10/w11。寄存器契约以原指令为准。
- **符号优先于盲扫**：用 guest linker 保存的名字反证 loader 猜测；本检查点不重新跑大库全量分析。

## 7. 未解项与下一步

1. 优先核对 13 的 ABI。实际 runtime linker 位于 `extract/ios/erofs_out/apex/com.android.runtime/bin/linker64`，另有 `system/bin/bootstrap/linker64`，不是 system/bin/linker64。符号尚在，但是否接受相同 tag 8 契约未验证。
2. 补齐 libdl、DNS 等其余消费者与包装函数参数；67 个位置有赋值不等于语义全恢复。
3. 基于 ABI 差异确定自主 loader 的最小实验目标与验收，继续遵守不编译 AOSP、不提供 su、不做深度 hook。
4. broker 服务端、全路径行为、Android JNI 与真机启动继续列为未验证。没有启动实验就不写“能跑 13”。


## 8. 同轮推进：Android 13 入口初核

【已证，静态】实际 13 runtime linker 保留符号，`__dl__start` 位于 0x53ba0，仍执行“SP → __linker_init → 跳转返回入口”。其 `__dl___linker_init`（0xb3010，892 字节）调用 early thread/TLS 初始化，之后进入 `__linker_init_post_relocation`（0xb338c，4760 字节）。这两段的完整原指令已保存。

【已证，静态】这两个指定函数共有 10 次直接 getauxval 调用，参数依次为：7、3、5；9、26、23、3、5、9、33。其中没有 tag 8。**范围仅限这两个函数的直接调用，不能推广为整个 13 运行时不读 tag 8**；间接调用、构造函数和其他模块仍未遍历。

【已证，静态】13 libc 的 malloc（0x3e10c，120 字节）访问自身 dispatch，未设置 dispatch 时调用 scudo_malloc；8.1 malloc（0x1c7ec，24 字节）访问自身分配槽、为空时走 je_malloc。它们的入口实现存在实物差异，不能只凭相同 _start 三条指令就认定 bridge ABI 相同。

【推断】下一步应沿 13 的 TLS/shared globals、分配 dispatch 与路径/系统调用契约核对自主 loader 的适配点。【未验证】13 是否能直接使用 0.7.5 loader、需要什么调整。当前证据不支持直接宣布兼容或不兼容。

新增复现脚本：`a0-tools/survey_linker13_entry.py`（Debian `a0/tools/`）；执行 `python3 tools/survey_linker13_entry.py`。证据为 `loader075-vs-linker13-entry-survey.json/.dis`、`linker13-init.dis`、`linker13-post-relocation.dis`、`linker13-entry-preview-checks.json`；单独校验 `linker13-preview-sha256.txt`。本轮结束无后台分析作业。

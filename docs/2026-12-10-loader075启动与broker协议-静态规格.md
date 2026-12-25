# 0.7.5 loader：启动分支与 broker 协议（静态规格）

> 2026-12-10，接续已有 Ghidra 工程。目标是判断自主运行层需要满足哪些契约，不重做 A-0。
> 本文【已证】均指指定 0.7.5 ARM64 样本的静态代码与数据；没有运行 Android loader、broker 或 Android 13。

## 1. 这轮证明了什么

- 【已证】Ghidra 已导出 112 个工程内识别的函数，末尾有 `COMPLETE FUNCTIONS 112`。这不等于恢复了全部真实函数边界或所有间接调用。
- 【已证】从原 ELF 数据和逐字节 XOR/等价整数表达式恢复了 41 组完整字符串，包含启动参数、错误信息、路径。此次恢复不需要外部密钥。不能据此断言整个库没有其他保护。
- 【已证】存在两条初始 ELF 加载分支，由 `TWOYI_LINKER_BOOT_DATA_FD` 是否存在且非空选择：缺失/空走直接 rootfs；非空走 broker attach。
- 【已证】已还原 broker 的客户端 attach 报文及打开 ELF 的请求/响应约束，含 FD 传递、长度、magic、版本和 sealed FD 检查。
- 【未验证】对端服务实现、实际启动分支、完整 libc bridge ABI、自主替换及 Android 13 兼容性。没有得出“loader 已可完整替代”的结论。

## 2. 资产和地址体系

Debian 基目录：`/home/a1/twoyi-work/a0/`。

```text
apk-res/resources/lib/arm64-v8a/libloader.so  原样本，147768 字节
ghidra075.gpr + ghidra075.rep/               已完成自动分析的工程
ghidra-scripts/                             独立脚本目录
  DumpSelected.java                        按 ELF 地址导出指定函数
  DumpSurvey.java                          函数导出、关键地址交叉引用
tools/decode_loader_xor.py                  静态整数表达式求值，不运行目标
evidence/
  loader075-selected.c                     首批函数
  loader075-survey.c                       112 个识别函数；完整证据留在 Debian
  loader075-contracts.c                    精选函数及交叉引用，约 45 KB
  loader075-decoded-all.json               41 组字符串
  loader075-wire-constants.json            从指令常量求值的协议数值
  loader075-round1-sha256.txt              样本、脚本和产物校验值
  ghidra-selected.log / ghidra-survey.log
```

本机 `loader-evidence/` 保存精选小文件，`loader-tools/` 保存 Ghidra 脚本，`a0-tools/decode_loader_xor.py` 是解码脚本主副本。大包与完整工程在 Debian。

样本 SHA-256：`666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106`。

【已证】本工程 image base 为 `0x100000`：例如 ELF VA `0x16520` 对应 Ghidra `0x116520`。以下地址统一写 **ELF VA**，不能直接当文件偏移。解码脚本依据 `PT_LOAD` 转换文件偏移。

## 3. 环境变量与两条加载路径

以下名称和用途均【已证，静态】。

| 名称 | 证据位置（ELF VA） | 已见用途 |
|---|---|---|
| `TWOYI_LINKER_BOOT_DATA_FD` | 字符串 `0x2ef50` / `0x2ef90`，函数 `0x1634c` / `0x16520` | 判定 broker 分支；在 attach 中解析成非负十进制 int FD |
| `TWOYI_GRB_ATTACH_VERSION` | 字符串 `0x2efd0`，函数 `0x16520` | 必须精确为 `"2"` |
| `TWOYI_GUEST_UID` | 字符串 `0x2effc`，读取 `0x17240` | 十进制 uint32，attach 中另拒绝 `0xffffffff` |
| `TWOYI_GUEST_GID` | 字符串 `0x2f01c`，读取 `0x17240` | 同上 |
| `TWOYI_SECCOMP_ENDPOINT` | 字符串 `0x2e360`，主函数 `0x7598` | 非空时检查 `twoyi.seccomp.` 前缀及长度，构造 guest 环境 |
| `TWOYI_CODE_REPORT_FD` | 字符串 `0x2f070`，函数 `0x17dc8` | 诊断输出 FD；缺失、无效时回到 FD 2 |

还恢复了 `TYLOADER=`、`TWOYI_ROOTFS=`、`TWOYI_SECCOMP_ENDPOINT=` 和 `/proc/self/fd/%d` 等构造用字符串。

### 3.1 直接 rootfs 分支

【已证】主函数调用 `0x1634c` 检查 boot FD 配置，结果为假时：

1. `0x135c8` 打开 `/data/data/io.twoyi/rootfs`，保存目录 FD 和其实际路径。
2. `0x138cc` 接收绝对 guest 路径，校验后去掉开头 `/`，用目录 FD 执行 `openat`。
3. 通过 `/proc/self/fd/%d` + `readlink` 获取实际路径，检查文件位于已打开 rootfs 的实际路径之下；文件还需满足普通文件检查。
4. 随后检查、映射 ELF。

【已证】路径校验函数 `0x134e0` 拒绝空组件、`.`、`..` 和结尾 `/`，并限制总长。rootfs 路径和 `/system/bin/init` 都由编码常量恢复。

【边界】这只是 loader 初始 ELF 打开链的直接证据，不能据此写成“所有 guest 文件操作均由这个函数重定向”。`/system`、`/vendor`、`/apex` 的完整运行时映射仍【未验证】。直接分支也不能被描述为已验证可独立启动系统。

### 3.2 broker 分支

【已证】boot FD 配置非空时，主函数转到 `0x16520` attach；失败走错误 `cannot attach guest rootfs broker: errno %d`。成功后 `0x10808` 调用 `0x16df4` 取得 ELF FD，再进入 ELF 检查和映射链。主 ELF 与其解释器均有对应调用位置。

【未验证】BOOT_DATA_FD 的创建者在哪个模块、broker 对端在哪个进程，以及该分支是否为实际启动所选。不能把字符串中的 broker 自行扩展成已证实的宿主进程拓扑。

## 4. 客户端可见的消息规格

### 4.1 通用传输

【已证】`0x175b8` 发送辅助函数：有 FD 时使用 `sendmsg`，附加 `SOL_SOCKET=1 / SCM_RIGHTS=1`、`cmsg_len=20` 的一个 FD；没有 FD 时使用 `sendto`。发送长度必须精确匹配。

【已证】`0x17758` 使用 `recvmsg(..., 0x40000000)` 接收，要求精确报文长度，拒绝 `msg_flags & 0x28`（数据或控制消息截断）。辅助函数允许零个或一个符合上述形状的 FD 控制消息；attach 成功和打开成功的调用者另要求一个有效 FD。

所有下列字段是 ARM64 样本写出的 **little-endian**。名称不明确的字段保留偏移，不猜业务语义。

### 4.2 attach：32 字节请求，32 字节响应

【已证】客户端先创建 `AF_UNIX / SOCK_SEQPACKET | SOCK_CLOEXEC` socketpair。把一端附在 attach 请求中，经 BOOT_DATA_FD 发送；关闭本地已发送的一端，再从自己持有的另一端接收响应。

| 偏移 | 类型 | 请求值 | 响应校验 |
|---|---|---|---|
| 0 | u32 | `0x32463142`（字节 `B1F2`） | 相同 |
| 4 | u16 | 2 | 2 |
| 6 | u16 | 1 | 1 |
| 8 | u32 | 0 | 3 |
| 12 | u32 | guest UID | 与请求一致 |
| 16 | u32 | guest GID | 与请求一致 |
| 20 | u64 | 0 | 非零，语义未定 |
| 28 | u32 | 0 | 非零，语义未定 |

响应必须附带有效 FD。loader 验证该 FD 是符合约束的已连接 Unix 序列包 socket，并保存为后续连接；临时 socketpair 随后关闭。偏移 8、20、28 的业务名称【未验证】。

字段和检查可对照原始指令 `0x16c54–0x16d58`，socket 约束函数 `0x17360`，而不只依赖反编译器类型。

### 4.3 打开 ELF：3192 字节请求，2184 字节响应

【已证】函数 `0x16df4` 要求路径以 `/` 开头，长度 1–1024 字节；这里的入口检查不是完整路径规范化。连接内的请求序号递增，溢出时失败。

| 请求偏移 | 类型 | 内容 |
|---|---|---|
| 0 | u32 | `0x31444254`（字节 `TBD1`） |
| 4 | u16 | 1 |
| 6 | u16 | `0x28`（40） |
| 8 | u32 | 本次递增序号 |
| 12–67 | bytes | 此调用中清零 |
| 68 | u32 | 路径字节长度 |
| 72–119 | bytes | 此调用中清零 |
| 120 | bytes[3072] | 路径字节；剩余空间清零 |

请求不附带 FD。响应固定 `0x888` 字节，loader 已见的检查如下：

| 响应偏移 | 类型 | 检查 |
|---|---|---|
| 0 | u32 | `0x31444254` |
| 4 | u16 | 1 |
| 6 | u16 | 与请求一致（40） |
| 8 | u32 | 与请求序号一致 |
| 12 | u32 | 错误码，必须小于 4096；0 表示成功 |
| 16 | u32 | 成功时必须为 1；错误时仅允许 0 或 4 |
| 20、24、28 | u32 各一 | 必须为零 |
| 32–2183 | bytes | 本次调用中未看到进一步解释，不擅自赋予语义 |

【已证】成功时必须返回一个 FD；错误时不得返回有效 FD，错误码写入 errno。成功 FD 还必须通过：

- `fstat`：普通文件、大小大于零。
- `fcntl(F_GETFL=3)`：不得带 `O_PATH`，访问模式不得为 `O_WRONLY`，返回值须有效。
- `fcntl(F_GETFD=1)`：要求 `FD_CLOEXEC`。
- `fcntl(F_GET_SEALS=1034)`：结果精确等于 `0x0f`。

【推断】对端提供的是已封口的内存文件/快照，符合可见明文 `TWOYI_ROOTFS_EXEC=GRB_V2:CODE_OPEN:EXEC_SEALED` 的命名；**对端是否用 memfd_create 创建尚未证实**。这些检查本身不是加密或签名验证。

证据：`0x16efc–0x17188`。`0x17bec` 将 w8/w9 求 XOR 后调用 fcntl；Ghidra 对该辅助函数的普通参数恢复不可靠，命令号应按原始寄存器值算。计算值已存 `loader075-wire-constants.json`。

## 5. fork/clone 导入实际说明了什么

【已证】GOT 中 fork/clone 指针分别在 `0x29e20` / `0x29e28`。Ghidra 交叉引用落在构造函数 `_INIT_0`（`0x1f208`），将它们写入 `0x2fba8` / `0x2fbb0`，周围还有 malloc、pthread、进程和 DNS 等函数指针。

【推断】这些槽是 host libc bridge 的一部分；与恢复出的 `required host libc bridge symbols are unavailable` 错误串相互呼应。

【未验证】guest 最终如何消费整张表、实际是否调用 fork/clone，以及全部 bridge ABI。不能把“导入并填表”写成“loader 已执行 fork/clone”，更不能由此推断 namespace。

## 6. 工具链、复现命令与踩坑

【已证】Debian：Ghidra 12.2 PUBLIC（`/opt/ghidra_12.2_PUBLIC`），JDK 25.0.5.1（`/usr/lib/jvm/java-25-openjdk-amd64`），Python 3 标准库。下列路径与命令本轮实际执行成功。

```bash
ssh debian
cd ~/twoyi-work/a0
JAVA_HOME=/usr/lib/jvm/java-25-openjdk-amd64 /usr/local/bin/analyzeHeadless \
  /home/a1/twoyi-work/a0 ghidra075 \
  -process libloader.so -noanalysis -readOnly \
  -scriptPath /home/a1/twoyi-work/a0/ghidra-scripts \
  -postScript DumpSurvey.java /home/a1/twoyi-work/a0/evidence/loader075-survey.c \
  > evidence/ghidra-survey.log 2>&1
python3 tools/decode_loader_xor.py \
  apk-res/resources/lib/arm64-v8a/libloader.so \
  evidence/loader075-survey.c > evidence/loader075-decoded-all.json
```

脚本只支持已列出的常量、字节数据读取和整数运算，不执行目标库、不运行伪代码、不做全程序模拟；不支持的表达式跳过。输出不是“全部隐藏字符串”的完备证明。

| 现象 | 根因 / 证据 | 解法 |
|---|---|---|
| 首次导出停在 Execute script，CPU 持续高 | `jcmd Thread.print` 显示 javac/OSGi 编译；旧 scriptPath 下含反编译出的 Java 资料 | 仅把 Ghidra 脚本放进独立 `ghidra-scripts/` 后成功 |
| 导出脚本初稿不能编译 | Java 字符串内有真正换行 | 修正为转义换行，已验证执行 |
| 伪代码出现未赋值参数、错误栈变量、栈检查异常形状 | helper 使用非标准寄存器传参，自动函数/类型恢复不完整 | 字段偏移与关键 fcntl 参数回到原始 AArch64 指令交叉核对 |
| 默认 stat 类型出现 st_nlink 位掩码检查 | 反编译类型布局不宜直接当 Android ABI | 普通文件/目录判断按原始 mode 位检查和偏移核对，不照抄字段名 |

## 7. 对自主实现的影响与下一步

【已证】当前已有可重放的配置解码方法和客户端报文约束；这些局部逻辑可描述到字段级。Ghidra 已发挥作用，继续手工 grep 寄存器不再是主工作方式。

【推断】最小自主运行层可先以直接 rootfs 分支作为行为参考，让单个动态链接 guest ELF 运行，再逐项补 linker/libc 契约；若要兼容现有 broker 分支，需补齐对端服务。**这是实验顺序建议，不是已经证明的可运行方案。**

剩余工作：

1. 还原 host libc bridge 的导出符号、函数表布局、向 guest linker 交接的数据块。
2. 在 0.7.5 APK/原生库中定位 BOOT_DATA_FD 的创建者和 broker 服务端，双向核对当前客户端规格。
3. 补齐 guest linker/libc 的全局路径和执行契约；不能把初始 ELF 的 openat 路径当成完整 Fakechroot 实现。
4. 满足静态契约后再做最小动态 ELF 实验；完整 Android 13 启动仍未验证。

本轮结束时 headless 命令均已退出，没有留下新的分析作业在后台。用户此前安装时启动的 Ghidra GUI 不属于本轮作业，未关闭。

## 第二检查点补充（2026-12-10）

第 5 节的 host bridge 推断已有接收链路证据：【已证，静态】loader 经新栈 auxv tag 8 传表，8.1 linker/libc 以一致偏移取走 fork/clone 等 38 个槽。实际函数执行和 13 兼容性仍未验证。完整新增证据见 [libc bridge 与启动交接静态规格](2026-12-10-loader075-libc-bridge与启动交接-静态规格.md)；第一轮 SHA 与脚本原件保留不改。

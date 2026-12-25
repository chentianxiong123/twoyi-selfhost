# M5：Vulkan 共享 backing 打通（历史进度）

> 更新状态见[gralloc 与 Vulkan image 导入进展](2026-12-16-m5-gralloc-image-import.md)：原版 guest 的 1×1 buffer 已完成分配、导入和注册，gralloc 也已分配两个 480×800 buffer。首帧、呈现和手机验证仍未完成。

【已证，Debian/QEMU】SurfaceFlinger 在真实 guest 驱动内接收共享 FD、校验大小并 `MAP_SHARED` 映射，随后 `vkBindBufferMemory` 返回成功。ANGLE 初始化继续，打印 OpenGL ES 3.1 信息。此前分配内存后的 `FATAL: Could not read back 8 bytes` 已消失。

【未验证】这不是首帧或手机 M5 通过。1×1 图形占位缓冲区仍分配失败；composer 的事件 ioctl 也未实现。手机没有参与本轮实验，手机操作仍限定 `/data`，绝对不碰 system 分区。

## 额外 8 字节的含义

只读分析原镜像 `system/vendor/lib64/hw/vulkan.twoyi.so`，SHA-256 为 `7b7daaa5d251fe22e57e5c71557df910f2fb3db502160b1e9f19204699ee2ad4`。其 `.gnu_debugdata` 用 XZ 解压后带有函数名，可直接对应 ELF 指令地址。没有修改 guest ELF。

【已证，汇编】`VkEncoder::vkAllocateMemory`（`0x5e0bc`）在标准 `handle:u64 + VkResult:i32` 后无条件读取：

| 顺序 | 字段 | guest 指令位置 |
|---|---|---|
| 1 | backing 大小，u64 | `0x5e318`–`0x5e334` |
| 2 | 传递方式，i32 | `0x5e338`–`0x5e34c` |
| 3 | 方式为 -3 时，接收共享 FD | `0x5e350`–`0x5e388` |

方式 -3 调用 `VulkanStreamGuest::readCoherentShadowFd()`（`0x9daac`），最终进入 `TwoyiSocketStream::readResponseFd(2)`（`0x2e698`）。它要求协商 features 含 `0x21`，校验 8 字节标记 `TWYISM01`，且只允许一个带 CLOEXEC 的 FD。标记位于只读数据地址 `0xa518`。

`ResourceTracker::installTwoyiSharedMemory`（`0x43c70`）要求 `fstat(fd).st_size` 精确等于传入大小，再 `mmap(PROT_READ|PROT_WRITE, MAP_SHARED)`。`on_vkAllocateMemory` 在 `0x42988`–`0x429f0` 取出 backing，要求它不小于实际申请大小，否则释放内存并报缺少 shared backing。

因此，只补 8 字节零值不能建立这条共享内存路径。本轮保留 features `0x23`，未启用 `0x40` 的 direct shared memory 模式。

## 实现与实测

[qemu_gfxstream.py](../path-trap/tools/qemu_gfxstream.py) 的 Debian 诊断接收端增加真实 shared backing：

- 启用 `VK_EXT_external_memory_host`，查询导入指针对齐和兼容内存类型。
- 创建 memfd、按对齐补足大小并共享映射，将这个指针导入真实 Vulkan allocation。Vulkan 内存释放后才解除映射和关闭 FD。
- Buffer 创建时声明 HOST_ALLOCATION 外部句柄类型，满足 `VUID-vkBindBufferMemory-memory-02985`。
- 回传完整 24 字节 allocation 结果，再单独发送携带 FD 的 `TWYISM01`，避免前面的普通 `recv()` 丢弃 ancillary FD。
- 对齐后的实际 backing 字节受 128 MiB 总预算约束。仅处理当前切片的 type 0、无 pNext allocation，不支持的命令仍停止并报告。
- 已绑定的连接允许 Vulkan 空闲；采集结束主动 shutdown，避免 SurfaceFlinger 初始化其他服务时因旧的 2 秒空闲超时而断开。

【已证】最终采集位于 `debian:~/twoyi-work/selfhost-research/shared13.VNkaVjDC/shared-verified.trace.d/`。摘录省略地址：

```text
vkAllocateMemory size=16 type=0 result=0 shared_bytes=4096
shared backing fd sent marker=TWYISM01
vkBindBufferMemory offset=0 result=0

42 recvmsg(9,...,0x40000000) = 8
42 fcntl(10,F_GETFD) = 1
42 fstat(10,...) = 0
42 mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,10,0) = ...
42 close(10) = 0

RenderEngine ... OpenGL ES informations:
RenderEngine ... version   : OpenGL ES 3.1.0 (ANGLE 2.1.3 git hash: 25bb4d22a265)
```

[完整 endpoint 日志](loader-evidence/graphics-control/m5-shared-backing/gfxstream.log)、[带原始行号的 guest 摘录](loader-evidence/graphics-control/m5-shared-backing/surfaceflinger.excerpt.log) 及[来源/哈希](loader-evidence/graphics-control/m5-shared-backing/sources.json) 已保存。

[check_qemu_shared_memory.py](../path-trap/tools/check_qemu_shared_memory.py) 另通过真实 Vulkan 命令验证内容。独立子进程通过 SCM_RIGHTS 接收 FD、mmap 并写 `b13dcafe`；父进程从 `vkMapMemory` 读到它。父进程再提交 `vkCmdFillBuffer`、执行到 host read 的内存屏障并等待队列完成，子进程从共享映射读到 `13b00f55`。两项均通过，[原始输出](loader-evidence/graphics-control/m5-shared-backing/coherence.log) 已保存。这是 Debian host Vulkan 与独立进程之间的内容证据，不代表 Android 真机同步通过。

## 下一处缺口

【已证】SurfaceFlinger 继续运行，但 1×1 图形占位 buffer 返回错误 5。allocator 服务已注册、载入 `gralloc.twoyi.so` 和 `libtwoyi_gralloc.so`。一次 allocation 期间创建 Unix stream socket，`connect(...,31)` 返回 ENOENT。该库的 `Client::connectLocked()` 在 `0x11300`–`0x1133c` 构造并连接 `/dev/socket/twoyi-gfx-buffer`，字符串位于 `0x9f5e`；本次诊断环境没有提供该 socket。

【推断】缺少两仪 buffer 服务是这次占位 buffer 分配失败的直接原因。下一步分析 `libtwoyi_gralloc.so` 的 `Client::{connectLocked,transact,call}`，实现带真实存储的 allocate/import/release 契约，再串到 Vulkan/AHB。普通 Vulkan buffer 的绑定成功不能替代 GraphicBuffer 分配成功。

【未验证】HWC 的 `0x80204c44` 仍返回 ENOTSUP，显示事件、present、fence 和默认显示闭环仍待实现。解决占位 buffer 后仍需处理这些契约。

## 复现

rootfs 使用 `debian:~/twoyi-work/selfhost-research/display13.BJEehL66/vndk`，其 manifest 与仓库 [guest13-system-server.manifest](../path-trap/guest13-system-server.manifest) 一致，SHA-256 为 `2f29da9d260bf00f89338b9624733492535f87b711bd83a5b0f89e7cb130ec51`。从原镜像用 `make_guest13_min.py --early-init --partition-aliases --extra-manifest` 可重建。shim 和适配 ELF 的构建见[前一份 M5 文档](2026-12-15-m5-system-server.md#复现)。

以下命令在 Debian 执行；脚本位于本轮新目录，`replay.trace` 需使用尚不存在的文件名：

```bash
cd ~/twoyi-work/selfhost-research/shared13.VNkaVjDC
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json python3 check_qemu_shared_memory.py
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json python3 trace_guest13_init.py ~/twoyi-work/selfhost-research/display13.BJEehL66/vndk ~/twoyi-work/selfhost-research/display13.BJEehL66/shim replay.trace --ids ~/twoyi-work/selfhost-research/display13.BJEehL66/init2.so --qemu-zygote ~/twoyi-work/selfhost-research/display13.BJEehL66/zygote.so --display-caps ~/twoyi-work/selfhost-research/display13.BJEehL66/display.so --gfx-capture --capture-logdw --cpu cortex-a76 --seconds 10
cat replay.trace.d/gfxstream
```

runner 返回 124 是十秒采集窗口结束。成功判据是日志中的分配/FD 映射/绑定及 RenderEngine 初始化，不是该退出码。本轮仅修改本地代码及 Debian 上的新实验目录，没有手机操作。

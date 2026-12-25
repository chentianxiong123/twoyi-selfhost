# M5：gralloc backing 已导入 Vulkan image

**当前阶段：M5 图形桥接。** 原版 Android 13 guest 已通过自研诊断端完成 GraphicBuffer 分配、FD 注册、Vulkan image 导入/绑定和 color-buffer 注册。独立的多进程像素测试也验证同一 backing 可被 Vulkan 写入和另一进程读回。**首帧和呈现尚未完成，手机验证尚未进行。**

这轮只在 Debian 上用 QEMU user-mode 和 Lavapipe 跑诊断实验，没有连接手机，没有对任何 Android system 分区做写操作。

## 已证：guest 分配与 Vulkan 导入

原版 SurfaceFlinger 连接 `/dev/socket/twoyi-gfx-buffer`。诊断 allocator 建立 sealed memfd，通过 `SCM_RIGHTS` 传给 SurfaceFlinger；gralloc 注册端校验收到的 FD 与原分配 backing 是同一个 inode。gfxstream endpoint 再把这个相同 memfd 作为 `VK_EXT_external_memory_host` host pointer 导入 Lavapipe image allocation。以上闭环针对独立诊断 buffer/image（1×1 与 17×3），不等同于本节后文原版 SurfaceFlinger 为 480×800 显示所分配的两个 backing 已导入 Vulkan image。

最终采集中的硬证据：

```text
vkAllocateMemory size=16 type=0 result=0 shared_bytes=4096
shared backing fd sent marker=TWYISM01
vkBindBufferMemory offset=0 result=0
vkCreateImage 1x1 format=37 usage=0x97 guest_ahb=True backing=unbound result=0
vkAllocateMemory import_color=1 image=0x200e guest_type=1 host_type=0 bytes=16384 row=64 backing=same-memfd result=0
vkBindImageMemory image=0x200e memory=0x200f result=0
vkRegisterImageColorBufferGOOGLE image=0x200e color=1 verified
```

带原始行号的片段在 [gfxstream](loader-evidence/graphics-control/m5-gralloc-import/gfxstream#L213) 和 [gralloc](loader-evidence/graphics-control/m5-gralloc-import/gralloc#L5)。导入前会核对 buffer ID、图像宽高/格式、FD inode、映射大小、Vulkan subresource row pitch、image memory requirements 和 host pointer 类型；超出这些条件的导入会失败。Guest 要求 dedicated image allocation，诊断端在 guest handle 层保持该关联，并确认 Lavapipe 的 host image 支持非 dedicated host-pointer 导入。

另外，诊断端为线性 RGBA image 将 stride 按 16 像素对齐，Vulkan row pitch 必须与 gralloc 描述一致。这个布局是当前 Debian/Lavapipe 实验的适配，不代表手机 GPU 的实际 gralloc 布局。

## 独立内容测试

`check_qemu_gralloc.py` 启动独立子进程，经 gralloc 注册并 mmap 同一 backing。子进程写入 `b13dcafe` 后，Vulkan imported memory 读回相同字节；随后 Vulkan 对 17×3 image 执行 `vkCmdClearColorImage`，子进程从共享映射读回全部 51 个 RGBA 像素 `ff00ffff`，并按 128 字节 row pitch 检查。

该测试也通过了无关 FD 拒绝、release、重复 release 拒绝、不支持 CPU lock 拒绝以及 Vulkan 对象先于 gralloc backing 清理。原始结果：[gralloc 内容集成日志](loader-evidence/graphics-control/m5-gralloc-import/integration/gralloc-content-final.log)、[原有 Vulkan buffer 回归日志](loader-evidence/graphics-control/m5-gralloc-import/integration/buffer-regression.log)。这属于 host Vulkan + 两进程的内容一致性证据，不是 guest 实际绘制或手机同步证据。

## 下一处断点

### Intel P530 Debian capture（2026-12-17）

用户确认 Debian 主机有 Intel HD Graphics P530。SSH 核对 `00:02.0` 为 `8086:191d`、驱动 `i915`，对应 `/dev/dri/renderD128`；RX 580 2048SP 是独立 `01:00.0`、`amdgpu`、`renderD129`。旧 capture 的 `sources.json` 固定了 Lavapipe ICD，因此不曾使用 RX580；本次明确设置 `/usr/share/vulkan/icd.d/intel_icd.json`，gfxstream 日志报告唯一 GPU 为 `Intel(R) HD Graphics P530 (SKL GT2)`。

Intel 首轮 capture 暴露 endpoint 两个兼容缺口：它的 feature-chain 解码器没有 `VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_MEMORY_REPORT_FEATURES_EXT`（1000284000，单个 `VkBool32`）；临时副本加入固定字段解码后，guest 创建设备时请求的 `VK_ANDROID_external_memory_android_hardware_buffer` 在 Linux Intel ICD 不存在。临时实验将该 Android 扩展保留在自研 guest AHB 桥接语义中，不传给 host Vulkan；host `vkCreateDevice` 随后成功。接着 endpoint 因内存属性校验硬编码“一个 unified Lavapipe memory type”而中止，gralloc 尚未注册 buffer，未到 480×800 image 导入。

### P530 memory type 探查

host memory properties 为 guest 查询时，Intel ICD 返回 2 个 heap、2 个 memory type；类型 flags 分别为 `0x7`（DEVICE_LOCAL|HOST_VISIBLE|HOST_COHERENT）与 `0x1`（DEVICE_LOCAL）。临时 endpoint 将真实 HOST_VISIBLE|HOST_COHERENT host type 映射为 guest 可导入类型，并为 guest AHB dedicated allocation 提供 device-only guest alias；image/buffer requirements 只在实际 host type 可用时报告 guest memory type bits。共享 memfd 仍通过 `vkGetMemoryHostPointerPropertiesEXT` 校验 host type 位集。

首次针对 P530 的失败 capture 发现原 gralloc 副本还把线性 RGBA 行步幅固定为 64 字节；P530 的 1×1 linear image 报告 row pitch 4。后续 capture 使用独立临时 gralloc 副本（`stride=width`、`row_bytes=width*4`，memfd 仍按页对齐），取得以下硬证据：

```text
vkCreateImage 1x1 format=37 usage=0x97 guest_ahb=True backing=unbound result=0
vkAllocateMemory import_color=1 image=0x200e guest_type=1 host_type=0 bytes=16384 row=4 backing=same-memfd result=0
vkBindImageMemory image=0x200e memory=0x200f result=0
vkRegisterImageColorBufferGOOGLE image=0x200e color=1 verified
vkCreateBuffer size=4503599627370496 usage=0x19ff result=-2 reason=diagnostic_limit
```

同一 capture 的 gralloc 日志确认 OOM 后仍分配并注册两个 480×800 backing，各 1,540,096 bytes。P530 `surfaceflinger.42.trace` 也继续记录 ANGLE OOM 后的 GLES renderer 初始化。由此确认 P530 上 Vulkan image host-pointer 导入/绑定和同一 memfd color-buffer 注册可用；guest 随后请求的是 4 PiB（2^52），不是上一轮 Lavapipe capture 中的 4 EiB（2^62）。诊断 endpoint 有界返回 OOM 后，guest 继续启动并完成 gralloc backing 分配/注册。**仍未证实这两个 480×800 backing 被创建为 Vulkan image，也未证实 present/首帧。** 本次没有修改主仓库 endpoint；feature、扩展、memory type 和 stride 兼容调整均只在 Debian 临时副本。原始 P530 capture 与哈希在 [intel-p530-20261217](loader-evidence/graphics-control/m5-gralloc-import/intel-p530-20261217/) 和其中的 [sources.json](loader-evidence/graphics-control/m5-gralloc-import/intel-p530-20261217/sources.json)。

将诊断 endpoint 的超大单 buffer 请求从“断开 socket”改为有界资源失败后，原版 guest 继续完成了两个 480×800 buffer 的分配和注册：每个 backing 为 1,540,096 字节。SurfaceFlinger trace 的 12084、12115 行分别显示两个 FD 被 mmap；DisplayManager 随后枚举出 480×800 的诊断 display 描述。[gralloc 原始日志](loader-evidence/graphics-control/m5-gralloc-import/gralloc#L9) 和 [guest 日志](loader-evidence/graphics-control/m5-gralloc-import/logdw#L703) 可复核。这个 display 描述由已有诊断能力层提供，不能据此称为 SurfaceFlinger 已呈现画面。

Lavapipe capture 中诊断 endpoint 对 `vkCreateBuffer(size=4611686018427387904, usage=0x19ff)` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`（-2），不尝试分配或截断 4 EiB 请求。P530 新 capture 中该字段为 `4503599627370496`（4 PiB，2^52）。两轮请求值不同，尚未定位 ANGLE 构造值的来源。旧 capture 后续复核确认，“guest 在收到错误后关闭 gfxstream 连接”没有证据支持：runner 的 `timeout -k 1 10` 到期会终止整个 QEMU/bwrap 采集组；endpoint 随 teardown 读到 EOF 是预期结果。两轮 guest syscall trace 均在 OOM 后继续 GLES 初始化和显示服务 IPC。

【已证，guest 驱动静态反汇编】样本 `vulkan.twoyi.so`（SHA-256 `7b7daaa5d251fe22e57e5c71557df910f2fb3db502160b1e9f19204699ee2ad4`）内嵌 `.gnu_debugdata` 可恢复 `VkEncoder::vkCreateBuffer` 与 `reservedmarshal_VkBufferCreateInfo` 符号。后者从 guest `VkBufferCreateInfo` 的偏移 24 读取 64 位 `size` 并序列化到 wire；endpoint 日志中的 4 EiB 因此来自该 Vulkan create-info 的 size 字段，不是 endpoint 自己按 backing 大小计算出来的。调用它的 ANGLE 上层位置和为什么构造这个值仍未定位。

【trace 顺序观察】旧 Lavapipe capture 在 OOM 后仍继续处理两个 480×800 allocator 请求；gfxstream 没有它们对应的 Vulkan image/memory 记录。P530 capture 则证实：OOM 后两个 480×800 backing 均完成 gralloc 分配和 FD 注册，但仍没有对应它们的 `vkCreateImage`/import/bind 请求。30 秒 capture 继续显示 ANGLE 以 Intel P530 完成 GLES 3.1 renderer 初始化，之后 `system_server` 在 `ActivityThread.acquireProvider+364` null-pointer SIGSEGV；现有证据还不能判断这个 crash 是否是 display compose/present 未继续的直接原因。相关 30 秒原始文件见 [capture30](loader-evidence/graphics-control/m5-gralloc-import/intel-p530-20261217/capture30/)，各文件 SHA-256 已记录在父目录 [sources.json](loader-evidence/graphics-control/m5-gralloc-import/intel-p530-20261217/sources.json) 的 `capture_30s`。因此两种后端的当前证据都不能把 1×1 测试 image 的成功外推为 480×800 display image 已导入，也不能确定大 buffer 请求与后续 display backing 的对象关系。

【HWC trace 边界，P530 30 秒 capture】SurfaceFlinger 通过 composer 2.1 执行了显示初始化 IPC，并记录 `Dispatching display hotplug event displayId=0, connected=1`、`Setting power mode 2 on display 0` 和 `Finished setting power mode 2 on display 0`。同一 trace 也记录 EventThread 在 hotplug 前多次忽略 VSYNC 请求，理由是 display disconnected；composer 查询 `getDisplayConnectionType` 与 `getSupportedContentTypes` 返回 `Unsupported (8)`。这轮通过 `--display-caps` 注入的 `display-caps.so` 明确是 capability-only 诊断，参数说明为 no presentation；gralloc 日志中的 1×1 和两个 480×800 memfd 属于该诊断链路的 backing，不能视为 SurfaceFlinger 已提交的真实显示帧 buffer。因此当前只证明 HWC 服务发现、初始化查询、hotplug 通知和 power-mode 调用到达，没有执行呈现路径的证据。capture 目录没有独立的 composer 服务端 trace，HIDL `sendto` 载荷在 strace 中被截断，无法据此解码每个事务的方法名。

【system_server crash 边界，P530 30 秒 capture】logdw 将 SIGSEGV 定位到 `ActivityThread.acquireProvider+364`，报告 null pointer dereference，只有一帧 ART backtrace；没有 Java exception/provider 名称，也没有该进程的完整线程栈。对应 OAT 已找回并由 oatdump 读取，精确还原范围见下一段。crash 与 ANGLE 的有界 OOM、HWC 初始化发生在同一轮启动里，但时间同轮不构成因果证据；现阶段不能把 crash 归因于图形、OOM 或某个缺失 provider。

后续已找到并核对对应 OAT：`display13.BJEehL66/vndk/system/framework/arm64/boot-framework.oat` 的 Build ID 为 `50e5432b123f99d3c1fb7c34506b11166136806c`，与 tombstone 一致。Android 13 `oatdump` 在隔离的 QEMU guest root 中已还原出 `acquireProvider` 的 DEX/ARM64 代码。这里的 `+364` 是 ART 符号化显示的 dex/native 方法偏移，不能直接用 OAT 文件内 `code_offset` 做简单相减；当前还不能把寄存器 `x1=0` 归因到某一条 provider 字段访问。可以确认的是，崩溃发生在 content-provider 获取流程，仍没有证据证明由图形路径触发；此前“本机没有匹配 OAT”的表述已过时。

相关原始证据：[gfxstream 响应](loader-evidence/graphics-control/m5-gralloc-import/gfxstream#L220)、[guest system call trace](loader-evidence/graphics-control/m5-gralloc-import/surfaceflinger.42.trace#L11701)、[ANGLE OOM 与后续 GLES 初始化](loader-evidence/graphics-control/m5-gralloc-import/surfaceflinger.42.trace#L11702) 和 [system_server 崩溃记录](loader-evidence/graphics-control/m5-gralloc-import/logdw#L734)。`ActivityThread.acquireProvider+364` 崩溃发生在同一轮，但现有证据不能确认它与这个 buffer 请求相关。

仍未完成：定位 ANGLE 为 4 PiB/4 EiB 请求构造 `VkBufferCreateInfo.size` 的调用点和用途；将大 buffer 请求与后续 480×800 backing 建立对象关联；确认 480×800 guest backing 自身的 Vulkan image 导入；HWC `0x80204c44` 与 buffer/compose/present/fence 闭环；真实首帧。QEMU user + Lavapipe/P530 结果都不外推为手机支持。下一步在 P530 capture 中追踪 480×800 backing 的 Vulkan image create/import/bind 和 HWC present/fence，再推进诊断 display 呈现链。`ActivityThread.acquireProvider` 崩溃是否独立于 graphics 路径仍待确认。

## 复现入口

Debian 上复现 guest capture 的主要命令（使用新 trace 路径）：

```bash
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json python3 trace_guest13_init.py \
  ~/twoyi-work/selfhost-research/display13.BJEehL66/vndk \
  ~/twoyi-work/selfhost-research/display13.BJEehL66/shim \
  ~/twoyi-work/selfhost-research/gralloc13.Ug5Io2TG/NEW.trace \
  --ids ~/twoyi-work/selfhost-research/display13.BJEehL66/init2.so \
  --qemu-zygote ~/twoyi-work/selfhost-research/display13.BJEehL66/zygote.so \
  --display-caps ~/twoyi-work/selfhost-research/display13.BJEehL66/display.so \
  --gfx-capture --gralloc-capture --capture-logdw --cpu cortex-a76 --seconds 10
```

独立多进程 Vulkan/gralloc 内容测试：

```bash
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json python3 check_qemu_gralloc.py
```

Capture 的 runner 退出码 124 是 10 秒窗口到时；应按 `NEW.trace.d/` 中的 endpoint、gralloc、logdw 和 SurfaceFlinger 日志判定结果。环境与输入/输出 SHA-256 见 [sources.json](loader-evidence/graphics-control/m5-gralloc-import/sources.json)。

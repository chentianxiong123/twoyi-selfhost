# 2026-12-20 P530 基线：移除 display-caps 注入

这次只在 Debian 上运行，使用 Intel HD Graphics P530（`renderD128` / Intel ICD）。没有连接手机，也没有读写手机分区。输出目录为：

`~/twoyi-work/selfhost-research/p530-baseline-20261220-161536/`

运行时完全移除了 `--display-caps`，保留自研 gfxstream 和 gralloc 诊断端，窗口 12 秒。

## 结果

Vulkan/gralloc 原语仍稳定通过：

```text
vkAllocateMemory size=16 type=0 result=0 shared_bytes=4096
vkCreateImage 1x1 format=37 usage=0x97 guest_ahb=True backing=unbound result=0
vkAllocateMemory import_color=1 image=0x200e guest_type=1 host_type=0 bytes=16384 row=4 backing=same-memfd result=0
vkRegisterImageColorBufferGOOGLE image=0x200e color=1 verified
vkCreateBuffer size=4503599627370496 usage=0x19ff result=-2 reason=diagnostic_limit
```

显示服务没有被能力层伪造，也没有进入 HWC 初始化或呈现：

```text
servicemanager Could not find android.hardware.graphics.composer3.IComposer/default in the VINTF manifest.
hwservicemanager Since android.hardware.graphics.composer@2.1::IComposer/default is not registered, trying to start it as a lazy HAL.
```

同一条 `IComposer/default` 启动请求在窗口内重复出现。没有 hotplug、validate、present 或 fence 证据。runner 的 124 是 12 秒窗口超时，不是 guest 自己报告的结果。

## 结论

此前 `display-caps.so` capture 证明的是能力查询和诊断 backing；本次无注入基线证明 guest 镜像本身没有可用的 composer 服务端。下一步应实现自研 HWC 2.1 服务端，至少完成注册、hotplug、`validateDisplay`、`presentDisplay` 与 fence 返回，再把真实 GraphicBuffer FD 接入 Vulkan image 导入链。继续跑 capability-only capture 不会推进首帧问题。

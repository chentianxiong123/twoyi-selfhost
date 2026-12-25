# M5：guest 发绘制批次，Adreno 产帧并返回 acquire fence（2026-12-26）

[两轮真机记录及哈希](../../gfxprobe/evidence/2026-12-26-marble-gpu-acquire.txt) · [复现命令](../../gfxprobe/README.md) · [双层 CPU 基线 d00e2f0](2026-12-26-m5-dual-layer.md)

marble / Android 13。普通应用域内，静态 Bionic guest 的上层从 CPU 写像素改为发绘制命令。
**宿主** EGL/GLES2 上下文在 Adreno 725 执行，宿主 SurfaceFlinger 合成。这里只支持有界的矩形填色批次，未实现通用 GLES/Vulkan 转发、guest 图形 HAL 或 guest SurfaceFlinger。

1. 底层继续由 guest CPU 双缓冲写入。上层 AHB 增加 `GPU_COLOR_OUTPUT`；宿主仍在初始化时验证线性布局，之后通过 EGLImage 绑定为两个 framebuffer 的颜色附件。guest 不再 mmap 上层。
2. guest `DRAW` 指定帧号、槽位和 9 个矩形的范围及颜色。宿主检查该槽未在显示，验证批次，按矩形执行 scissor + clear。当前 EGL 上下文中创建 `EGL_SYNC_NATIVE_FENCE_ANDROID`，`glFlush` 后导出 FD，不调用 `glFinish`。
3. `DRAW_FENCE` 用 SCM_RIGHTS 将 FD 发给 guest，宿主关闭原件。guest 将其作为该层的 acquire，与本帧两个 backing 一并交还；宿主检查帧号、刚绘制的槽、登记身份及 `SYNC_IOC_FILE_INFO` 后由 `ASurfaceTransaction_setBuffer` 接管。没有在 CPU 上预等 acquire。present 和各层 previous release 沿用原路径。

## 结果

首次运行 180 帧完成，末次截图未解出图案，同一时段系统记录了应用短暂失焦；不能据此确认原因，此轮不计屏幕通过。验收脚本去掉两次无线截图之间额外的延迟，末帧采集前检查窗口焦点，保留原像素检查。相同 APK 第二次完整通过：

- 80 次绘制，80 次有效 sync_file 导出、80 次上层 acquire 提交。导出时 80 个未就绪；往返后、交 SurfaceControl 前采样仍有 **72 个未就绪**。这不是实际等待耗时，不代表 SF 一定阻塞 72 次。
- 180 个 present、底层 178 个 release、上层 78 个 release 等待完成，guest 退出 0。耗时 5997 ms，含主动限速。
- 合成截图底层序号 46、146 对应上层 23、73；第 160 帧移除上层，末帧 179 恢复底色。仅保存验收区域，不提交截图或二进制。

下一步：把已验证的图层、buffer、acquire、present、release 边界接到可加载的 guest composer 接口；目前仍是测试生产者直接调用私有适配层。

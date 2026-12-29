# 应用 HWUI：参考实现与下一步边界（2026-12-29）

**后续进展**：独立任务已回交，主线已完成公开 gfxstream codec 的 Android arm64 两端完整链接，以及本机实际 GLES 像素往返和分片/协议边界检查。见[构建结果与下一主攻](2026-12-29-gles-codec.md)。尚未接入手机 HWUI，窗口/AHB 责任不变。以下保留调研与派发时的事实。

本轮完成源码对照，未改变运行时代码、未操作手机。运行基线仍为 `7f2cc1e`：原版 Fossify 的真实系统安装、启动、软件 Canvas 与宿主 GPU 合成闭环通过；独立应用 GPU 通道与 EGL 初始化通过，**应用 HWUI context 和首帧尚未通过**。

## 1. 调整判断

当前有两项独立缺口：

1. **窗口与生产缓冲**：`render_driver.c` 只有离屏 pbuffer，没有应用 `eglCreateWindowSurface`、dequeue/queue/swap；gralloc 的窗口分类依赖 CPU 写 usage，AHB 分配没有 GPU framebuffer usage。
2. **完整 GLES 语义**：对照本机 NDK 28.2 的 `GLES2/gl2.h`，142 个 ES2 核心函数中，现有驱动定义了 52 个、缺 90 个。52 只是声明覆盖，部分实现还限制了参数、大小、类型或状态；该统计不表示 Skia 必定调用全部 142 个函数。缺项包括 VBO、renderbuffer、stencil、纹理子更新和多种查询。

因此不能把 `EGL_WINDOW_BIT`、stencil 大小或更多扩展字符串改成支持，就认为已经解决 HWUI。也不应继续依靠一次启动暴露一个未实现函数的方式扩写 GLES。

**执行方向**：自研 Android 窗口 / AHB / 认证 / 生命周期适配；同时优先验证复用公开上游 GLES 编解码层的成本。现有 SF 渲染与默认软件 Canvas 路径继续可用。复用哪一层尚需构建和接口验证，本记录没有宣布切换完成。

## 2. 本轮实际阅读的参考

| 参考与固定版本 | 源码核对结果 | 对当前问题的用途与边界 |
|---|---|---|
| [Twoyi `dd052a07a812`](https://github.com/twoyi/twoyi/tree/dd052a07a812e742ec7583da393466ccc066a8b1) | `app/rs/src/renderer_bindings.rs` 链接 `OpenglRender`；`lib.rs` 调用 `startOpenGLRenderer`、`setNativeWindow`、`resetSubWindow`。 | 公开宿主通过渲染库接口工作；这些文件不包含完整 GLES 实现，不能由此认定本地有可直接复用的 Android 13 renderer 源码。 |
| [gfxstream `f2a035a1d2cb`](https://github.com/google/gfxstream/tree/f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5) | `guest/egl/egl.cpp` 中 `egl_window_surface_t::init` 设置 HW_RENDER usage、取 buffer、绑定 host color buffer；`swapBuffers` 先完成/同步渲染，再 queue 当前 buffer、dequeue 下一块、更新绑定；析构 cancel 尚未交还的 buffer 并 release 引用。 | 最接近我们的 Android EGL producer 问题。原样实现依赖其 HostConnection、gralloc、color buffer 和同步服务，不能只复制一个函数。 |
| 同一 gfxstream 版本的 GLES 代码 | `guest/GLESv2_enc/gl2_opcodes.h` 与 `host/gl/gles2_dec/gles2_opcodes.h` 的 440 个 `OP_*` 名称/数值完全相同；有生成的 encoder / decoder、client state 和 shared group。 | 是配对协议的静态证据，尚未证明 NDK 构建、宿主 GLES 直接 dispatch、Skia 兼容或与我们的协议互通。不能与旧镜像的编码器混搭。 |
| [libhybris `7079712a42ea`](https://github.com/libhybris/libhybris/tree/7079712a42ea2754adf747e70c6cc75764c8596e) | `hybris/platforms/common/nativewindowbase.cpp` 显式提供 dequeue/queue/cancel 及 fence 参数；`eglplatformcommon.cpp` 管理远端 native buffer 与 gralloc；Wayland platform 另做平台适配。 | 参考 ANativeWindow ABI 与 buffer/fence 所有权。其 glibc/Bionic 桥及 Wayland 平台不等于 Android 13 HWUI 的现成驱动。 |
| [Oronix `11a2339c2c4f`](https://github.com/Era-Nova/oronix/tree/11a2339c2c4fce0225c98dcf965922fe8882317b) | `wlgpu_sc.c` 使用槽、generation、use sequence 与 transaction complete 回收前一块 buffer；`wlgpu_present.c` 分别处理 GPU blit 完成和 SF release。 | 参考 AHB 引用、异步回收、锁范围。它是 Wayland / dma-buf 显示链，不能替代我们缺失的 Android EGL producer。 |
| [AOSP13 EglManager](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r1/libs/hwui/renderthread/EglManager.cpp) | `GLES_VERSION` 为 2；8 位配置要求 WINDOW 和 stencil；preserved 不可用会重试；1010102 配置失败只是警告。 | 与本次日志相符，不应把 1010102 警告当成唯一根因，也不应误判 HWUI 强制 ES3。 |

### 同步上可先采用的简化

gfxstream 的 `sFlushBufferAndCreateFence` 在没有 native sync 能力时调用 `eglWaitClient`，源码明确将此视为等效 `glFinish` 的同步路径。可借鉴其原则：**宿主实际完成 GPU 工作并确认后**，guest 才 queue buffer，传 `-1` 表示无需再等待。这样首帧不必以 native fence 导出为前置条件；后续再优化成异步 fence。

这不是把 fence 直接伪造成成功，也不能在只有 `glFlush` 时交还 buffer。窗口下次 dequeue 得到的 acquire fence、消费者 release 和应用绘制完成仍是不同的寿命事件。

## 3. 主线要实现的连接

```text
原版 APK / HWUI / Skia
  -> guest EGL window surface
     -> guest ANativeWindow dequeueBuffer（沿用真实 Android BufferQueue）
     -> 私有 handle：像素 FD + lease FD + 尺寸/格式
     -> 应用 GPU 通道：校验登记的 buffer，绑定宿主 AHB 渲染附件
     -> GLES 命令执行，实际完成后确认
     -> guest ANativeWindow queueBuffer
  -> guest SurfaceFlinger 取同一 backing
  -> 现有 SF GPU 通道 / HWC / 宿主显示
```

具体实现边界：

- `guest/render_driver.c`：实现真正的 window surface 生命周期、当前 draw/read surface、swap，以及 pbuffer/window 间切换。guest framebuffer 0 需正确对应当前窗口的宿主渲染目标。
- `guest/gralloc.c` 与 allocator 协议：区分应用 HW_RENDER producer 和 SF client target；申请实际可作 GPU color attachment 的 AHB。变尺寸窗口必须明确支持范围；密封 memfd 不得当作可直接绑定的 AHB。
- `tests/local_sf/launch.c` 与 `app_render.c`：共享一个有同步保护的 buffer 登记/引用接口；核对 backing 与 lease 身份、尺寸、格式及生命周期。worker 持有独立 AHB 引用，不能跨线程借用可能被回收的裸指针。
- 应用窗口 FBO 除颜色附件外，还需按真实能力配置 stencil/depth；宿主 EGLConfig 的 stencil 值不能替代窗口 FBO 的附件。
- 原有 BIND_TARGET / SEAL_TARGET / POST_TARGET 属于 SF/显示链；应用 producer 使用独立操作与资源校验。
- GLES 编解码若复用，需保留 context / thread / shared group、对象命名、buffer offset 与 client pointer 的语义，不能仅把生成的函数全部导出。

完成标准是原版 Fossify **启用 HWUI 后的真实首帧、交互和退出回收**。仅编译成功、EGL context 成功或单独清屏都只是中间结果。

## 4. 可直接派发的独立任务提示词

以下任务可交给另一位开发者；主线继续负责 Android 窗口与 AHB 桥接。无需调研已核对的 Oronix 显示调度，也无需重测手机能力。

> 你负责 twoyi-selfhost 的独立任务：验证公开 gfxstream GLES 编解码层能否作为 Android APK 内的可复用组件，替代继续手写不完整的 GLES transport。
>
> 目标环境：arm64 Android 13 / 普通 untrusted_app / NDK 28.2。guest 是真实 Android 13；已有系统安装、AMS/Zygote、软件 Canvas 与 SF 经宿主 GLES 合成的闭环；应用 GPU 通道和 EGL initialize 已通。缺少完整 HWUI GLES 和应用窗口 producer。
>
> 仓库 `/home/a1/twoyi-selfhost`，基线 `7f2cc1e`。阅读 `gfxprobe/guest/render_driver.c`、`render_wire.h`、`gfxprobe/jni/render_executor.c`、`gfxprobe/tests/local_sf/app_render.c`。只读主仓库，不改主线文件、不提交主分支。全部实验和第三方源码放 `/home/a1/android-container-reference/graphics/codec-study/`，不可将下载的源码或二进制入库。不要操作手机。
>
> 首选固定版本 `google/gfxstream@f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5`。本地已下载选段位于 `/home/a1/android-container-reference/graphics/google/gfxstream/`，`tree.json` 是完整文件索引。若选择更适合裁剪的公开旧版本，需解释原因，并将 guest/host 固定到同一协议版本；不准混用镜像私有编码器。
>
> 请解决以下具体问题：
> 1. 找到能保留 VBO/IBO、client arrays、buffer offset、texture upload、shader、renderbuffer/stencil、查询和 context/shared-group 语义的最小 encoder + decoder + state 依赖闭包。说明为什么只用生成的 gl2_enc / gles2_dec 是否足够；若不足，准确指出所需状态层。
> 2. 给出 Unix socket/自定义 IOStream 的接入点，以及宿主 decoder 调用现有 EGL/GLES context 的接口。不能要求 /dev/qemu_pipe、goldfish、virtio-gpu、root、虚拟机或完整 AOSP 构建。内存地址不可原样跨进程传递。
> 3. 明确 Android 窗口/BufferQueue/AHB 仍由主线适配，不把上游 color-buffer 协议或显示后端默认为已兼容。列出 framebuffer 0、每 context 对象空间、跨线程 current 和扩展声明的适配责任。
> 4. 尝试给出可复现的最小 NDK 构建，产物放上述独立目录，限制编译并发为 2。失败则回报第一个具体依赖或 API 阻点及改动范围，不做大规模完整引擎构建。可以只读构建文件先否定不可行方案，但不能把设计稿称为编译通过。
>
> 交付：一份短报告（固定链接到文件/符号，明确已核对/已构建/未运行），最小构建脚本或具体阻点，以及接入现有 app_render 所需的接口草案。若能运行宿主侧 codec roundtrip，使用 BufferData + VBO offset + 索引绘制 + 纹理子更新 + stencil 的有意义用例；没有运行环境则据实标为未验。最终结论必须明确：推荐复用哪层、还需改什么、能否避免再手补几十个 GLES 入口。

## 5. 素材位置

- 本轮 gfxstream/libhybris 选段：`/home/a1/android-container-reference/graphics/`，均在仓库外。
- AOSP13 EglManager：`/home/a1/android-container-reference/aosp13/EglManager.cpp`。
- Oronix：`/mnt/shared/ref-project/oronix/`。
- 老两仪：`/mnt/shared/ref-project/virtualization/twoyi/source-evidence/twoyi-upstream-dd052a07a812/`。原文档中的 `/mnt/shared/ref-project/twoyi/` 是旧路径。
- NDK：`/usr/local/android-sdk/ndk/28.2.13676358`；VNDK33 头：`/home/a1/.cache/android-container/vndk33/arm64/include/`。

这些是源码参考和实现决策输入，不构成新的真机通过记录。

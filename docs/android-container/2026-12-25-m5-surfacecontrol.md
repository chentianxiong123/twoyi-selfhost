# 安卓容器 M5：手机宿主连续显示和缓冲区回收（2026-12-25）

**已通的是显示出口。** Android 13 Bionic 动态 ELF 由 APK 内的 `shim_run_root` 启动，
在 `untrusted_app` 内写出动态 RGBA 图案。手机宿主 SurfaceFlinger 接收同一子图层的
连续更新。没有启动 guest SurfaceFlinger，也没有用 guest GPU、gralloc 或 HWC 生成这些帧。

[构建及验收](../../gfxprobe/README.md) · [原始计数和屏幕校验](../../gfxprobe/evidence/2026-12-25-marble-surfacecontrol.txt)

## 真机结果

marble / Android 13，应用 `io.androidcontainer.gfxprobe`。两次各一个 guest 进程，
两个 256×256 RGBA8888 AHB，stride 均为 256，128dp 的 SurfaceView 在此设备为 352×352。

| 轮次 | 递增 latch | 重用次数 | present fd 已发信号 | 上一缓冲 release fd 已发信号 | 首末 latch 间隔 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 180 | 178 | 180 | 178 | 8904 ms |
| 2 | 180 | 178 | 180 | 178 | 8971 ms |

两个 guest 均退出 0。每轮 179 次替换，178 个有效 release fd；没有 fd 时依赖 NDK
对 `OnComplete` 中 `-1`（已释放）的约定，不计成 fd 发信号。CPU unlock 没有产生有效
acquire fd。每次只提交一个事务、主动停 20 ms，数据不代表峰值帧率。第一轮末帧的
`AndroidContainer.Guest` 在 SurfaceFlinger 中显示为 `DEVICE` 合成，不能据此推断每一帧都走硬件叠加。

第二轮从宿主合成截图裁出图层，解码顶部 8 位帧号（低位在左），同时核对运动轨迹和底部进度条。
归一化到 256×256 后，帧 26、66、179 的圆心 x 分别为 90、170、40，进度条分别为 38、95、256 px。
这是三次实际画面抽样；其余帧只验证了事务、时序和 fence。

## 从上游借鉴的部分

- [两仪 Renderer.java](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/src/main/java/io/twoyi/Renderer.java)
  和 [Rust 入口](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/rs/src/lib.rs)：
  从 Java Surface 取得 ANativeWindow。原项目继续走 `startOpenGLRenderer`，本次只沿用窗口边界。
- Oronix [wlgpu_sc.c](https://github.com/qrzbing/oronix/blob/979fc5d0defd597ed141163dc20c56f8e8d72df9/app/jni/gpu/wlgpu_sc.c#L138)
  与 [提交函数](https://github.com/qrzbing/oronix/blob/979fc5d0defd597ed141163dc20c56f8e8d72df9/app/jni/gpu/wlgpu_sc.c#L547)：
  AHB 可直接交给 SurfaceControl；**事务 n 的 release fence 属于被替换的缓冲区**。
  [wlgpu_present.c](https://github.com/qrzbing/oronix/blob/979fc5d0defd597ed141163dc20c56f8e8d72df9/app/jni/gpu/wlgpu_present.c)
  处理 Linux 客户端的 dma-buf 或 CPU 上传。它的 Wayland/X11 前端不能替代 Android guest 的 HWC。
  本项目按 NDK API 自行实现，没有引入其代码或运行时。

## 当前约束和下一步

宿主先 lock 再 fork。guest 继承映射；每次重锁检查地址，变动即停止。`SOCK_SEQPACKET`
只发送 8 字节授权及同长度回执，校验帧号和槽位。宿主 unlock 后直接提交 AHB，等事务完成和
有效 fence 后才允许重写上一槽。最后一帧留给父 Surface 的生命周期，不再重写。相较旧版
三帧演示，这条路径不再逐帧重建 EGL，也不经宿主 GL 绘制。

下一步优先替换测试生产者：对照 [guest HWC 初始化记录](../2026-12-20-p530-ioctl44-arg-dump.md)，
取得一笔真实 `setClientTarget` / `presentDisplay` 的 backing、尺寸、格式、stride 和 acquire fence，
核对缓冲区身份及 release 返回。若来源不是可直接导入的 AHB，需明确转换路径。当前继承地址的
约定不能用于独立启动的进程，不能把 guest 的任意 fd 当成 AHB；也不能用宿主 present fence
冒充 guest 的 release fence。验收终点是同一笔 guest 图层提交在宿主截图可识别且可安全回收。

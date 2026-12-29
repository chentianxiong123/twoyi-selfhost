# GLES codec 从调研进入构建与往返验证（2026-12-29）

> 本文保留最初构建检查点。后续已经接入手机应用 HWUI 并通过原版 Fossify 完整交互，见 [HWUI 里程碑](../2026-12-29-m5-hwui.md)。本机新增 framebuffer0 检查后每轮为 128 包；下文 125 包与“尚未上机”仅描述当时状态。

本轮将独立调研草稿修成 [gfxprobe/codec](../../gfxprobe/codec/README.md)。公开 gfxstream 固定为 `f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5`；复用 GL2Encoder/client state/shared group 和配对 generated decoder，自己的适配器直接调用当前宿主 EGL/GLES context。未搬整个 gfxstream 引擎、EGL/gralloc/display/QEMU 栈。

## 本轮已证

| 项目 | 结果 |
|---|---|
| protobuf 阻点 | 采用真实 protobuf v21.12 lite，匹配 protoc 3.21.12；host、Android 均编译通过 |
| Android 构建 | NDK28.2、arm64-v8a、API33；guest/host 两个共享库完整链接，`--no-undefined` 通过 |
| 正常绘制往返 | 125 包，最大包 262188 B；实际 shader、VBO/IBO offset、纹理子更新、FBO/stencil、client arrays 的像素检查全部通过 |
| 分片传输 | 每次 send 最多 37 B，重复同一绘制用例，通过 |
| 协议边界 | EOF、断 header/payload、长度边界、未知/裸指针/外部 EGLImage/未开放 ES3 opcode 与缺失 native 函数均按预期处理 |

宿主实测 provider 为 `Mesa / llvmpipe (LLVM 19.1.7) / OpenGL ES 3.2 Mesa 25.0.7-2+deb13u1`，测试仅向 encoder 开放 ES2 与空扩展集。caps 从真实 context 查询。软件 Mesa 只验证编解码/状态与薄适配，**不是手机 HWUI 证据**。

```text
HOST_DECODE packets=125 max_packet=262188
PIXELS_OK vbo_ibo_offsets texture_subupdate stencil_reject_match client_arrays
ROUNDTRIP_OK real_caps=1 extensions=none
```

正常/分片两轮均有上述结果。复现：`python3 gfxprobe/codec/build.py all --run`。日志位于本机忽略目录 `gfxprobe/out/codec-final-build.log`；外部来源、SHA、依赖、链接目标与测试内容见组件 README。并发最多 2，脚本多开有文件锁。

## 修正与边界

修复草稿将 commitBuffer 成功 0 当失败的同步读回 bug，补齐 EINTR/断包处理和测试失败收尾；不采用其简化 protobuf 头。109 个 callback wrapper 在构建目录生成，生产预检当前只开放 143 个 ES2/helper opcode，native 函数缺失或句柄未桥接即拒绝。第三方源码、生成代码和二进制未入库。

独立调研回执所述“未完成构建/未运行”仍准确描述其交付时状态；以上是主线随后新增的实际结果。

本轮未操作手机、未连接 Debian、未修改 loader/假根、未切换 localsf 的运行驱动。NDK 组件尚未验证 Android 装载，未接入应用 GPU 端点。当前仍使用已通过的软件 Canvas 基线；应用 HWUI context/首帧未通。

## 下一主攻

编解码构建可继续复用，主线回到 guest EGL window producer：真实 BufferQueue dequeue 的 handle，经现有认证与 backing/lease 校验后绑定可作 GPU framebuffer 的 AHB，附 stencil，实际完成绘制后 queue。同步完成可先用 host glFinish，再传 -1 fence。

每 context 的 encoder/decoder、真实 EGL share group、跨线程 current、framebuffer 0 重映射及 EGLImage 桥接仍由我们负责。窗口与 GLES 两项缺口不会因编解码测试通过而自动消失；最终验收仍是原版 Fossify 真实 HWUI 首帧、交互、退出回收。

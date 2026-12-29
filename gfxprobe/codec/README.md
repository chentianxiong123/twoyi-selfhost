# GLES 编解码组件

复用公开 gfxstream 的 `GL2Encoder + GLClientState + GLSharedGroup` 和配对的 generated decoder；自有代码只做 Unix stream、直接宿主 GLES dispatch 与参数/协议边界适配。第三方源码、生成文件和二进制均在 Git 外。

2026-12-29 已完成 **Android arm64 两端共享库完整链接** 和 **本机 Mesa 实际绘制往返**。尚未接入 `localsf` APK，尚未上机验证此组件，不能据此宣布 HWUI 首帧通过。原有 SF/软件 Canvas 运行路径未修改。

## 构建

```sh
cd /home/a1/twoyi-selfhost
python3 gfxprobe/codec/build.py all --run
```

也可单独 `host --run` 或 `ndk`。脚本使用增量 CMake/Ninja，每次最多两个编译任务，并用文件锁阻止脚本多开；不连接 Debian 或手机。

需要 Python 3.11+、CMake 3.22+、Ninja、宿主 C++17 编译器、`protoc 3.21.12`；宿主测试还需 EGL/GLESv2 和软件 Mesa。本机 NDK 为 `28.2.13676358`，Android 产物使用 arm64-v8a / API33 / `c++_shared`。可通过 `--ndk`、`--gfxstream`、`--mesa-include` 指定外部路径。

| 外部输入 | 固定版本/校验 | 默认位置 |
|---|---|---|
| gfxstream | `f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5` | `/mnt/shared/gfxstream` |
| gfxstream 源码包 | SHA256 `d0f4e01af8b7fccb5f316fb31f1c2e1cd3cc4e2c41fc27b7eff711e4d95a496c` | `/mnt/shared/gfxstream-f2a035a.tar.gz` |
| Mesa guest IOStream.h | SHA256 `6e215b288e62ce7f9fd8d3ca629e9c7696b894db48dd56cc5cac56561feb41eb` | `/mnt/shared/mesa-iostream/include/gfxstream/guest/IOStream.h` |
| protobuf | 官方 v21.12 源码包，SHA256 `22fdaf641b31655d4b2297f9981fa5203b2866f8332d3c6333f6b0107bb320de` | `~/.cache/android-container/codec/protobuf-v21.12.tar.gz` |

gfxstream 可从 [固定 commit](https://github.com/google/gfxstream/tree/f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5) 检出；脚本核对 Git HEAD 与已跟踪修改。无 `.git` 的解包树则核对固定源码包 SHA 和相关源码/头文件内容。protobuf 源码包来自 `https://codeload.github.com/protocolbuffers/protobuf/tar.gz/refs/tags/v21.12`。Mesa 头来自独立调研的外部素材，本轮仅固定其内容 SHA；未确认下载时的 Mesa commit，不将 gfxstream 的 Mesa pin 冒称为该文件来源。

明确采用 **真实 protobuf-lite**：分别编译 host / Android 的 `libprotobuf-lite.a`，以同版宿主 protoc 的 `--cpp_out=lite` 生成 `ProgramBinary.pb.{h,cc}`。不采用调研草稿的手写 protobuf 替代品。只构建 lite target，未构建 protoc、完整 gfxstream 引擎或 AOSP。

上游文件不改动。独立编译需要给 `GLSharedGroup.cpp` 预包含 `<cstring>`；guest Tracing 实现本身为空，本地 `compat/include/cutils/trace.h` 只提供它使用的 tag 宏。logging 源码只编译一次。

所有产物在忽略目录 `gfxprobe/out/codec/`：

- `host/codec_roundtrip`、`host/codec_protocol_test`。
- `ndk/libcontainer_gles2_guest.so`、`ndk/libcontainer_gles2_host.so`，以及供后续内嵌链接的静态目标。
- 各自的 `generated/` 保存匹配版本的 proto 与自有 wrapper 生成结果。

两个 Android 共享库均启用 `--no-undefined`。guest 的 ELF NEEDED 不含 protobuf 动态库、EGL/GLES、qemu/goldfish 或两仪私有图形库；host 使用 Android `libEGL` / `libGLESv2`，两端均需 NDK `libc++_shared.so`。这是链接依赖检查，未验证客体 linker namespace 装载。

## 已跑的测试

`--run` 顺序执行正常传输、每次最多写 37 字节的分片传输，以及协议边界测试。两次绘制均强制 `LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless`，不使用 RX580。

真实调用链：`GL2Encoder -> GuestUnixStream -> AF_UNIX SOCK_STREAM -> serveDecoder -> generated gles2_dec -> DirectGles2Decoder -> 当前线程真实 EGL/GLES context`。测试创建两个线程，不含 `gl2_entry.cpp`，避免其 guest GL 导出覆盖宿主 native GL；Android guest 共享库另行编译并链接该 entry 文件。

像素判据包括：VBO 前缀 16 字节和 IBO 前缀 4 字节的索引绘制、红色纹理的绿色子更新、RGBA FBO 与真实 stencil renderbuffer、stencil 不匹配拒绝绘制及匹配后 client arrays/client indices 绘制。另上传并读回 256×256 纹理，命令包 262188 字节，大于 64KiB staging buffer。每轮 125 包，完整消费。

测试先从实际宿主 context 获取 ES2 caps；扩展集合为空。没有沿用草稿里的假扩展或硬编码纹理上限。当前上游 client state 固定使用 16 个 attribute，测试要求宿主实际至少支持 16 个。

协议测试覆盖：正常 EOF、半个 header、半个 payload、长度不足/超限、未知 opcode、raw pointer opcode、未经桥接的 EGLImage、未开放的 ES3 opcode、缺失 native 函数及 callback。全部通过。断包/写回错误返回失败；测试的所有普通失败路径均关闭连接并 join 工作线程。

## 接入边界

`serveDecoder` 不创建窗口和 EGL context；调用者必须先认证连接，并在同一线程 make-current 正确的真实 context。每个 context 使用独立 decoder 和 client-array 存储。生成的 109 个 callback wrapper 有空函数保护；预检只开放 143 个 ES2/helper opcode，拒绝尚未适配的扩展、外部句柄和 raw pointer 路径。这不是完整 ES3/扩展支持或已完成的恶意输入安全审计。

`GuestUnixStream` 与 `HostUnixStream` 均借用 fd，不关闭它。`commitBuffer` 成功返回 0；同步读回只有在 `< 0` 时失败。传输按 8 字节 `[opcode, packetLen]` 聚合完整包，最大 64MiB，不依赖 recv/flush 边界。

后续主线仍需完成：

1. 在 guest EGL 驱动创建每-context encoder/state，注册 `gl2_client_context_t::setContextAccessor`；host 建立对应 context/decoder。共享 context 必须同时共享 `GLSharedGroup` 和真实 host EGL share group；跨线程 current 需互斥。
2. 保留现有 PID/starttime、SO_PEERCRED、FD/backing/lease 校验，在明确协商后的独立 stream 上使用配对 codec；不能向旧镜像编码器或现有 render_wire 直接发送这些包。测试 caps handshake 也不是生产协议。
3. `eglCreateWindowSurface -> dequeue -> 已登记 GPU AHB -> 宿主 FBO color+stencil -> glFinish 确认 -> queue(-1)`，包括 cancel、resize 和退出回收。guest framebuffer 0 需映射到当前窗口目标。
4. EGLImage/AHB 导入、真实 EGLConfig、扩展/caps 与窗口协议单独桥接；不转发 guest 指针或两仪私有 color-buffer ID。

完成标准仍是原版 Fossify 在真实 AMS/Zygote/WMS 系统路径启用 HWUI 后的首帧、交互与退出回收。

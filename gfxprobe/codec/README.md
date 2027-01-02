# GLES 编解码组件

2027-01-02：[WebView真实硬件绘制](../../docs/2027-01-02-m5-webview-texture-images.md)已通过。新增纹理EGLImage的创建/ticket/跨context导入/销毁与源独立寿命；宿主能力确认后声明EGL_KHR_gl_texture_2D_image。真实EGL像素、mipmap与权限/寿命测试、NDK两端链接通过；真机201次OnDrawHardware，诊断三轮及生产三轮分别通过，原偶发点击问题仍未宣称根治。当前产物见out/texture-image/。下方为历史记录及通用构建说明。

2027-01-01：[ColorFade窗口截图导入](../../docs/2027-01-01-m5-colorfade-window-image.md)已在客体三轮熄屏/唤醒与自然闲置恢复通过。APP_GPU_IMAGE接受经登记backing/lease校验的window槽，并补齐纹理、renderbuffer、共享context和FBO附件的backing保活；原分配预算不变。新增真实EGL/decoder/pipe lease生命周期回归；普通storage重定义保守保留上次导入到对象删除/重导入/group退出。当前手机候选在out/colorfade/；下方为历史记录和通用构建说明。

复用公开 gfxstream 的 `GL2Encoder + GLClientState + GLSharedGroup` 和配对的 generated decoder；自有代码只做 Unix stream、直接宿主 GLES dispatch 与参数/协议边界适配。第三方源码、生成文件和二进制均在 Git 外。

2026-12-30 当前主场景已转向原版 WebMonkey 与客体原版 WebView。修复 `eglMakeCurrent` 在同线程切换 context 时错误拒绝旧 context 所持 surface 的问题，保留其他线程的占用检查和原同步/解绑流程。真机本地 HTTP 网页的文字/CSS、JavaScript、Canvas、链接、BACK 与连续滚动通过；5 个 context、HWC167 帧，主窗口 codec122 帧。外网仍报 DNS 解析失败，HTTPS 未验证；下一步集中联网与文本输入。此次没有全面验收任意跨线程 current/share 组合，也未重跑未改动的整套 codec。见[浏览器里程碑](../../docs/2026-12-30-m5-browser.md)。

2026-12-29 已完成 Android arm64 链接、本机真实像素往返，以及 **marble 真机原版 Fossify 的 HWUI 首帧、菜单、设置、`7+8=15`、BACK 和退出回收**。应用 codec 完成 188 帧 / 20,952 个 GLES 包；14 个客体 PID 全部回收。见 [HWUI 里程碑](../../docs/2026-12-29-m5-hwui.md)。默认入口继续软件 Canvas，HWUI 显式开启。

2026-12-30 已通过原版 Material Files 1.7.5 的 **30 张硬件图片缩略图与连续滚动**：上传 context 经 `GL_TEXTURE_2D` 写入登记 AHB，渲染 context 经 `GL_TEXTURE_EXTERNAL_OES` 读取同一 backing，真实 HWUI/SF 上屏。新增受限 EGLImage 桥和同步完成的 KHR fence；后台恢复与书签跨冷启动保留也已验证。修改后的 Fossify 全轮、180 帧固定窗口/触控和本机 codec/协议回归全部通过。首页可保存 HWUI 试用选择；默认仍为软件 Canvas。见 [场景与图片里程碑](../../docs/2026-12-30-m5-scene-persistence.md)。

后续同日已通客体真实权限授权、系统选择器和原版图片查看器；1536×1024、4096×3072 图片实际显示。位图每边上限4096，原64MiB登记backing预算保留；4K AHB为48MiB，最终峰值58,490,880B。4K双击放大尚未确认；本轮没有新增第三方依赖，也未重跑上述未改动的整套codec/固定窗口回归。最终会话HWC297帧、55输入、15客体PID回收，详见同一里程碑。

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
| gfxstream 源码包 | SHA256 `d0f4e01af8b7fccb5f316fb31f1c2e1cd3cc4e2c41fc27b7eff711e4d95a496c` | `~/.cache/android-container/codec/gfxstream-f2a035a.tar.gz`（兼容 `/mnt/shared/` 下同名文件） |
| Mesa guest IOStream.h | SHA256 `6e215b288e62ce7f9fd8d3ca629e9c7696b894db48dd56cc5cac56561feb41eb` | `/mnt/shared/mesa-iostream/include/gfxstream/guest/IOStream.h` |
| protobuf | 官方 v21.12 源码包，SHA256 `22fdaf641b31655d4b2297f9981fa5203b2866f8332d3c6333f6b0107bb320de` | `~/.cache/android-container/codec/protobuf-v21.12.tar.gz` |

gfxstream 可从 [固定 commit](https://github.com/google/gfxstream/tree/f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5) 检出；脚本核对 Git HEAD 与已跟踪修改。无 `.git` 的解包树则核对[固定源码包](https://codeload.github.com/google/gfxstream/tar.gz/f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5) SHA 和相关源码/头文件内容。protobuf 源码包来自 `https://codeload.github.com/protocolbuffers/protobuf/tar.gz/refs/tags/v21.12`。Mesa 头来自独立调研的外部素材，本轮仅固定其内容 SHA；未确认下载时的 Mesa commit，不将 gfxstream 的 Mesa pin 冒称为该文件来源。

明确采用 **真实 protobuf-lite**：分别编译 host / Android 的 `libprotobuf-lite.a`，以同版宿主 protoc 的 `--cpp_out=lite` 生成 `ProgramBinary.pb.{h,cc}`。不采用调研草稿的手写 protobuf 替代品。只构建 lite target，未构建 protoc、完整 gfxstream 引擎或 AOSP。

上游文件不改动。独立编译需要给 `GLSharedGroup.cpp` 预包含 `<cstring>`；guest Tracing 实现本身为空，本地 `compat/include/cutils/trace.h` 只提供它使用的 tag 宏。logging 源码只编译一次。

所有产物在忽略目录 `gfxprobe/out/codec/`：

- `host/codec_roundtrip`、`host/codec_protocol_test`。
- `ndk/libGLES_codec.so`、`ndk/libcontainer_gles2_host.so`，以及供后续内嵌链接的静态目标。
- 各自的 `generated/` 保存匹配版本的 proto 与自有 wrapper 生成结果。

两个 Android 共享库均启用 `--no-undefined`。guest 的 ELF NEEDED 不含 protobuf 动态库、EGL/GLES、qemu/goldfish 或两仪私有图形库；host 使用 Android `libEGL` / `libGLESv2`，两端均需 NDK `libc++_shared.so`。客体 vendor namespace 装载已在上述真机 HWUI 链路通过；打包会提供匹配的 NDK libc++。

## 已跑的测试

`--run` 顺序执行正常传输、每次最多写 37 字节的分片传输，以及协议边界测试。两次绘制均强制 `LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless`，不使用 RX580。

真实调用链：`GL2Encoder -> GuestUnixStream -> AF_UNIX SOCK_STREAM -> serveDecoder -> generated gles2_dec -> DirectGles2Decoder -> 当前线程真实 EGL/GLES context`。测试创建两个线程，不含 `gl2_entry.cpp`，避免其 guest GL 导出覆盖宿主 native GL；Android guest 共享库另行编译并链接该 entry 文件。

像素判据包括：VBO 前缀 16 字节和 IBO 前缀 4 字节的索引绘制、红色纹理的绿色子更新、RGBA FBO 与真实 stencil renderbuffer、stencil 不匹配拒绝绘制及匹配后 client arrays/client indices 绘制。另上传并读回 256×256 纹理，命令包 262188 字节，大于 64KiB staging buffer。另验证 guest framebuffer 0 映射到宿主非零窗口 FBO，实际清屏像素正确；每轮 128 包，完整消费。

测试先从实际宿主 context 获取 ES2 caps；扩展集合为空。没有沿用草稿里的假扩展或硬编码纹理上限。当前上游 client state 固定使用 16 个 attribute，测试要求宿主实际至少支持 16 个。

协议测试覆盖：正常 EOF、半个 header、半个 payload、长度不足/超限、未知 opcode、raw pointer opcode、未经桥接的 EGLImage、未开放的 ES3 opcode、缺失 native 函数及 callback。全部通过。断包/写回错误返回失败；测试的所有普通失败路径均关闭连接并 join 工作线程。

## 接入边界

`serveDecoder` 不创建窗口和 EGL context；调用者必须先认证连接，并在同一线程 make-current 正确的真实 context。每个 context 使用独立 decoder 和 client-array 存储。生成的 109 个 callback wrapper 有空函数保护；预检只开放 143 个 ES2/helper opcode，拒绝尚未适配的扩展、外部句柄和 raw pointer 路径。这不是完整 ES3/扩展支持或已完成的恶意输入安全审计。

`GuestUnixStream` 与 `HostUnixStream` 均借用 fd，不关闭它。`commitBuffer` 成功返回 0；同步读回只有在 `< 0` 时失败。传输按 8 字节 `[opcode, packetLen]` 聚合完整包，最大 64MiB，不依赖 recv/flush 边界。

已接入的应用路径位于 `src/guest_egl.cpp` 与 `src/app_host.cpp`：

1. 每 context 独立 encoder/state/decoder 与 TLS current，share context 共享 GLSharedGroup 和真实 host EGL share group。线程归属检查禁止同时 current。Fossify 使用一个 context；Material Files 已实测上传与渲染两个 context 的 EGLImage 共享存储，尚未全面覆盖任意跨线程 current/share group 组合。
2. SO_PEERCRED + PID/starttime 认证控制连接，交接独立 SOCK_STREAM；窗口 bind 校验 BufferInfo、登记 backing 和 lease writer，并持独立 AHB/lease 引用。
3. BufferQueue dequeue → 等待 acquire → 已登记 GPU AHB → host color FBO + stencil8 → 同步 codec barrier → 合并的 APP_GPU_POST（host finish + 解绑 + ack）→ queue(-1)。按能力位协商，旧 host 回退 FINISH/UNBIND；提交/解绑阶段的往返由4次减至2次，GPU完成后才交出缓冲。framebuffer0 重映射保留 guest 查询语义；FLIP_V 随 buffer 交给 SF。
4. SF 继续使用独立 `libGLES_sf.so`。薄 `libGLES_container.so` 选择 SF 或应用驱动；未重用两仪私有图形协议。
5. texture-only 硬件位图有独立 128 槽 AHB 池，不占窗口槽；仅 RGBA/RGBX、每边至多4096，登记线性 backing 总预算 64MiB。句柄携带 dma-buf 与 lease writer；每次分配按 lease 关闭状态回收，会话结束清理。达到预算或槽位上限返回分配失败。
6. `APP_GPU_IMAGE` 在控制通道传 BufferInfo、GL 对象名和两个 FD，宿主核对登记 backing 与 lease 身份，再对原生 EGLImage 绑定纹理存储。guest 指针不出进程；原 codec 的 raw EGLImage opcode 继续拒绝。公开 encoder 处理 external sampler 到 2D 的映射，宿主临时切换目标纹理后恢复原绑定。

真机公开 ES2、经宿主能力确认的 `GL_OES_rgb8_rgba8`，以及受限登记位图路径的 `GL_OES_EGL_image / GL_OES_EGL_image_external`。EGLImage 的 2D 上传与 external 采样已真机验证；renderbuffer 入口已接入但未单独验收。EGL 的 `KHR_fence_sync` 在真实 host glFinish 往返完成后才创建已 signaled 对象，为同步实现；不导出 native fence FD。本机 codec 测试仍故意使用空扩展集合。ES3、异步 native fence、任意 AHB/YUV、damage/buffer age 尚未支持，不将受限 RGBA 位图路径等同于完整扩展兼容。

真机复跑：在 `gfxprobe/` 构建/投放当前 system ZIP 与宿主后运行 `python3 tests/local_sf/system_ui.py 192.168.31.124:5555 --fossify --hwui`。脚本核对实际显示、原 APK SHA、原应用 SQLite、输入、域/父进程与退出回收；只写手机 `/data`。

# 系统合成场景与冷启动数据保留（2026-12-30）

本轮沿已通的原版 Fossify HWUI 链，扩展到官方原版 Material Files 1.7.5，完成 **30 张硬件图片缩略图显示与连续滚动、主窗口与弹窗合成、后台恢复和书签跨冷启动保留**。原版应用由真实 PMS/AMS/Zygote/WMS 启动，经过原版 HWUI、公开 gfxstream encoder、自研 socket/decoder、宿主 AHB/GLES 与客体 SurfaceFlinger 实际上屏。单图查看和大图仍未验收。

## 已实现和已检查

- 首页增加“硬件加速（试用）”选项，保存到宿主自身偏好；桌面和应用列表的普通系统启动均读取该选择。默认仍为软件 Canvas，显式 Intent 参数可覆盖。本轮已实际点击首页开关、验证偏好保存，并从普通首页应用入口启动 HWUI。
- 正式系统工作树为 `files/b`：重建 runtime，保留整个客体 `data` 和 `storage`；只清列举的会话启动 payload、导入暂存、启动包名和渲染标记。配置种子仅在文件不存在时写入。
- 自动交互检查的 `verify=true` 和无界面仪器使用独立 `files/b-test`，每次清理测试状态，不擦正式工作树。`system.py`、`system_ui.py` 已同步路径。
- 导入 APK 与 PMS 当前安装包 SHA256 一致时跳过重装；新包或字节有变更仍走真实 PackageInstaller，保留签名检查。手机多次冷启动保持相同安装路径和 UID：Material Files 为 10010，Fossify 为 10011。
- 为客体创建 `/sdcard → storage/emulated/0` 相对链接；内容仍在宿主私有 `/data`。测试图像与目录在切回无夹具的 canonical ZIP 后仍保留。
- `GuestFilesTest` 在本机 JVM 检查两次刷新、应用数据/PMS/共享存储保留、runtime 替换、测试目录隔离和删除不跟随符号链接，已通过。
- 通过 Material Files 自身菜单保存的书签跨多次完整宿主安装、客体冷启动保留，前后偏好文件 SHA256 均为 `aa7bbee051f12f63f549f5b7efa451c1c4a5c7711d5ec41e895944f5bc9dab25`。隔离 `b-test` 回归后正式 `b` 的该文件字节仍未变。验收范围为本轮书签与配置，不推广为所有应用数据兼容。

## Material Files 暴露并处理的图形缺口

原 APK 未改写：

```text
来源 https://github.com/zhanghai/MaterialFiles/releases/download/v1.7.5/app-release-fdroid.apk
包名 me.zhanghai.android.files
SHA256 2fe900bf43d725b655008d438f5ca46d0da0f301e3784403b5b96c3fc2df6e8a
```

真实 PackageInstaller 安装、AMS/Zygote 启动、公开 GLES encoder ES2/stencil8、480×800 主窗口和带边距的小弹窗均已实际运行。

1. 原校验器将“只有局部窗口参与”的合成结果套用全屏源像素相等条件。WMS 还可能添加纯色遮罩、alpha、crop、transform，即使只有一个纹理源也不能据此证明 identity blit。现在系统模式检查完整已封存目标、FD/backing、槽位、帧号、fence 与实际屏幕场景；固定图形夹具继续保留源像素相等检查。**系统模式已不再宣称逐帧输出等于某一张源窗口。**
2. 关闭真实 PermissionController 通知权限弹窗时，SF 会向额外离屏缓冲绘制。旧驱动尝试 READ_PIXELS 后失败。增加 SF 专用 `BIND_WINDOW_TARGET / SEAL_WINDOW_TARGET`：只接受已登记 GPU AHB，核对布局、backing FD、当前纹理及 FBO 附件，pin 住槽位，真实 glFinish 后完成；没有放行 READ_PIXELS。日志已记录 `SF offscreen completed ... size=480x800`。
3. 离屏绘制也会导入纹理，但 HWC 可能同时复用上次的显示目标。旧代码按导入计数决定是否需要新 sealed target，错误拒绝了合法缓存帧。现在 HWC 按目标自身 sealed/cached 状态选择路径，缓存仍核对原哈希，保留帧号、槽位、绘制状态和不可覆盖当前可见缓冲的检查。

此前轮次越过通知权限弹窗退出，实际呈现超过 600 帧，暴露上述系统合成问题。随后沿真实硬件位图分配和 EGLImage 路径补齐缩略图能力，验收如下。

## 硬件图片与多 context 里程碑

- gralloc 识别 texture-only 位图，向宿主申请真实 AHB。位图使用独立 128 槽，不占 24 个窗口槽；仅接受 RGBA/RGBX、非零且至多 2048×2048。host 分配 `CPU_WRITE_OFTEN | GPU_SAMPLED_IMAGE | GPU_FRAMEBUFFER`，核对唯一线性 backing，并以 64MiB 登记线性 backing 总预算约束分配；槽位或预算耗尽返回分配失败。
- 句柄携带已登记 dma-buf 与 lease 管道写端。分配时按 lease 关闭状态回收登记与 AHB，会话结束清理；不将位图降级到软件 panel 或绕过 DMA_BUF 同步。
- guest EGLImage 在进程内保留复制的 dma-buf/lease FD。`APP_GPU_IMAGE` 控制请求仅发送 BufferInfo、GL 对象名与 FD；host 核对 backing 设备号/inode、布局、lease 身份和写端权限后，创建原生 EGLImage 并导入当前 context 的对象。原 codec 的 raw EGLImage opcode 继续拒绝，guest 内存指针不跨进程。
- 修正创建 context 时 `info()` 回复字段覆盖请求 `share_id` 的问题。每 context 保有独立 encoder/state/decoder，share group 和 TLS/current 延用现有实现。
- 公开 encoder 处理 external sampler 到 2D 的映射；host 导入时临时绑定指定纹理并恢复原绑定。原生 EGLImage 销毁后由 GL sibling 保留 backing。已实测上传 context2 的 `GL_TEXTURE_2D` 与渲染 context1 的 `GL_TEXTURE_EXTERNAL_OES` 访问同一 AHB；后续滚动也创建了新的上传 context。renderbuffer 接口已接入但未单独验收，任意跨线程 current/share group 组合尚未全面覆盖。
- 能力依据实际宿主扩展/入口检查开放。`KHR_fence_sync` 在真实 host glFinish 往返完成后创建已 signaled 对象，是同步实现；尚无异步 native fence FD 导出。

真机 marble / Android13 / Adreno725、普通 `untrusted_app` 域验收：

| 场景 | 实际结果 |
|---|---|
| Pictures 图片列表 | 30 张自绘 PNG 显示真实缩略图，连续滚动到 sample-30 |
| 窗口合成 | 主窗口、权限说明 Dialog、菜单、文件菜单、浮动创建菜单实际显示 |
| 后台恢复 | HOME 后 reorder 自家 MainActivity；guest PID8440/starttime13296283 前后一致，客体 viewport 像素完全一致 |
| 冷启动数据 | 书签通过应用自身菜单保存，多次完整安装/冷启后文件 SHA 不变 |
| 本轮图片统计 | HWC frame0..442，共443帧；30次 bitmap loan；峰值登记池线性 backing 768000B |
| 错误检查 | 本轮未见 codec reject、hardware bitmap allocation failure、Skia EGLImage failure 或 FATAL/ANR |

768000B 仅为该池登记线性 backing 的统计，不代表全部 GPU 内存。后台恢复和窗口验收限于表中具体场景，不宣称任意多窗口/应用兼容。

单图/“Open with”仍触发应用的所有文件访问权限提示；切片缺少 `android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION` 的 Settings Activity。此前该跳转的 ActivityNotFoundException 已保存；本轮在提示处选择 Cancel，没有完成授权或单图查看。下一步补客体内真实权限管理入口，再验证单图和大图。

## 启动失败诊断

阶段 550 的偶发失败尚未定位。新增诊断保留原始未截短异常栈和本进程 Java 线程栈，再调用原 Android uncaught handler，保留崩溃报告/退出/death notification；输入桥失败保存 `data/boot-failure.log`。Zygote child 的诊断安装在 RuntimeInit.commonInit 之后。本轮回归未复现阶段550失败，不能据此宣称修复。

## 修改后的回归

| 回归 | 结果 | 原始记录（ignored） |
|---|---|---|
| Fossify HWUI 全轮 | exit0；HOME→主界面/菜单/Settings→`7+8=15`→BACK/HOME→宿主退出；原应用 SQLite 验算，14客体PID全部回收；188应用帧/21433 codec包/601控制/HWC292帧/19输入 | `gfxprobe/out/local/bitmap-fossify-regression.log`、`system-ui-20261230-133634/` |
| 固定窗口/触控夹具 | exit0；180帧像素/顺序/唯一hash通过，7976渲染指令、180imports、3输入槽、5触控动作，7子进程全部回收 | `gfxprobe/out/local/bitmap-fixture-regression.log` |
| 本机 codec/协议 | 正常与37字节分片像素往返通过；VBO/IBO offset、texture subupdate、stencil、client arrays；raw pointer/raw EGLImage/ES3等协议负例继续拒绝 | `gfxprobe/out/local/bitmap-codec-regression.log` |

## 复现和后续验收

```sh
cd /home/a1/twoyi-selfhost/gfxprobe
javac --release 11 -d out/local/files-test tests/local_sf/GuestFiles.java tests/local_sf/GuestFilesTest.java
java -cp out/local/files-test io.androidcontainer.localsf.GuestFilesTest

# 正式 b 数据不被以下 verify 会话清理
python3 tests/local_sf/system_ui.py SERIAL --fossify --hwui
```

当前代码已完成 NDK/Java 构建、完整 APK 安装和上述回归；不需要为文档更新重复上机。输入、截图前必须确认前台为自家 Activity，失焦即停止输入；最后夹具脚本已停止自家宿主，不假设手机仍停在容器。

本轮图片、书签与恢复原始记录：`gfxprobe/out/local/material-followup-20261230/`，其中 `external-thumbnails.png`、`thumbnails-bottom.png`、`before-background.png`、`after-background.png`、`resume-check.json`、`graphics-summary.json` 和前后书签 XML 保存具体结果。此前合成记录：`gfxprobe/out/local/material-scene-20261230/`。第三方源码、APK/ELF、生成代码和原始日志均不入 Git。

本轮安装 APK SHA256 `46fefdfdfd64c22fb5b21e934e6f715c2b648781ae9ba98b42d2397345ab4d9f`；canonical system ZIP SHA256 `31a21a32f01b26b2da086cd25e9c9a08f3e96640832945d1e513144518bb9df8`。canonical ZIP 未追加测试图片；图片在正式 `b` 的持久目录。

仍只操作自家宿主，手机写入全部在 `/data`，未碰 system、宿主设置、su 或 loader/假根线；无需 Debian。Framework/ART/socket Binder 的兼容镜像依赖不变。ES3、任意AHB/YUV、异步native fence、SystemServer HWUI、任务快照与转场特效尚未支持；不能将本轮图片里程碑称为完整 Android 兼容。

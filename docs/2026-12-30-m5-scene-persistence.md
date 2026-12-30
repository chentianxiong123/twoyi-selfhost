# 系统合成场景与冷启动数据保留（2026-12-30）

本轮沿已通的原版 Fossify HWUI 链，扩展到官方原版 Material Files 1.7.5，完成 **30 张硬件图片缩略图显示与连续滚动、主窗口与弹窗合成、后台恢复和书签跨冷启动保留**。后续又补通真实客体权限设置、系统“打开方式”和原版图片查看器，显示 1536×1024、4096×3072 图片。原版应用由真实 PMS/AMS/Zygote/WMS 启动，经过原版 HWUI、公开 gfxstream encoder、自研 socket/decoder、宿主 AHB/GLES 与客体 SurfaceFlinger 实际上屏。大图双击放大尚未确认，不能将显示通过等同于全部手势通过。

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

后续主场景已转向[原版浏览器与多进程 WebView](2026-12-30-m5-browser.md)：本地网页 JavaScript/Canvas/跳转/返回/滚动已通，下一步集中 DNS/联网与文本输入。下文保留图片阶段已验证的范围，4K 双击不再单独扩散任务。

## 硬件图片与多 context 里程碑

- gralloc 识别 texture-only 位图，向宿主申请真实 AHB。位图使用独立 128 槽，不占 24 个窗口槽；仅接受 RGBA/RGBX、非零尺寸，初始上限 2048×2048，后续大图验收提高到每边 4096。host 分配 `CPU_WRITE_OFTEN | GPU_SAMPLED_IMAGE | GPU_FRAMEBUFFER`，核对唯一线性 backing，并以 64MiB 登记线性 backing 总预算约束分配；槽位或预算耗尽返回分配失败。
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

上述缩略图阶段，单图/“Open with”被缺少客体所有文件访问权限设置页阻挡。此断点已由下述后续工作越过，保留历史失败记录，不再将它列为当前阻塞。

## 后续：真实权限、系统选择器和大图查看

新增 `StorageAccessActivity` 到已有客体 HOME，响应标准 `MANAGE_APP_ALL_FILES_ACCESS_PERMISSION` / `package:` Intent。用户显式点击开关后，由自研 `container.storage_access` Binder endpoint 调用真实 AppOps 的 `setUidMode`，授权为 `MODE_ALLOWED`，撤销为 `MODE_ERRORED`。没有修改原 APK、跳过应用权限判断或编辑 AppOps XML。

端点只接受 PMS 认定的预装 HOME 独立 UID；目标须为声明 `MANAGE_EXTERNAL_STORAGE` 的 user0 普通独立 UID 第三方包。查询和设置均检查身份，独立 observer 的两种越权请求实际得到 `EX_SECURITY`。每次修改后调用本地 AppOpsService 原有 `writeState()` / AtomicFile 路径，避免其默认批量写回延迟超过短容器会话。

授权后，原版 Material Files 按自身源码发出 `ACTION_VIEW` / content URI，真实 PMS 选择平台 `ResolverActivity`。此前 Zygote 拒绝所有低于 10000 的 UID，导致 `system:ui` fork 失败。现在仅增加 `uid=gid=1000`、进程名精确为 `system:ui` 的特例；同时将 fork 请求者从“任一 guest UID1000”收紧为初始化时固定的原 SystemServer **PID+内核 starttime**。拒绝 child zygote 和其他低 UID；本轮客体 shell UID2000 仍被拒绝。Linux UID、capabilities、namespace 和 SELinux 均未改变。未做恶意 system:ui 伪造 fork 的独立动态测试，不将源码约束冒称为已通过该负例。

| 场景 | 实际结果 |
|---|---|
| 权限页 | 原版应用跳转、查询 mode3/未允许，显式授权 mode0、撤销 mode2、再次授权 mode0；撤销时 AMS 真实终止应用并在返回后重启 |
| 权限持久化 | 完整更新宿主 APK、客体冷启后不再提示；读取原始 512B AppOps ABX，guest UID10010 / op92 / mode0 仍在 |
| 系统“打开方式” | 原框架 ResolverActivity / `system:ui` 实际启动并显示；手动选原版 Material Files Image viewer / Just once，未伪设 preferred activity |
| 1536×1024 PNG | 原版 ImageViewerActivity 显示四象限网格，早一轮双击放大可见；最终版本预加载同尺寸真实 AHB |
| 4096×3072 PNG | 原尺寸 AHB 50,331,648B，图片实际完整显示、返回列表与切换下一张通过；双击尝试未确认放大，不计通过 |
| 内存预算 | 最终会话登记 backing 峰值 58,490,880B，低于原有 64MiB；该统计不含全部 GPU/应用内存 |
| 最终会话 | HWC 297帧（0..296）、55输入全部 accepted、宿主退出后15个客体PID全部回收；未见 FATAL/ANR、codec reject 或硬件位图分配失败 |

4K 图首次在 2048 上限下触发真实分配失败；扩容后更新了匹配的 guest、codec 和宿主产物，最终会话通过。提高尺寸上限没有提高 64MiB 登记预算，也没有放开格式、FD/backing、lease 或 raw EGLImage 校验。4K 放大未确认可能涉及注入时序/输入桥或应用行为，尚未定位；不能写成已证根因。

非致命缺口仍可见：没有客体 MediaProvider，图片扫描输出 provider 缺失；本轮 content URI 打开仍成功。阶段550偶发失败、异步 native fence、ES3、任意 AHB/YUV、SystemServer 通用 HWUI 和任务转场仍未解决。本轮没有重跑此前已通过且未修改的整套 codec/固定窗口回归；执行了 NDK/Java/完整宿主构建、权限负例和上述真实应用链。

### 本轮参考与复用边界

- [AOSP13 ManageExternalStorageDetails](https://github.com/aosp-mirror/platform_packages_apps_settings/blob/android-13.0.0_r1/src/com/android/settings/applications/appinfo/ManageExternalStorageDetails.java)：核对真实 AppOps 开关语义；本地只实现当前缺少的窄设置入口，没有搬整套 Settings。AppOpsService 源码同时核对了延迟写回和原生持久化方法。
- [Material Files v1.7.5 FileListFragment](https://github.com/zhanghai/MaterialFiles/blob/v1.7.5/app/src/main/java/me/zhanghai/android/files/filelist/FileListFragment.kt) 与 [ImageViewerAdapter](https://github.com/zhanghai/MaterialFiles/blob/v1.7.5/app/src/main/java/me/zhanghai/android/files/viewer/image/ImageViewerAdapter.kt)：确认真正权限判断、content URI/Resolver 路径，以及原尺寸加载和大图子采样选择；原 APK 不改写。
- [Oronix wlgpu_sc.c](https://github.com/qrzbing/oronix/blob/11a2339c2c4fce0225c98dcf965922fe8882317b/app/jni/gpu/wlgpu_sc.c)：已对照 busy 槽、代次、背压和回调释放。它对后续异步同步与寿命管理有参考价值；本轮没有引入其 Wayland 栈或声称已实现其异步释放方案。
- GLES 编码状态继续复用已固定的公开 gfxstream，本轮没有新增第三方运行依赖；窗口/AHB 桥和客体权限入口为本项目自有实现。Framework/ART/socket Binder 的兼容镜像依赖不变。

基础首帧与真实应用主链已越过；权限、组件和具体应用兼容可逐项推进。长期稳定、多窗口/多 context 资源寿命与同步、通用扩展支持仍有难点，不能把剩余工作统称为简单收尾。

本轮忽略目录 `gfxprobe/out/local/image-access-20261230/` 保存授权/撤销截图、`pre-resolver-*` 历史失败、最终 `final-*` 日志、`image-4096-fit.png`、`image-4096-return-list.png`、`appops-after-cold-start.{abx,json}`、`graphics-summary.json`、`exit-check.json`。`image-4096-zoom*.png` 名称仅表示尝试，不能作为放大成功证据。手机已通过自家“退出容器”按钮结束会话。

最终完整宿主 APK SHA256 `5ecf550332a7c18343d51b1d957a0bc79649a6bd2f20c42772ad6883c2a018b4`；system ZIP SHA256 `e3c2c647d8a0e13edd04471a5802f217b3d07fbb199fb901cc8fd4126439b722`。下文旧 SHA 保留为缩略图阶段产物，不代表本次安装。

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

缩略图阶段安装 APK SHA256 `46fefdfdfd64c22fb5b21e934e6f715c2b648781ae9ba98b42d2397345ab4d9f`；canonical system ZIP SHA256 `31a21a32f01b26b2da086cd25e9c9a08f3e96640832945d1e513144518bb9df8`。canonical ZIP 未追加测试图片；图片在正式 `b` 的持久目录。

仍只操作自家宿主，手机写入全部在 `/data`，未碰 system、宿主设置、su 或 loader/假根线；无需 Debian。Framework/ART/socket Binder 的兼容镜像依赖不变。ES3、任意AHB/YUV、异步native fence、SystemServer HWUI、任务快照与转场特效尚未支持；不能将本轮图片里程碑称为完整 Android 兼容。

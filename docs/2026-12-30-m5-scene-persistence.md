# 系统合成场景与冷启动数据保留（2026-12-30）

本轮沿已通的原版 Fossify HWUI 链，扩展到官方原版 Material Files 1.7.5，并把系统模式从每次清空客体数据改为保留安装和用户状态。第二应用的完整验收尚未完成。

## 已实现和已检查

- 首页增加“硬件加速（试用）”选项，保存到宿主自身偏好；桌面和应用列表的普通系统启动均读取该选择。默认仍为软件 Canvas，显式 Intent 参数可覆盖。已编译、安装，首页点击链尚待补验。
- 正式系统工作树为 `files/b`：重建 runtime，保留整个客体 `data` 和 `storage`；只清列举的会话启动 payload、导入暂存、启动包名和渲染标记。配置种子仅在文件不存在时写入。
- 自动交互检查的 `verify=true` 和无界面仪器使用独立 `files/b-test`，每次清理测试状态，不擦正式工作树。`system.py`、`system_ui.py` 已同步路径。
- 导入 APK 与 PMS 当前安装包 SHA256 一致时跳过重装；新包或字节有变更仍走真实 PackageInstaller，保留签名检查。手机多次冷启动已记录相同安装路径和 UID：Material Files 为 10010，Fossify 为 10011。不能将此等同于应用内数据的完整冷启动验收。
- 为客体创建 `/sdcard → storage/emulated/0` 相对链接；内容仍在宿主私有 `/data`。测试图像与目录在切回无夹具的 canonical ZIP 后仍保留。
- `GuestFilesTest` 在本机 JVM 检查两次刷新、应用数据/PMS/共享存储保留、runtime 替换、测试目录隔离和删除不跟随符号链接，已通过。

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

最后一轮已越过通知权限弹窗退出，实际呈现超过 600 帧且应用 codec 未被拒绝。**图片缩略图列表、滚动、应用内多窗口和后台恢复尚未完成验收**，不能把帧计数写成这些场景均通过。之后应用一次点击跳转到切片未提供的 `android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION`，抛出 ActivityNotFoundException；原始栈已保存，这属于缺少客体 Settings 入口，未通过伪造授权绕过。

## 启动失败诊断

阶段 550 的偶发失败尚未定位。新增诊断保留原始未截短异常栈和本进程 Java 线程栈，再调用原 Android uncaught handler，保留崩溃报告/退出/death notification；输入桥失败保存 `data/boot-failure.log`。Zygote child 的诊断安装在 RuntimeInit.commonInit 之后。补诊断后的 Fossify HWUI 整轮已通过，193 应用帧、21,726 包、HWC290帧、19输入、14客体PID回收；该轮没有复现阶段550失败。

## 复现和后续验收

```sh
cd /home/a1/twoyi-selfhost/gfxprobe
javac --release 11 -d out/local/files-test tests/local_sf/GuestFiles.java tests/local_sf/GuestFilesTest.java
java -cp out/local/files-test io.androidcontainer.localsf.GuestFilesTest

# 正式 b 数据不被以下 verify 会话清理
python3 tests/local_sf/system_ui.py SERIAL --fossify --hwui
```

当前代码已完成 NDK/Java 构建、完整 APK 安装，本机 codec 正常/37字节分片像素往返与协议边界检查通过。加入第二应用修正后的 Fossify 整轮回归、首页实际点击及应用内数据跨冷启动验收仍待补测。手机切到其他应用后已停止前台操作，等待用户确认可用时间。

本机原始日志/截图：`gfxprobe/out/local/material-scene-20261230/`；补诊断 Fossify 通过记录：`gfxprobe/out/local/system-ui-20261229-220539/`。第三方源码、APK/ELF、生成代码和原始日志均不入 Git。

本轮安装 APK SHA256 `a1657f3a9459c95a02eb78c60dad59d77e9b4fd2a2febfd3e3bf8fdccfe54e06`；canonical system ZIP SHA256 `675cb8d3e2d1a30385bf18821595cc216291f5f07d1b6db18c23805330858656`。

仍只操作自家宿主，手机写入全部在 `/data`，未碰 system、宿主设置、su 或 loader/假根线；无需 Debian。Framework/ART/socket Binder 的兼容镜像依赖不变，ES3/EGLImage/异步 fence/SystemServer HWUI 未新增验收。

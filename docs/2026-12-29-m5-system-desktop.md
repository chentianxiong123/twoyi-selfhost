# M5：真实 Android 系统桌面与原版第三方 APK

2026-12-29，marble / Android 13 / Adreno 725。手机上的唯一宿主仍为
`io.androidcontainer.localsf`；所有手机写入仅在 `/data`，应用没有 su 授权，
实查 SELinux 为 Enforcing。假根线及 loader_shim 未改，不依赖 Debian。

## 最新：原版 Fossify 真实系统闭环

宿主私有应用库 → 客体真实 PackageInstaller 安装 → HOME 更新 → AMS/Zygote
启动原版 Fossify 1.4.0 → 菜单 → 设置 → 计算 `7+8=15` → BACK 返回 HOME →
宿主退出回收全部 14 个客体进程，完整回归 exit 0（278 帧，19 条输入全部 accepted）。
安装后的 base.apk 与原包 SHA256 完全一致，原应用 SQLite history 表保存
`('7+8', '15')`。另外实测宿主首页点 org.fossify.math 自动进入同一系统路径，
可见 MainActivity；退出回收 14 个客体 PID。

目标 APK、manifest、framework/JAR 均未改写。父 Zygote 在 specialization
之前关闭 ThreadedRenderer，让应用使用软件 Canvas；SF 仍通过宿主 GPU 合成。
这解决了原版应用默认启用硬件加速后因缺独立 AC_RENDER_FD 而启动失败的问题，
**没有完成应用端 HWUI**。下一主攻点是独立应用渲染通道与缓冲共享。

[原版应用真机记录](../gfxprobe/evidence/2026-12-29-marble-system-fossify.txt) ·
[原应用显示 15 的实屏](../gfxprobe/evidence/2026-12-29-marble-system-fossify.webp)

复跑（gfxprobe/，当前宿主与 ZIP 已部署）：

```sh
python3 -u tests/local_sf/system_ui.py 192.168.31.124:5555 --staged --fossify
```

宿主私有 `files/apps` 中的原包每次系统启动时通过真实 PackageInstaller 安装，
系统 ZIP 存在时宿主应用列表也走同一路径。应用库保留，但 `files/b` 每次重建，
系统模式的应用数据尚未跨冷启动保留。以下保留本日较早的自研计算器里程碑。

### HWUI 后续：独立连接已接通，窗口接口尚未完成

开发入口增加 `--ez hwui true`，普通启动继续使用已通过的软件 Canvas。
应用在 Zygote specialization 后自行连接客体私有 `app_gpu` socket；
宿主按 SO_PEERCRED 与 PID+starttime 身份表验证来者，为各连接分配独立线程，
EGL 状态和 GLES 客户端数组均按线程分离，最多 8 个连接，退出统一回收。
SF 原通道与显示目标不能从应用端点操作。

直接使用原版 Fossify 的真实 AMS/Zygote 启动实测：guest UID10010 / Linux UID10227
的应用 PID4595 已连接，真实宿主 EGL 初始化返回成功，完成 21 条请求后
在 HWUI 创建 context 时报告 `EGL_BAD_MATCH`，应用未完成硬件绘制。
对照 AOSP Android 13 EglManager：其窗口配置要求 WINDOW_BIT 和 stencil；
当前驱动只提供 SF 使用的 PBUFFER 配置，也没有应用的 window surface /
dequeue / queue GPU 生产路径。下一步集中补齐这一接口及 Skia 所需 GLES，
不能通过只改能力声明或打开硬件加速开关来宣称完成。

退出该开发会话后全部 14 个客体 PID 回收。
加入新原生通道后的普通路径完整回归仍 exit 0：270 帧、19 条输入、原版应用
菜单/设置/计算/返回全部通过，退出回收 14 PID；手机最终保留普通配置并停止客体。
[HWUI 连接检查点与复现](../gfxprobe/evidence/2026-12-29-marble-app-gpu-channel.txt)。

## 此前自研计算器里程碑

真实客体 PMS/AMS/Zygote/WMS 启动自研 HOME；SurfaceFlinger 经宿主 GPU 和
SurfaceControl 将它显示到手机屏幕。点桌面的 Calculator 后，真实 Zygote
派生计算器进程，AMS 启动其标准 Activity。实际触摸完成 `7 + 8 = 15`，
屏幕显示 15，客体 SharedPreferences 同时保存结果与算式。返回键恢复 HOME，
点击宿主“退出容器”结束会话；已确认本轮 14 个客体 PID 全部回收。

这条路径运行真实 SystemServer，输入经过真实 InputManager/InputDispatcher，
与此前图形专用启动器的直接 View 分发不同。

[真机输出与环境边界](../gfxprobe/evidence/2026-12-29-marble-system-desktop.txt) ·
[计算结果实屏](../gfxprobe/evidence/2026-12-29-marble-system-calculator.webp) ·
[可复跑交互检查](../gfxprobe/tests/local_sf/system_ui.py)

整理后的完整自动回归 exit 0：178 次实际呈现、13 条输入步骤全部被接受，
14 个客体 PID 全部回收。此前脚本的异步广播检查已改为等待实际接收，
最终版本完整重跑通过。

## 改动与故障定位

- 宿主增加可见系统会话，仍使用固定私有 `files/b` 与 `local-system.zip`；
  显示可以脱离会话，返回键转发给客体，退出按钮销毁会话。
- 继承的 SOCK_SEQPACKET 通道按完整 16 字节消息传入 SystemServer。
  InputBridge 构造 MotionEvent 或 BACK KeyEvent，调用真实输入注入接口，等待事件处理结束。
  DOWN/BACK 前调用 WMS 的 `syncInputTransactions(true)`，刷新真实输入窗口。
- 首次 HOME 帧可能早于 SF 完成启动并接上 inputflinger。仅有可见帧时，
  InputDispatcher 仍可能没有任何输入窗口。现在必须同时收到客体启动完成、
  输入窗口同步后的 ready 消息，以及宿主实际呈现，才移除加载遮罩。
- 原默认转场截取 1×800 窗口边缘，随后进入
  `SurfaceAnimationRunner.doCreateExtensionSurface → Surface.lockHardwareCanvas`。
  匹配镜像 DEX 确认它要求 SystemServer 的独立 HWUI 通道，此切片尚未提供。
  InputBridge 使用现有 `mDisableTransitionAnimation` 配置关闭转场，另通过
  WMS 的 `setTaskSnapshotEnabled(false)` 关闭任务缩略图。真实启动、窗口、
  返回栈和输入继续由原系统服务负责，framework/JAR 无改动。
- 可见会话持有客体亮屏锁，避免虚拟屏幕超时走入同样未支持的显示特效。
  宿主仅用当前 Activity 的亮屏标志，未修改手机系统设置。
- 宿主会话日志直接记录协议拒绝和失败位置；输入启动有超时，桥线程退出会关闭通道。
  临时放行 READ_PIXELS 的定位代码已撤回，最终交互不需要像素读回构图。

## 复现

在 `gfxprobe/` 中，使用本机只读参考镜像：

```sh
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/pack.py "$root" --system
python3 -u tests/local_sf/system_ui.py 192.168.31.124:5555 --install
```

脚本完整更新宿主、投放私有系统 ZIP，然后冷启动；不会卸载或清除宿主数据。
它检查真实启动、实屏帧、算式落盘、普通应用域、Zygote 父子关系、全部输入被接受、
返回 HOME 和全部客体 PID 回收。截图与完整现场保存在忽略入库的
`out/local/system-ui-时间/`。退出按钮坐标检查针对当前 marble 竖屏布局。
使用已部署 ZIP 可加 `--staged`；已安装当前宿主可省略 `--install`。

手动使用：宿主首页点“启动 Android 桌面”。该按钮仅在系统 ZIP 已投放后出现。

## 当前边界与下一步

已证明自研 HOME、自研计算器和原版 Fossify 的真实系统交互闭环。普通应用域内运行并不
提供独立 Linux UID 隔离；framework、ART 和定制 socket Binder 仍来自兼容镜像。
应用采用软件 Canvas，SF 使用宿主 GPU 合成；SystemServer/应用端 HWUI、SystemUI、
任务快照和转场特效未完成。部分非致命系统依赖仍缺失，不代表任意 APK 已兼容。

系统入口每次重建 `files/b`，系统数据尚未跨冷启动保留；此前图形专用模式的
`files/r/data/user` 数据保留逻辑未变。下一主线是在相同真实 PMS/AMS/Zygote
路径补齐应用端独立 HWUI 通道及实际需要的图形接口。

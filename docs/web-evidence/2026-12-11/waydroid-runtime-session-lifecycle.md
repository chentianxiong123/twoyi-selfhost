# Waydroid 生命周期对照：容器 RUNNING 不等于 Android 可交互

核对日期：2026-12-11。核对 Waydroid 固定提交 a1a1936a7ed74e1537deeb3420302997869d8a4d（2026-11-15）中的容器启动、session manager 和 LXC helper；仅作为同内核 Android 容器的架构对照，不把它视作可直接移植到手机 App 的底座。

## 固定一手源码

- [lxc.py](https://github.com/waydroid/waydroid/blob/a1a1936a7ed74e1537deeb3420302997869d8a4d/tools/helpers/lxc.py)：start 执行 lxc-start，容器 init 命令为 /init，再轮询 lxc-info 最多约 10 秒直到状态 RUNNING。
- [container_manager.py](https://github.com/waydroid/waydroid/blob/a1a1936a7ed74e1537deeb3420302997869d8a4d/tools/actions/container_manager.py)：Start 准备宿主驱动、网络、会话 LXC 配置、mount Android rootfs、设定协议版本后启动 LXC 和 hardware manager。Stop 的 quit_session 参数只控制是否向 session 进程发送终止信号；stop() 本身会 lxc-stop。
- [session_manager.py](https://github.com/waydroid/waydroid/blob/a1a1936a7ed74e1537deeb3420302997869d8a4d/tools/actions/session_manager.py)：桌面 session 单独负责 Wayland 展示/输入集成；其 Stop 和 disconnect handler 调用 stop_container(quit_session=False)，再通过 D-Bus 请求 Container Manager Stop。
- [Waydroid Debian man page](https://manpages.debian.org/testing/waydroid/waydroid.1.en.html)：解释 Image、Container、Session 三种对象，并称停止 session 后 container may continue。该概述与此处固定上游提交的 session-stop 调用链不一致；本笔记以固定源码为准，不把 man page 的此句作为保留 guest 的证据。

固定 raw 源文件 SHA-256：lxc.py fac386311efc70b706df2065ec969b851d8977b231155111bc6e90b5be4781bf；container_manager.py d6dc808e20e2b0cb4c295117d0bdac2b39e2f4f8480206f56467c776c24b463e；session_manager.py 9ae4b0d8cda39b16b534e178b16461e277fbf9741e9f043202d8609749d33dba。

## 可直接读出的机制

- 【已证，固定提交源码】Waydroid 将 prebuilt Android image、运行中的 LXC container、桌面 graphical session 分为独立管理对象，但它们独立管理不等于 session 停止后容器保留。
- 【已证，固定提交源码】LXC helper 只等待容器管理状态为 RUNNING；这是进程容器状态门，不是等待 Android framework、SurfaceFlinger、Home 或 Agent ready 的协议。
- 【已证，固定提交源码】Session Manager 经 container manager 请求启动 Android 容器，并把 Wayland host socket、用户数据等配置注入 session LXC config。当前 commit 的 Session Stop/disconnect 调用 Container Manager Stop；container_manager.stop 随后无条件停止 LXC，quit_session 只决定是否给 session 发送结束信号。
- 【推断】在 Android App 形态里也应把 guest engine 生命周期与屏幕 Activity/Surface 生命周期解耦：Surface 被移除不必等价于销毁 guest；但 App 背景执行、phantom 进程限制使驻留不可靠，需要冷启动回退。

## 为什么不能照搬

- 【已证，固定提交源码与 man page】Waydroid 使用 LXC namespace/cgroup、宿主 Binder 与 graphics device、挂载和宿主服务管理，container start / mount 要求 root 或系统级 Linux 服务能力。两仪的普通手机 App、无 root/不深度 hook 约束没有这些可用权限。
- 【源码与手册存在冲突】Debian man page 称 session stop 后 container 可以继续运行；固定上游 commit 的调用链却会执行 lxc-stop。可能与手册版本/具体 stop 动作定义有关，当前不外推此差异；关于这个 commit 的实际行为，以源码为准。
- 【推断】可借鉴对象分层和独立 readiness，不可借其 namespace 隔离、freeze/unfreeze、root 管理路径来宣称手机 App 可做同样的东西。
- 【未验证】Waydroid 的 Android 启动耗时、container 停止后的下一次启动时间、freeze/unfreeze 的恢复时延；本笔记没有将源码轮询秒数当作性能数字。

## 面向本项目的验收映射

| 对象 | 建议独立状态/事件 | 不能冒充的 ready |
|---|---|---|
| Guest runtime | init 已 spawn、关键 guest 子进程存活 | Activity/容器进程已创建 |
| Android 核心能力 | virtual Binder、default display、system_server phases ready | LXC/host 子进程状态 RUNNING |
| UI session | Surface attach/rebind、首帧到达、输入可响应 | socket 已 bind 或自定义 BOOT_COMPLETED |
| Agent 入口 | 完成一次观测与动作 round trip | Launcher 已显示 |

此映射是本项目拟定的测量契约，不是 Waydroid 已提供这些同名状态的声称；它与主研究记录 §13.1 的宿主 monotonic timestamp 规格合并使用。

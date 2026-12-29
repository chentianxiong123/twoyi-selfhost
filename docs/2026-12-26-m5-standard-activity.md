# M5 里程碑：真机运行独立 APK 的标准 Activity

> 后续阶段已推进到[真实系统 HOME、输入与计算器交互](2026-12-29-m5-system-desktop.md)。下文保留 12-26 图形专用标准 Activity 阶段的实现和边界。

2026-12-26，提交 `643c7f0`。在 marble（Android 13、Adreno 725）上，宿主 `io.androidcontainer.localsf` 和 7 个客体子进程同属普通 `untrusted_app`。计算器只作为文件交给客体，未由手机包管理器安装，DEX 也未打入宿主。

## 这次跨过了什么

此前画板自行驱动 Canvas。现在独立 APK 只使用标准 Activity、XML、TextView 和 Button。客体 `app_process64` 仅以 `/data/runner.apk` 为启动类路径；[启动器](../gfxprobe/tests/local_sf/activity/Launcher.java) 用 Android 13 `PackageParser` 解析 `/data/target.apk`，选择导出的 MAIN/LAUNCHER，再由 `LoadedApk` 和 `ActivityThread` 创建 Application、启动并恢复 Activity。

`WindowlessWindowManager` 和 `ViewRootImpl` 负责窗口、布局及软件绘制。客体 SurfaceFlinger 经自研图形桥交给 Adreno 合成。宿主将触摸映射到 480×800，客体主 Looper 分发给 `Activity.dispatchTouchEvent`。

## 真机验收

- `RESUMED=3`，DecorView 挂到客体 ViewRootImpl。四次点按 `7 + 8 =`，屏幕显示 `15`，首尾 RGBA 哈希分别为 `796ee48c8041eda4`、`ac88443da07a6d2e`。
- 空闲 600 ms 无新增 present；BACK 后 `DESTROYED=6`，8 个输入事件，7 个客体子进程全部退出。帧数随动画时序浮动。
- 同一运行包回归画板：180 次窗口导入、180 个不同输出哈希，触摸检查通过。

[原始记录](../gfxprobe/evidence/2026-12-26-marble-local-activity.txt) · [构建和复现](../gfxprobe/README.md#真机本地-android-13-surfaceflinger兼容镜像) · [验收脚本](../gfxprobe/tests/local_sf/activity.py)

## 边界与主线

这一提交验证的是单个 Java/XML APK、单 Activity。未启动完整的 `system_server`、AMS/PMS/WMS 或 InputFlinger。依赖 Android 13 兼容镜像的 ART、框架、定制 Binder/HIDL，以及进程内的最小服务代理。目标与宿主共享 UID，仅运行可信 APK。没有证明任意第三方应用可用。

此时每次重建临时根，应用数据未持久化。后续只维护一个手机入口「安卓容器 · 本机合成」`io.androidcontainer.localsf`，先做手机选包和按应用保留数据，再推进多 Activity/返回栈、输入法、JNI、分包和后台服务。旧探针留作源码与历史证据。手机仅操作 `/data`，不使用临时 root 作为验收环境。

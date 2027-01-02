# 公开框架资源与 SystemUI 启动缺口

承接[公开显示、电源与锁屏策略](2027-01-02-m5-public-display-policy.md)，
framework33.py 默认读取同一固定公开 QPR3 GSI 的 framework-res.apk。
不编译 AOSP 镜像，不改图形、loader 或假根。

公开资源 SHA256：739f673cc72d13f763893551b5849455c898ce82f7f486079f4a052e2808af52，
34,756,814B。来源归档、整包摘要与 NOTICE 沿用 framework33.py。
与旧包的 12,336 个资源名称/ID 全部一致；两包平台测试签名相同。
除伪语言 en-rXC 外，默认值只变三项：config_defaultBrowser 去掉 app.twoyi.browser，
config_customizedMaxCachedProcesses 8→32，config_preventImeStartupUnlessTextEditor true→false。

一次 33.3 秒普通 untrusted_app 真机短测通过：桌面→原版 Fossify 计算器→HOME→
最近任务列出 task6→恢复同一任务→BACK→宿主退出，242帧、9条输入，19个客体PID
回收。SystemUI只启动一次，未见FATAL/ANR或codec拒绝，截图已检查。
0次APK安装、0次完整ZIP上传；资源候选仅尾部上传21,130,320B。
正常 files/b 的 packages.xml 摘要与 inode/mtime 均保持原值。
手机只操作本包 /data，无su。复现和日志在忽略目录 gfxprobe/out/public-res/。

公开 SystemUI 整包也试过一次，尚未通过，不作为当前版本：
SystemUI在Dagger/WM shell初始化时取得MediaRouter，因客体没有media_router服务，
在MediaRouter$Static.rebindAsUser抛出NullPointerException。此轮不是资源ID或GLES错误。
当前启动策略明确略过MediaRouterService/MediaSessionService，AudioStatus仅报告UI音效
不可用，不能冒充完整音频服务。下一步先核对公开媒体服务启动依赖，保持明确的不可用
语义。公开SystemUI候选失败后已用72,064B尾部回滚，再部署上述通过的资源版本；
其日志保留在gfxprobe/out/public-ui/tasks/，不能写成SystemUI已完成替换。

从固定公开 DEX 继续定位，R8 合并类 TvPipMenuView$$ExternalSyntheticLambda2.run 的
实际崩溃分支持有 com.android.keyguard.KeyguardDisplayManager，在后台取得 MediaRouter；
不能据堆栈类名误判为 TV PiP 渲染问题。公开 MediaRouterService 构造函数会注册
AudioPlayerStateMonitor 和 startWatchingRoutes；后者不是唯一前置条件。
AudioPlayerStateMonitor 经 AudioManager 注册 registerPlaybackCallback，失败会转成运行时
异常。MediaRouter2 的 SystemMediaRoute2Provider 还要求 isVolumeFixed/getStreamMaxVolume，
MediaSessionService 在 phase1000 要求 MediaCommunicationService。以上均由同版本公开
DEX 的实际调用确认；这轮未启用它们。后续必须成组处理能力与生命周期，不能仅取消
StartMediaRouterService 的省略项，也不能把未知音频事务一律返回成功。

当前系统 gfxprobe/out/public-res/system.zip，334,744,656B，SHA256：
2e9911f9c3c747f854646d86d875bd6494cd4137e05da824ebf8512307efccb3。
services.jar沿用94b19ce86a70fa283971e3727b8d2e78a9f9d221003df5dcd438112319154d3d。
宿主仍 gfxprobe/out/merged-post/host/container.apk，runner继续用 --staged。
SystemUI、未选服务、其他JAR/部分HAL仍含兼容样本，尚非完整独立镜像。

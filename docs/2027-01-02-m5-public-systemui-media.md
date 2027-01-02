# 公开 SystemUI 与媒体服务

承接[公开框架资源](2027-01-02-m5-public-framework-resources.md)，默认 SystemUI
现在使用未修改的公开 Android 13 QPR3 APK。真实桌面导航与媒体会话检查已通过。
这一步替换了兼容 SystemUI；完整系统仍有其他样本组件，尚未独立。

## 实现

- `framework33.py` 固定公开 SystemUI、权限 XML、`service-media-s.jar` 和
  `libsoundpool.so` 的来源与摘要；支持只读解开 CAPEX/APEX 内的模块 JAR。
  不挂载镜像，不编 AOSP。模块 JAR 和权限 XML 与原包字节相同，本轮是补齐其公开来源，
  不能算成这两个文件又发生了替换。
- `ProcessDex.java` / `media33.py` 将整个 `com.android.server.media` 包的
  194 类换为公开实现，检查重复类、被删成员引用及私有依赖。恢复公开
  MediaSessionService、MediaRouterService、MediaCommunicationService、
  MediaProjectionManagerService 的正常启动顺序。
- 自研 AudioState 只提供固定零音量、空设备/播放/录音状态和实际的观察者登记。
  登记按调用 UID 归属、总上限 64，死亡自动移除，查询使用稳定快照避免死亡并发
  改变索引；音量界面可见状态和策略保存在客体。未知控制仍返回 UNKNOWN_TRANSACTION。
  不接宿主音频，不提供播放、录音、音量调整或选路。
- 公开媒体包只适配 `SystemMediaRoute2Provider.updateDeviceRoute` 一处：
  保留逻辑默认路由 ID，明确标成未连接、未知设备类型、固定零音量，名称为
  Audio output unavailable。没有把缺失的音频后端伪装成手机扬声器。
- 默认新数据不再写入禁用后台媒体会话监视的旧 DeviceConfig。已有用户设置保留，
  不强改历史数据。公开代码及打包后的 JAR/APK/native 输入未发现 `ro.twoyi.*` 读取，
  移除五项旧 UI/display 属性；`ro.hardware=twoyi` 暂保留给剩余原生组件。

来源沿用 `framework33.py` 的固定 Google QPR3 GSI，归档 SHA256：
`66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905`。

| 公开输入 | SHA256 |
|---|---|
| SystemUI.apk，33,650,460B | `51a264ee7319b6d299129b8beb1391cb643d1074561d87c4b25432db9c0bd13b` |
| com.android.systemui.xml | `e1e9b6aaaeb73e42d9e3759262d3b7f9f1cacc47f43251e769b97d27b2940df6` |
| service-media-s.jar，23,434B | `24a134100c81156ffd412a5bebb63aaf34a4934717c7573880da893018c6a963` |
| libsoundpool.so，103,176B | `62b9aacde97ddfa5ffc048684f6669c191e5db47c5adb913f94a5ff870ca9c2a` |

## 真机结果与边界

marble / Android 13，普通 `untrusted_app`，Linux UID10227。最终改动的定点检查
43.9 秒退出 0：桌面→原版 Fossify 计算器 HWUI→HOME→最近任务列出 task6→恢复
同一任务→BACK→宿主退出，273 帧、9 条输入、19 个客体 PID 全回收。
SystemUI 只启动一次，无 FATAL/ANR、codec 拒绝或失败关闭。43.9 秒是整个检查时长，
不是启动时间，也不是秒开验收。

测试标记 `/data/check-media` 专用的 MediaCheck 还通过真实 MediaSession 创建、激活、
监听回调、查询及释放；legacy MediaRouter 初始化、MediaRouter2 未连接零音量路由、
未支持的 setStreamVolume 返回失败。记录在客体 `5.log`，不在 Android `guest.log`。
正常包没有此标记，正常会话不创建测试媒体会话。

试跑先后遇到缺失 media_projection 和 libsoundpool；均按实际堆栈补齐公开组件。
补齐后公开锁屏已上屏，但上滑没有进入桌面，手势尚未解决。当前本来就是
none-user0-v1 无凭据配置，使用公开 `ro.lockscreen.disable.default=true` 初始化
新数据的无锁屏桌面；未改 SystemUI、未伪造认证、未迁移或清除已有凭据。
因此不把本轮称为锁屏认证或锁屏交互完成。测试脚本另一次因读错日志误报超时，
已修正；此前通过版本的 44.6 秒检查保留在 `tasks-first-pass/`。

零 APK 安装、零完整 ZIP 上传，各次只传变化后的 ZIP 尾部。最终代码/属性收尾
上传 129,669B；随后仅去掉测试标记的目录项，尾部上传 72,263B，逐文件核对其他
内容完全相同，未因此再启动手机。正常 `files/b` 的 packages.xml SHA256
`bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24`
及 inode/mtime `2839526:1798624222` 保持原值。

当前手机系统与本地 `gfxprobe/out/public-media/final/system.zip` 相同，361,708,103B，
SHA256 `1a031ddf1e9df1a8a767a692ada9be24e382b541b96f0e7bdfcced898a7e16df`。
services.jar 为 `7bafc2b4dc2c844545c8e3c3716f2cfb36faf654265ad73e8a1031d6aa5809c4`，
bootstrap.jar 为 `6a61ffe67eafb884a0b2b04425744e98d17eabbf7d3358426716c50a87cb792b`。
宿主仍为 `gfxprobe/out/merged-post/host/container.apk`，runner 使用 `--staged`。
现场脚本、完整日志及截图在忽略目录 `gfxprobe/out/public-media/`。

公开输入与默认生成器的复现入口：

```sh
python3 gfxprobe/tests/local_sf/framework33.py
JAVA_TOOL_OPTIONS=-Xmx384m python3 gfxprobe/tests/local_sf/pack.py \
  /home/a1/android-container-reference/guest13/erofs_out \
  --system --core-boot-image --output gfxprobe/out/public-media/rebuilt/system.zip
```

完整默认打包已通过，所有路径及运行代码与真机最终包一致；仅属性区排列、初始
Settings XML 编码及设置行 ID 不同，已核对属性和设置值相同。Python 语法、
Java/D8 构建及差异检查通过。未把重新打包结果再次上传手机。

默认生成器不会加入 check-media。MediaCheck 只供独立测试候选在客体 /data 放标记时
使用；不需要修改或重新签名公开 SystemUI。所有构建在电脑，手机只写本包 /data，
无 su、无系统/vendor 分区或其他应用改动。

本轮未重跑浏览器 HTTPS、中文输入和长时稳定性，未验证投屏采集/编码。
音频后端、锁屏交互、Keystore/KeyChain/downloads、独立 Linux UID 隔离和部分服务/HAL
仍有缺口；WebView provider、其他启动类路径 JAR 与未选系统组件仍需公开替代。
下一步从这些剩余实际输入中选择完整组件替换，不回头扩写已通过的桌面回归。

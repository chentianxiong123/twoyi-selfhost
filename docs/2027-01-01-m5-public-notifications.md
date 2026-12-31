# 公开通知服务与仅视觉输出配置

接续[公开 LockSettingsService](2027-01-01-m5-public-locksettings.md)，本轮将整个 com.android.server.notification 包切换到固定公开 Android 13 QPR3。通知渠道、发布/更新/取消、排序、监听器与勿扰规则使用公开实现。声音、振动和硬件指示灯后端仍缺；SystemUI 及部分其他服务仍来自兼容样本。

## 实现与来源

来源与前轮相同：公开 GSI TQ3A.230805.001.A3 / 10454027，输入 services.jar SHA256：

    7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef

[notification33.py](../gfxprobe/tests/local_sf/notification33.py)接入 services33，将旧包 232 类整体移除，换成同名的 232 个公开类。公开包 2337 个方法中，2332 个方法体原样保留，仅适配 NotificationManagerService 的 5 个方法。公开包写入 classes8.dex；ProcessDex 检查类数、重复定义和保留代码对已删除成员的引用。上游反汇编、镜像、二进制均不入库，不编完整 AOSP。

旧 coreUiEffectsUnavailable 方法与 ZenModeConditions.TWOYI_BRINGUP_MINIMAL 字段实际删除。ZenModeConditions、ZenModeHelper 和 NotificationRecord 本轮均为原始公开版本，恢复对自动勿扰规则的公开处理，不保留旧按兼容位跳过 disabled rule 的分支。

新增自研 [NotificationEffects](../gfxprobe/tests/local_sf/server/NotificationEffects.java)与属性 ro.container.notifications=visual-user0-v1：

- 阶段500在公开服务拿到 AudioManagerInternal 后检查配置。已有 AudioStatus 是自研“UI音效不可用”查询端点，不是播放后端；显式要求该端点已发布、AudioManagerInternal 为空、客体 audio_flinger/audio_policy/vibrator_manager 不存在。
- 将通知服务的 AudioManager 设为空，让原始 buzzBeepBlinkLocked 的无音频分支处理告警统计；该完整方法不作改动，不用提前返回截断通知排序与其他逻辑。清除通知/attention light 引用与 mHasLight，明确无硬件灯输出。
- clearSoundLocked 保留原来的声音记录清理，后端不存在时结束；有后端时保留原始 Binder 身份清除/恢复和停止播放代码。isInCall 保留原来的 off-hook 判断，只有读取空音频管理器时返回 false。playSound 无后端返回 false；playInCallNotification 无后端结束。以上共4处空后端防护，配合 onBootPhase 共5个适配方法。
- 不新增播放服务，不转发到宿主系统控制，不把声音播放返回值伪造成成功。原始 clearVibrateLocked、通知权限、渠道、队列、监听器、Zen 规则及状态机保留。

构建顺序为 storage → startup/network → process → user → lock → notification → 其他网络组件。services33.json 增加 notifications 来源、类数、方法数、适配清单与能力说明。本轮没有修改 loader、Zygote JNI 或宿主 APK。

## 真机夹具

仅离屏 /data/check-services 存在时，阶段600通过真实客体 PackageManager 为测试 HOME 授予 POST_NOTIFICATIONS；正常可见会话不自动授权。权限授予不修改通知服务自身的权限检查，也不授予勿扰策略访问权。

[NotificationCheck](../gfxprobe/tests/local_sf/home/NotificationCheck.java)从真实普通客体 HOME 经 Binder 完成：

- 创建并读回 HIGH 渠道，显式请求振动和灯光；使用默认通知声音，检验缺少输出后端时仍可处理通知。
- 发布通知、用同一 tag/id 更新标题，轮询真实 getActiveNotifications 验证唯一记录、包名、UID、channel 和标题；取消后等待该记录消失，删除渠道并核对不可再查询。
- 公开 getAppActiveNotifications 也返回排队记录，因此再由测试专用系统线程在原始 mNotificationLock 下观察真实 mNotificationList：依次看到 posted 标题、updated 标题和记录消失，再原子写入私有测试标记，HOME每一步均等待相应标记。系统端必须输出 published-list post=1 update=1 remove=1 passed，system.py硬性要求该标记。没有给HOME开放通知监听权；公开QPR3的监听授权会连带授予勿扰访问权，影响越权测试前提。此检查证明真实发布列表状态，不宣称实际监听器回调或通知栏视觉呈现已验收。
- 7次越权调用：改变通知授权、使用系统渠道查询、读取全局活跃通知、给自己授予勿扰权限、设置全局勿扰、冒充 android 取消与发布通知。要求均抛 SecurityException，之后自己的通知和勿扰状态不变。
- 受隐藏 API 限制的操作使用固定公开 QPR3 INotificationManager.Stub 核对过的事务号/布局，避免把反射失败当权限拒绝。公开 NotificationManager 路径用于正常生命周期与勿扰调用。

复现命令（在 gfxprobe 目录）：

    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 -u tests/local_sf/system.py 192.168.31.124:5555 --home --window --seconds 45
    python3 -u tests/local_sf/resolver_ui.py 192.168.31.124:5555

## 验证结果

构建、完整包移除/替换、重复定义与已删除成员引用检查通过。拒绝以旧样本为公开输入、拒绝变化的启动锚点；方法体对照确认仅上述5方法变化。真机 marble / Android 13，普通 untrusted_app、Linux UID10227，离屏45秒命令退出0：

- 90帧 / 4089命令，118路径摘要与本机构建匹配；通知生命周期5项、真实发布列表3状态与7项真实权限拒绝通过，勿扰状态不变。
- HOME、阶段1000、两种真实开机广播、user0解锁及独立DE/CE读写通过。
- 原有普通/隔离进程身份、4次死亡与2次重绑定、8线程1000次属性写读及4000次不存在socket连接、网络/权限/存储/LockSettings/键盘检查全部通过；alarm lateMs=9，AppSearch空库查询通过。
- SystemUI在观察期间只启动一次，没有客体FATAL/致命信号。公开勿扰代码实际订阅 event 与 schedule 条件；没有逐项测试条件触发和退出。
- 添加测试专用发布列表屏障之前，同一 services.jar 的独立可见HTTPS基线退出0，example.org正文已实看，英/中/法可见，其他部分文字仍缺字；SystemUI单次启动，21个客体PID正常退出后零残留。正常可见会话没有测试专用权限授予标记。最终产物的后一次可见复测失败，见下文。

前一次可见通过现场 out/local/resolver-20270101-003411/（viewport.png、result.json与各进程日志），对应 out/runtime33/notification/https-before-publication.log。最终产物重试现场 out/local/resolver-20270101-004356/、https.log：截图为 ERR_NAME_NOT_RESOLVED，随后测试因失去前台焦点退出，不能计作通过。日志中的实际浏览器PID5477有DNS结果但sent=0；脚本还误把第一个DNS成功客户端（短暂WebView辅助进程5573）当成浏览器，browser_alive=False不能单独证明浏览器崩溃。未定位DNS未送达原因，没有继续抢占前台或发送触摸。后续改动仅涉及测试标记控制的夹具与HOME，不改变已通过基线的生产通知实现；这也不能替代最终可见复测。

后续已修正 resolver_ui.py 的进程归属：按 Zygote 中 WebMonkey 的 fork request/result 确定真实PID，必须等该PID的DNS响应 sent=1；辅助进程的成功不能让检查提前通过，浏览器重启也明确拒绝。用上述两份保存的日志回放确认：前次识别18314并接受其已送达响应，后次识别5477并拒绝sent=0；另验证辅助进程不会被接受、两次浏览器启动被拒绝。没有为此再启动手机界面，DNS未送达本身尚未修复。

本地日志在 out/runtime33/notification/。首轮 configure 错把自研 AudioStatus 当播放后端而失败（offscreen.log、offscreen-first-guest.log）；第二轮正常启动，但权限夹具的隐藏API反射受限（offscreen-second.log、offscreen-second-guest.log）。另一次构建/打包重叠读到旧HOME，被现有摘要检查拒绝，offscreen-stale-home.log 留存，不计通过。offscreen-active-list-only.log 是加发布列表屏障前的通过基线，不算发布完成证明；最终 offscreen-final.log 退出0并通过新增硬断言，offscreen-final-guest.log 保存通知检查时的客体快照。

本轮完整 pack 构建后，局部改动只重建 bootstrap/HOME 并原子更新ZIP相应成员；其余成员保留。以下4项与本地最终文件逐字节核对一致：

| 输出 | SHA256 |
| --- | --- |
| services.jar | d681068fcfb924e46ca1dffa2cb5a0071330dd37da6a354bc852308ac31b6538 |
| services33.json | 6f0e5b710b99488dd3f3cc5dbc7ae512f74044b52e8ea99a91f7671bad6fed4f |
| bootstrap.jar | 85aafc5c3b460ffac2e3de2c6a306a90abf2036061b1985171c72554cc22f696 |
| ContainerHome.apk | 8e88d50a3a0b010c3a7c178ef70e785d8451f8beafa34e17f9b0e39cb4a74437 |

好包为 out/local-system.zip、手机 files/local-system.zip；备份 out/runtime33/notification-good.zip。没有重装宿主APK。日志、截图和二进制不入库。

## 后续边界

services.jar 的 ro.twoyi.bringup_minimal 直接读取类从8个降到6个：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、AppOpsPolicy、WebViewUpdateServiceImpl。不能直接删除全局位；下一步优先核对 AppOpsPolicy 与其真实依赖，再处理其余服务。

通知服务替换和 Binder 生命周期检查不等于通知栏的完整视觉验收，也不代表声音/振动、所有通知监听器、跨重启通知状态或全部自动勿扰规则均已逐项验收。TrustManager 的 keystore authorization 缺失、KeyChain/downloads provider 缺失、guest shell UID2000 启动拒绝仍在；客体 Keystore、凭据加密、多用户及 Linux UID 隔离尚未提供。其他未选服务、SystemUI、资源、其他 JAR 和部分 HAL 仍需逐项替换。

手机仅写自家 io.androidcontainer.localsf 的 /data，不用 su，不改宿主设置、其他应用或 system/vendor 分区；正常 files/b 数据树保留，回归使用独立 files/b-test。

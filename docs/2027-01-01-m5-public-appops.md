# 公开 AppOps 服务与策略整体替换

接续[公开通知包](2027-01-01-m5-public-notifications.md)，将 com.android.server.appop 的93类和 AppOpsPolicy 全族4类整体换成固定公开 Android 13 QPR3。97类、757个方法均原样保留，没有新增能力模拟或方法补丁。

## 来源与取舍

来源仍为公开 GSI TQ3A.230805.001.A3 / 10454027，输入 services.jar SHA256：

    7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef

逐类对照公开版与兼容样本：96类一致；唯一差异在 AppOpsPolicy，样本增加 TWOYI_BRINGUP_MINIMAL 字段/读取，并在 LocationManagerInternal 不存在时跳过定位标签监听。主线已经实际启动客体定位服务，不再需要这个旧启动补丁。

[appops33.py](../gfxprobe/tests/local_sf/appops33.py)直接提取公开DEX，再通过 ProcessDex 的 appops-extract / appops-replace 模式删除旧97类、写入 classes9.dex。无需反汇编或改写公开方法。构建继续检查类数、重复定义、私有引用和保留代码对已删除成员的引用；services33.json 记录完整来源与空 adapted_methods。公开权限检查、UID/包名校验、模式控制、操作计费、代理与归属处理保留。

公开 AppOpsPolicy 构造器直接向真实客体 LocationManagerInternal 注册标签监听，并保留角色和包变化监听；没有为缺少定位服务构造假后端。没有新增宿主定位、麦克风或其他硬件能力，也不宣称所有 AppOps 操作均已逐项验收。

## 回归范围

[AppOpsCheck](../gfxprobe/tests/local_sf/home/AppOpsCheck.java)仅在原有离屏 check-services 标记下随真实 BOOT_COMPLETED 启动，通过普通客体 HOME 调用真实公开 Binder：

- 正确 UID/包名查询、通知 AppOp 检查与 note 调用、start/finish 配对；使用通知测试已通过客体权限管理器授予的 POST_NOTIFICATIONS。
- 两组不匹配 UID/包名、冒用系统 UID 的 note、同 UID 冒用 android 包的 note，均应拒绝；前三项要求 SecurityException，后一项要求 MODE_ERRORED。
- setUidMode、setMode 和 resetAllModes 三项控制调用要求 SecurityException；之后自身模式保持 MODE_ALLOWED。事务29/30/31及字段布局由固定公开 QPR3 IAppOpsService.Stub 核对，避免隐藏API反射失败掩盖真实权限门。

这些是服务权限语义测试，未逐项核对历史计数或跨重启持久化；不调用宿主通知输出，不改变宿主设置。已有通知发布列表/越权、进程、用户、存储、网络与输入回归继续执行。

复现命令（gfxprobe目录）：

    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 -u tests/local_sf/system.py 192.168.31.124:5555 --home --window --seconds 45

## 本轮结果

完整打包与类替换检查通过；以兼容样本冒充公开输入会被私有引用检查拒绝。最终 classes9.dex 与提取的公开 appops.dex 逐字节相同，没有方法改写。最终ZIP下列4成员与本机构建逐字节相同。

真机 marble / Android 13，普通 untrusted_app / Linux UID10227，45秒离屏命令退出0：57帧 / 2688命令，118路径摘要核对通过。公开 AppOpsPolicy 注册完成；AppOps 正常包名/检查/note/start-finish与7项越权拒绝通过，自身模式不变。前轮通知发布列表的发布/更新/移除、7项通知权限拒绝、用户解锁与DE/CE、进程死亡/重绑、8线程属性/socket、网络/存储/锁设置/输入回归全部通过，alarm lateMs=6。SystemUI只启动一次，未发现客体FATAL/致命信号；本轮没有启动可见浏览器复测。此前Keystore授权/KeyChain/downloads缺失和guest shell UID2000启动拒绝仍存在，不计作已解决。

本地现场 out/runtime33/appops/{home-build,pack,offscreen,offscreen-guest,offscreen-server,offscreen-zygote,offscreen-journal}.log，最终依赖清单 final-inventory.txt。好包 out/local-system.zip、手机 files/local-system.zip，备份 out/runtime33/appops-good.zip。未改loader、Zygote JNI或宿主APK，未重装宿主。

| ZIP成员 | SHA256 |
| --- | --- |
| system/framework/services.jar | 9777468b3ac084cd3aff8fae4c9c6ecec1b7c1dca1b55b5ebb8fbf4cda8d2ade |
| system/etc/container/services33.json | 656fecfac49cb6d7ee59ed531235c62bc693d720a00543edfb5a41ffbcd0a457 |
| data/bootstrap.jar | 85aafc5c3b460ffac2e3de2c6a306a90abf2036061b1985171c72554cc22f696 |
| system/app/ContainerHome/ContainerHome.apk | 83aab0be943508568a9115d9e69aedc02bdd70781186b14a5af4752710e0179a |

## 剩余边界

最终DEX中 ro.twoyi.bringup_minimal 的直接读取类6→5：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、WebViewUpdateServiceImpl。全局位仍不可直接删除；下一步核对 WebViewUpdateServiceImpl，优先处理其真实依赖，避免影响浏览器主场景。

前轮最终可见HTTPS复测遇 ERR_NAME_NOT_RESOLVED 和焦点丢失，尚未通过；本轮不抢占手机前台。通知栏完整视觉、客体Keystore/凭据加密、多用户和Linux UID隔离仍缺；SystemUI、资源、未选择服务、其他JAR及部分HAL尚未全部迁移。

手机只写自家 io.androidcontainer.localsf 的 /data，回归重建 files/b-test，保留正常 files/b。不用su，不改宿主设置、其他应用或system/vendor分区。不编完整AOSP，不需要Debian；上游反汇编、镜像、APK及日志不入库。

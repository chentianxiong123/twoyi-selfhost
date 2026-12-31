# 公开 LockSettingsService 与无凭据 user0 配置

接续[公开 UserController](2026-12-31-m5-public-usercontroller.md)，本轮将 LockSettingsService 完整类族切换到固定公开 Android 13 QPR3。桌面与浏览器继续运行，LockSettings 不再读取样本的全局兼容位。**尚未提供客体 Keystore、锁屏凭据或凭据加密能力。**

## 实现与来源

来源为公开 GSI TQ3A.230805.001.A3 / 10454027，与前轮一致；framework33.py 校验输入 services.jar：

    7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef

[lock33.py](../gfxprobe/tests/local_sf/lock33.py)接入 services33，使用公开 28 类、314 方法替换旧 28 类、316 方法。304 个公开方法保留原始方法体，10 个方法适配明确的无后端配置。旧 shouldSkipKeystoreUnlockWork 及其合成桥方法实际删除，公开类族写入 classes7.dex；ProcessDex 检查完整数量、重复定义和保留类对已移除成员的引用。上游源码、反汇编和二进制不入库，不编译完整 AOSP。

自研 [LockProfile](../gfxprobe/tests/local_sf/server/LockProfile.java)不发布替代 GateKeeper/Keystore，也不生成认证令牌：

- 新属性 ro.container.credentials=none-user0-v1，与现有 plain-user0-v1 普通目录配置配套。systemReady 保留公开写权限检查，随后校验非加密、无 secure_lock_screen 特性、无已存凭据类型/哈希和 SP handle、无客体 GateKeeper/Keystore 服务。配置不符时抛错，不清空旧凭据。
- ensureProfileKeystoreUnlocked 只接受已配置的 user0，明确记录没有 profile Keystore。公开 onUnlockUser 的 Runnable、清理、通知、用户回调与无 SP 时的分支保持原样；没有保留样本按全局开关跳过工作的实现。
- setLockCredentialInternal、initializeSyntheticPasswordLocked、addEscrowToken、setLockCredentialWithTokenInternalLocked、unlockUserWithToken 在修改凭据/令牌状态前明确抛 UnsupportedOperationException。doVerifyCredential 保留空凭据校验，再明确拒绝无后端验证；resetKeyStore 在公开权限检查后拒绝。公开 Binder 权限检查保留，不将认证失败改为成功。
- DeviceProvisionedObserver.reportDeviceSetupComplete 保留公开调用与 RemoteException 处理；GateKeeper 为空时明确报告不可用，避免调用空接口。

构建顺序为 storage → startup/network → process → user → lock → Connectivity/Stats/Tethering。services33.json 增加 locks 来源与适配清单。本轮仅重建 HOME、bootstrap.jar 和客体系统 ZIP；没有修改 loader、Zygote JNI 或宿主 APK，没有重装宿主。

## 验证

构建、完整类族/移除成员检查、拒绝样本输入及拒绝变化锚点检查通过。两组真机命令退出 0：

    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 -u tests/local_sf/system.py 192.168.31.124:5555 --home --window --seconds 45
    python3 -u tests/local_sf/resolver_ui.py 192.168.31.124:5555

marble / Android 13，普通 untrusted_app、Linux UID10227：

- 离屏 45 秒，68 帧 / 2747 命令、118 路径摘要匹配。HOME、阶段1000、两种开机广播、user0 解锁及独立 DE/CE 读写通过。
- [LockCheck](../gfxprobe/tests/local_sf/home/LockCheck.java)从真实普通客体应用核对无 secure-lock 特性、isDeviceSecure=false 和公开 hasSecureLockScreen=false；9 次越权 Binder 调用全部抛 SecurityException，覆盖3种设置写入、设置/验证凭据、重置 Keystore、凭据类型与哈希查询。
- 仅离屏 /data/check-services 存在时，在 SystemServer 内调用真实公开服务方法：设置 PIN、清空凭据、两种凭据检查、重置 Keystore、初始化 SP、添加 escrow token、通过 token 设置凭据和解锁，共9次明确不支持。前后凭据哈希类型、公开凭据类型仍为 NONE，SP handle 仍为0。该组为系统进程内调用，不能写成跨进程系统权限验证。另实际执行无 GateKeeper 的 setup-complete 分支。
- 原进程身份/死亡/重绑定、8线程1000次属性写读与4000次不存在socket连接、网络/权限/存储、虚拟键盘、alarm（lateMs=8）和 AppSearch 检查通过。
- 独立可见 HTTPS example.org 正文已实际查看，中英法可见，部分其他文字仍缺字；SystemUI 单次启动，21 个客体 PID 正常退出后零残留。公开 Binder/HIDL 和自研 DNS 保留。

本地日志 out/runtime33/lock-{home-build,pack,offscreen,offscreen-guest,https}.log；可见现场 out/local/resolver-20261231-235922/。当前好包 out/local-system.zip、手机 files/local-system.zip，备份 out/runtime33/lock-good.zip。原始日志、截图和二进制不入库。

| 输出 | SHA256 |
| --- | --- |
| services.jar | 98374e1e073a24862d30dbb4459638e92fb40b781c4fe4b132ba301de2bacf6b |
| services33.json | 76dff1d08209a90fb547fd247bf53451eebb569585c95412a988af83e6b03a8b |
| bootstrap.jar | 5430cdba9331d91e2694209a5f1fe6302576dd71871e466bef537f210aa73094 |
| ContainerHome.apk | 5a3741f37e77147b1f0647f6837ffc9852f66df815475c6b018dd4a270fcb512 |

ZIP 中上述四项与本机构建逐字节一致。

## 后续边界

最终 services.jar 仍有8类直接读取 ro.twoyi.bringup_minimal：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、NotificationManagerService、ZenModeConditions、AppOpsPolicy、WebViewUpdateServiceImpl，继续逐项替换，不能直接删除全局位。下一主攻通知/Zen/AppOps 等剩余服务依赖。

TrustManager 的 IKeystoreAuthorization.onLockScreenEvent 后端缺失日志仍存在，KeyChainService、downloads provider 缺失与 guest shell UID2000 启动拒绝也未在本轮解决。未提供 AndroidKeystore 密钥操作、凭据加密、额外用户或 Linux UID 隔离；不将成功启动桌面描述为这些能力已经具备。SystemUI、资源、其他未选服务/JAR 和部分 HAL 仍依赖兼容样本。

手机仅写自家 io.androidcontainer.localsf 的 /data，不使用 su，不改宿主设置、其他应用或 system/vendor 分区。

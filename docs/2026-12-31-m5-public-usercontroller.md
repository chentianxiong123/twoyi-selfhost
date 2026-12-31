# 公开 UserController 与 user0 启动、解锁链

接续[公开进程管理类族](2026-12-31-m5-public-processes.md)，本轮替换完整 UserController 类族，清理样本增加的提前解锁、解锁去重及延迟开机广播实现。没有增加客体加密能力，也没有修改宿主用户状态。

## 来源与变动

来源仍是固定公开 GSI TQ3A.230805.001.A3 / 10454027；framework33.py 校验 services.jar 的 SHA256：

    7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef

没有编译完整 AOSP，也没有将上游源码、反汇编或二进制放入仓库。

- 公开 UserController 及内部/合成类共 32 类、257 方法，替换旧 32 类、261 方法。旧定义实际从各 DEX 删除，公开族写入 classes6.dex。
- 256 个公开方法原样保留。唯一适配是 finishUserBoot 的慢启动诊断：保留公开 FrameworkStatsLog 事件，随后使用自研 StartupPolicy.elapsedSinceStart 计算容器启动时长，避免把宿主内核运行时长当作客体启动时长。
- 公开 finishUserUnlocking、finishUserUnlocked、finishUserUnlockedCompleted、sendBootCompleted 及其回调保持原样。没有模拟广播、强置用户状态或跳过用户服务回调。
- 删除之前专供旧 Injector 使用的 SystemServiceManager.getBootElapsedTimeForDiagnostics(J)J。SystemServiceManager 恢复为未改动的公开 QPR3 类族。最终 services.jar 中不再有该诊断接口引用。

[user33.py](../gfxprobe/tests/local_sf/user33.py)使用固定公开输入和单次锚点校验；[ProcessDex.java](../gfxprobe/tests/local_sf/ProcessDex.java)复用完整类族的数量、重复定义及移除成员引用检查，增加 users-extract/users-replace 两种模式。构建顺序为 storage → startup/network → process → user → Connectivity/Stats/Tethering。

存储继续由已有 PlainStorage / plain-user0-v1 提供：私有普通目录、仅 user0、无客体加密、无客体 vold/storaged。公开用户控制器继续查询真实框架用户状态和已有存储后端，不将目录可读写描述为凭据加密。没有改 loader、Zygote JNI、宿主 APK、宿主配置或其他应用。

## 回归设计

[UserCheck.java](../gfxprobe/tests/local_sf/home/UserCheck.java)只在离屏回归的 /data/check-services 标记存在时执行：

1. directBootAware HOME 的真实 LOCKED_BOOT_COMPLETED 接收器向 DE 私有目录写入标记。
2. 真实 BOOT_COMPLETED 到达后，查询 UserManager.isUserUnlocked，必须为 true。
3. 读取前一个广播写下的 DE 标记，再向独立 CE 目录写入另一内容；验证两份文件均可读回、互不覆盖，规范路径分别落在 /data/user_de/0/ 与 /data/user/0/。
4. system.py 要求两个成功标记各一次且顺序正确，任何检查异常均失败；同时保留 HOME、阶段1000、权限及既有进程/socket 等回归判据。

LOCKED_BOOT_COMPLETED 的接收时间可能晚于框架解锁，尤其本配置没有客体存储加密，不能据此宣称测过凭据加密、上锁拒读或重新锁定。没有将 USER_UNLOCKED 加入静态 receiver：该广播只向动态注册的接收器发送，本轮不宣称验证其应用端接收。

## 验证结果

构建、完整类族检查、旧样本输入拒绝和诊断锚点变化拒绝检查通过。未重建宿主 APK；本轮仅更新客体系统 ZIP 和 HOME。两组真机命令均退出 0：

    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 -u tests/local_sf/system.py 192.168.31.124:5555 --home --window --seconds 45
    python3 -u tests/local_sf/resolver_ui.py 192.168.31.124:5555

marble / Android 13，普通 untrusted_app、Linux UID10227：

- 离屏 45 秒，59 帧 / 2476 命令，118 路径摘要匹配。HOME、阶段1000、PermissionController 权限/角色落盘、两种开机广播和 user0 DE/CE 读写全部通过。
- 普通/隔离服务的身份4次、真实死亡4次、重新绑定2次，八线程1000次属性写读和4000次不存在socket连接，以及既有网络、权限、存储、虚拟键盘、alarm（lateMs=8）、AppSearch 检查通过。
- 可见 WebMonkey HTTPS example.org 正文已实际查看，中英法正文可见；部分其他文字仍缺字。SystemUI 单次启动，正常退出后21个客体PID全部回收，公开 Binder/HIDL 与自研 DNS 保留。

本地离屏日志 out/runtime33/user-offscreen.log、user-offscreen-guest.log；可见日志 user-https.log，现场 out/local/resolver-20261231-225704/（viewport.png、result.json 与各进程日志）。当前好包 out/local-system.zip、手机 files/local-system.zip；二进制、截图和原始日志不入库。

日志仍有 keystore authorization 缺失、KeyChainService 无法解析、downloads provider 缺失，以及 guest com.android.shell/UID2000 启动被拒；这些在前轮 process-property-after-guest.log 也存在，本轮并未解决，不能把回归通过表述为系统全部服务正常。没有出现 FATAL、原生崩溃或应用 ANR。

| 输出 | SHA256 |
| --- | --- |
| services.jar | 82f9eb5f14662ce4f3c0703322fb1f0989f666a4b27ebdb7599264d21e1088d8 |
| services33.json | 193ae8e8b9b68c6919ff48a65de974519aafc240bcc63b93a955a0b5dab2b596 |
| bootstrap.jar（本轮未变） | 062b97d65ea5a17b39004f68630053dc336a6dd5736a8c8ee618000382318901 |
| ContainerHome.apk | 261502335f564b5ef9ee96670c34f22299b19916792d53afbbfeec28ffc62b6b |

ZIP 内上述四项与本机构建输出逐字节一致，真机运行树由118路径摘要再次核对。

## 剩余边界

最终 services.jar 仍有 9 个类读取 ro.twoyi.bringup_minimal：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、LockSettingsService、NotificationManagerService、ZenModeConditions、AppOpsPolicy、WebViewUpdateServiceImpl。因此全局兼容位继续保留。UserController 原本没有直接读取该位；本轮完成的是其定制状态机和诊断 ABI 的替换。

下一步优先核对 LockSettingsService 的公开实现与缺失的 keystore/gatekeeper 后端，显式区分普通 user0 存储和不支持的凭据功能，再逐项消除其他服务的全局开关。其余未选服务、SystemUI、资源、其他 JAR 和部分 HAL 仍依赖兼容样本。共享 Linux UID，不具备 Linux 用户隔离。手机只写自家 APK 的 /data，不使用 su，不碰宿主 system/vendor。

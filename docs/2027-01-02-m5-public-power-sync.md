# 公开待机、电池与同步服务替换

三组完整类族一起切到固定公开 QPR3 services.jar：DeviceIdleController 37 类、
BatteryStatsService 116 类、SyncManager 46 类，共 199 类、1244 方法原样使用。
删除旧网络服务缺席分支和 SyncManager.isTwoyiMinimal，ProcessDex 保留完整类族与
外部成员引用校验；power33.py 接入 services33.py，未改 loader/native/宿主 APK。

services.jar 对 ro.twoyi.bringup_minimal 的直接读取类 3→0。扫描当前完整 ZIP
及其中 JAR/APK 后，确认兼容 SystemUI 仍读取此属性，因此 pack.py 继续保留它。
窗口/电源/梦想服务、HostMessenger 等其他定制仍在；开关清零不代表全部镜像独立。

一次离屏 SystemBoot 45 秒、外层 47.9 秒 exit0，普通 untrusted_app/UID10227：
HOME 的真实跨进程待机名单、电池状态、同步适配器查询通过（adapters=0）；
同轮联网任务实际收到真实 Network，不满足网络条件的任务保持 pending。
70 帧，无 FATAL/提前退出，结束 UID10227 无进程。未重复浏览器或长时间回归。
未验证实体耗电测量、完整待机周期、账号同步或长期后台任务。

当前系统 gfxprobe/out/public-power/system.zip，SHA256
12e279ff544ffe5efe0193cbfb3d8c20d3671c4bfea5fa98f808adb59faad420。
services.jar SHA256 36bfd8788f3b601d13636e5e8a262338c5f88006d8d6fa7a511d00faf37afd3e。
宿主仍 out/merged-post/host/container.apk，0 次 APK 安装/完整 ZIP 上传，
尾部更新 7,720,662 字节；正常 b 的 packages.xml 摘要/inode/mtime 保留。
本轮只写本包 /data，无 su；定向检查标记已清理。现有 system runner 用 --staged。
忽略目录 out/public-power 保存差量脚本与原始日志；SystemBoot 启动且 role5 出现后、
BOOT_COMPLETED 前创建 b-test/data/check-power-sync 与 check-jobs，即请求本次短检查。

项目已实现普通 APK 内启动 Android 13 桌面、第三方计算器、WebView 硬件绘制及
本地 JS/中文/HTTPS。下一阶段重点仍有三块：公开镜像组件成套对齐（含 SystemUI、
资源、WebView provider 等）；下载、音频/媒体、Keystore 等应用能力；进程隔离、
启动性能及日常稳定性。当前共享宿主 Linux UID、保留 -Xint；还不是通用可发布容器。

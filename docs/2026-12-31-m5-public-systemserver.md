# 公开 Android 13 SystemServer 与自研容器启动策略

本轮从固定公开 QPR3 services.jar 选取 SystemServer 主类及完整内部/合成类族，替换兼容样本中的对应 **12 个类**，并将 SystemServiceManager 及其 2 个合成类一起替换，总计 **15 类**。不再对样本 SystemServer 的私有外设开关、网络分支或开机 lambda 做增量修补。其余未选择的 services.jar 服务、SystemUI、资源及部分 HAL 仍来自兼容样本，不能称为全部脱离镜像。

## 来源与范围

公开来源与 [framework 迁移](2026-12-31-m5-public-framework.md)相同：Google AOSP GSI TQ3A.230805.001.A3 / 10454027，没有编译完整 AOSP 镜像。

    ZIP: aosp_arm64-exp-TQ3A.230805.001.A3-10454027-66e107ed.zip
    SHA256: 66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905
    公开 services.jar SHA256:
    7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef

来源地址和校验由 [framework33.py](../gfxprobe/tests/local_sf/framework33.py)固定。公开二进制及反汇编仅存在忽略目录，不入库；仓库记录自研转换脚本、策略源码和方法。

12 类包括 SystemServer、8 个 ExternalSyntheticLambda、$1、SystemServerDumper 和其构造标记类。必须整体替换：样本的 AMS systemReady lambda 比公开版本多捕获一个 Context，其构造签名、桥接方法和寄存器布局也不同，单换主类会保留错误调用。

## 实现

[startup33.py](../gfxprobe/tests/local_sf/startup33.py)只接受公开输入，47 个方法保留全部签名，43 个方法完整不变，另外 4 个方法做明确适配：

| 方法 | 容器适配 |
| --- | --- |
| run | 慢启动诊断改用本次客体 bootstrap 起点，避免把宿主开机时长当客体启动耗时；平台统计调用保留 |
| startBootstrapServices | 记录自研启动策略入口；核心服务、SensorService、PMS/AMS/Display 顺序保留 |
| startOtherServices | 接回自研网络管理、策略、Connectivity、Wi-Fi 和 VPN 能力端点；不启动缺少后端的可选生命周期 |
| lambda$startOtherServices$5 | 不启动缺少后端的 NetworkStack/Tethering 模块；保留公开 Connectivity ready、用户准备及其余 boot phases |

被省略的 16 个可选生命周期为：IpConnectivityMetrics、NetworkWatchlist、vibrator、camera proxy、audio、sound trigger middleware、sound trigger、voice interaction、wired accessory、media session、media router、media communication、media projection、ADB、网络校时和 StatsPullAtom。它们由 [StartupPolicy.java](../gfxprobe/tests/local_sf/server/StartupPolicy.java)明确记录缺少后端，不发布虚假的成功服务。

定位、country、twilight 和时区生命周期仍走公开启动路径，GnssNative 自行探测支持；没有声明 GNSS 硬件。打包器删除 ro.twoyi.hal.gps 的注入，新增自有 ro.container.startup=app-data-v1。公开 SystemServer 与 SystemServiceManager 不再读取旧启动开关；但仍保留 ro.twoyi.bringup_minimal，供尚未替换的 AMS、ProcessList、ActiveServices、WebView、通知等兼容服务使用。本轮实测过早删除该全局位会恢复 lmkd 重试和其他等待，35 秒内没有 HOME；因此不能把主类迁移误称为所有服务均已脱离旧标志。

SystemServiceManager 的公开 44 个方法原样保留，另加一个自研单参数 elapsed-time 适配方法：未替换的 UserController$Injector 还会调用 getBootElapsedTimeForDiagnostics(J)J。旧实现按硬件名选择计时方式，本轮改为调用自有 StartupPolicy，删去旧双参数重载。DEX 检查拒绝遗留的旧重载、SystemServer 私有字段和 shouldStartPeripheral 引用。

旧网络管理/策略/VPN 的具体对象不再创建，公开 ready 回调的这些捕获值明确为 null；Binder 后端在发布时可用，ConnectivityManager 的公开 systemReady 回调保留。NetworkScore、NetworkStats、Connectivity 和 Wi-Fi 的服务加载器及启动顺序保留。没有启动宿主网络管理、VPN、无线开关或扫描。

转换会在裁剪前检查块内标签是否被块外分支或异常表引用，有跨边界控制流即拒绝生成。Audio 块原本搬移的两个存活值，以及 MediaRouter/NetworkTimeUpdate 的空对象捕获均显式保留。DEX 替换检查 15 类集合完全一致并实际移除旧定义；旧网络私有 23 类仍实际删除，前轮网络累计 67 个私有类移除的口径不变。

构建链仍为 services33 → connectivity33 → netstats33 → tethering33，Wi-Fi 独立替换。services33.json 记录公开来源、四个适配方法、16 个省略生命周期和仍有的兼容依赖。真机检查增加公开启动标记及 bootstrap.jar 摘要，避免只校验 services.jar 而混入旧启动策略。

## 验证

构建及 DEX 检查已通过。方法集合对比确认 SystemServer 的 47 个公开签名均保留、仅 4 个方法变化；SystemServiceManager 的 44 个公开方法原样保留，另加上述单参数适配。改名破坏输入和外部分支进入待删块均被拒绝，15 类完整替换及旧网络 23 类删除检查通过。

marble / Android 13 真机普通 untrusted_app 域（Linux UID 10227）完成两轮检查，宿主 APK 未修改或重装：

- 离屏 35 秒输出 57 帧、2574 命令；117 条运行路径摘要匹配，包含新增的 bootstrap.jar。HOME、phase 1000、BOOT_COMPLETED、PermissionController、既有网络与存储权限检查、虚拟键盘、alarm（lateMs=6）及 AppSearch 均通过。
- 原测试新增断言误将尚未迁移的 SystemUI 旧标记也视为 SystemServer 失败，因此原始 startup-boot-accepted.log 退出 1。将断言限定到 SystemServer 后，复用该轮完整 35 秒现场执行全部后置检查，通过并记录为 startup-offscreen-recheck.log；没有为断言修正再启动一轮手机。
- 独立一轮可见启动后，WebMonkey 实际显示 https://example.org/ 正文，已查看截图，英文、中文和法文正常；部分其他文字仍缺字。SystemUI 单次启动；收集的 21 个客体 PID 在退出后全部消失，remaining=[]。

日志均在忽略目录 gfxprobe/out/：runtime33/startup-{pack,services-final}.log、runtime33/startup-boot-accepted.log、runtime33/startup-offscreen-recheck.log、runtime33/startup-https.log，以及 local/resolver-20261231-212944/ 的 viewport.png 与 result.json。删除全局兼容位的失败试验保留为 startup-boot-final.log，不作为最终包验收结果。

最终包 out/local-system.zip 与手机私有 files/local-system.zip 已匹配检查；前轮备份为 out/runtime33/wifi-good.zip。关键条目摘要：

| 条目 | SHA256 |
| --- | --- |
| system/framework/services.jar | cd78f5c57a16295617fa618b0a3b2d42d5bf4ca17e39ac689ed0184125e80917 |
| system/etc/container/services33.json | c6ae6707e15544b5965191cab1828b9b1cd65ec1bc76e88d62f2843d80545f64 |
| data/bootstrap.jar | b47da92167953444a42888ea09951bbbbf076ec614cff724075e9861a92629ed |

复现（仓库 gfxprobe/）：

    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 tests/local_sf/system.py 192.168.31.124:5555 --home --window --seconds 35
    python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555

手机只操作自家 APK 的 /data，不使用 su，不改宿主设置或其他应用，不触碰 system/vendor 分区。原镜像只读，不改 loader/假根，不依赖 Debian 在线。

## 剩余工作

本轮替换启动主类族，没有替换整个 services.jar。接下来主攻 AMS/ProcessList/ActiveServices 的进程和服务启动适配，继续按服务族换公开实现与自有后端，再逐项消除其余服务对旧全局位的读取。SystemUI/资源、媒体与存储 Provider、KeyChain 和其他 HAL 仍需后续处理；本轮日志仍有 KeyChain、下载 Provider 和部分服务启动错误，核心验收通过不表示这些功能已齐。未重测中文输入、物理切网和旧传输回退，不扩大本轮验收范围。

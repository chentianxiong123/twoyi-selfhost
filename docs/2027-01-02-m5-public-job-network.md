# 公开任务调度网络约束替换

`ConnectivityController` 整组 10 类、87 方法已替换为固定公开 QPR3
services.jar 的原始实现，不改公开方法。`jobs33.py` 接入 `services33.py`，
`ProcessDex` 删除旧类并检查外部对已删除成员的引用。
联网能力继续来自现有自研 guest Connectivity/Policy 服务，观察宿主 APK 的默认网络，
不控制宿主路由。两仪的 `mNetworkServicesAvailable` 与无网络降级分支已删除。
旧 `ro.twoyi.bringup_minimal` 直接读取类从 4 减到 3：DeviceIdleController、
BatteryStatsService、SyncManager；全局属性仍不能删除。

只做一次针对本改动的手机离屏运行：SystemBoot 45 秒，总耗时 47.6 秒，exit0。
普通 untrusted_app / UID10227 中，HOME 经真正的 JobScheduler Binder 提交两个任务：
`NETWORK_TYPE_ANY` 任务实际收到带真实 Network 的 onStartJob；要求 Wi-Fi Aware 的
任务在这次短观察中未执行且保持 pending。未强制执行、未设置绕过网络的 deadline，
检查后只取消这两个任务。日志为 `jobs online=1 network=real unavailable=pending passed`。
系统绘制 68 帧，未见 FATAL/进程提前退出，结束 UID10227 无进程。
这不代表全部 JobScheduler、离线恢复或长期后台调度已验收；本轮没有重复浏览器回归。

当前系统包 `gfxprobe/out/public-jobs/system.zip`，SHA256
`ea19e3b61dca2ce65b1cf6b781f9e1b2c6d5be824eaef5d8cdf352f7788bbd1a`；
services.jar `9552b52f6424e347d0da349d1acd1214400f9f27ad0354f1c69c41832595a351`。
宿主保持 `out/merged-post/host/container.apk`，无 APK 安装、无完整 ZIP 上传，
尾部更新 7,698,006 字节；仅更改 services、来源清单和带定向检查入口的 HOME。
正常 b 的 packages.xml 摘要/inode/mtime 保留，未操作宿主 system/vendor、未用 su。
后续现成 system runner 用 `--staged`，防止旧默认 ZIP 覆盖。

原始日志/差量脚本在忽略目录 `gfxprobe/out/public-jobs/`。
复现此定向检查：启动 SystemBoot 45 秒，在 role5 出现后、BOOT_COMPLETED 前创建
本包 `files/b-test/data/check-jobs`；它不启用 check-services 的其他检查。
HOME 的检查服务受 BIND_JOB_SERVICE 保护，正常启动不主动提交检查任务。
下一步继续替换剩余系统服务；SystemUI、WebView provider、其他兼容组件和
Keystore、Linux UID 隔离等缺口仍在。

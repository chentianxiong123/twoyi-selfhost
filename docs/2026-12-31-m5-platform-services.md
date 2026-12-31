# Android 13 系统服务 JNI 切换与浏览器输入回归

默认 `--system` 在[输入栈切换](2026-12-31-m5-inputreader.md)之上，改用同一 Google default API 33 ARM64 r02 中的 `system/lib64/libandroid_servers.so`。输入 SHA-256 为 `7f81bcc5eed99774172a27784e79e0f6591b0397e20b32c58c5a606f5c298bd4`，解包后与[清单](../gfxprobe/tests/local_sf/sdk33.sha256)逐项比对。没有修改 SDK 库或原样本。**只替换系统服务的原生库，Java 的 `services.jar` 仍来自兼容样本。**

## 运行方式

[Bootstrap](../gfxprobe/tests/local_sf/server/Bootstrap.java) 在与 SystemServer 相同的客体类加载器中先加载 `android_servers`，接着[注册容器电源接口](../gfxprobe/tests/local_sf/server/power.cpp)，再进入 `SystemServer.main`。保留 SDK 的 `nativeInit` 和 InputDispatcher → PowerManagerService 的用户活动回调。[AOSP 13 注册表](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r1/services/core/jni/com_android_server_power_PowerManagerService.cpp) 的四个休眠接口只约束客体：Java 层管理唤醒锁，底层不申请内核锁、不控制宿主自动休眠，强制休眠返回 false。`nativeWaitWakeup` 返回负值让 BatteryStats 的唤醒原因监听线程正常结束；返回 0 会被当成一次原因未知的唤醒。宿主电源策略不变。

旧 `services.jar` 还调用 `TwoyiOfflineVpnManagerService` 的八个专有 JNI 方法。只在该 Java 类存在时注册兼容接口；查询不到隧道，建立/配置等请求明确抛 `IllegalStateException`，构造函数捕获并记录不可用。不访问 TUN，不提供 VPN，不宣称客体网络服务已经替换。正常浏览器联网使用现有容器 DNS 和宿主应用联网能力。

## 真机核对

2026-12-31，marble / Android 13，普通应用域 UID 10227。已装宿主 APK 不变，客体更新在其私有目录，测试使用 `files/b-test`。下表的记录在本机 `gfxprobe/out/`，截图和二进制不入库。

| 场景 | 观察 | 记录 |
| --- | --- | --- |
| 离屏冷启动 | 35 秒 65 帧 2913 命令；102 个路径校验、9 个角色、6 HAL、8 项权限、HOME、SystemUI 单次启动、phase 1000、开机广播、虚拟键盘、AppSearch、闹钟（本次晚 14 ms）通过；唤醒监听只退出一次 | `runtime33/server-boot.log`、`runtime33/server-guest.log` |
| WebMonkey HTTPS | 默认公开 Binder、自研 DNS 返回 4 条地址；可见 example.org 英中法正文，另有缺字；20 个客体 PID 退出后无残留 | `local/resolver-20261231-160244/` |
| 点击 → 中文输入 | 移除网页 autofocus，焦点检查后点击宿主容器中央；客体 DOWN/UP 均被接受，WebView 收到可信点击才聚焦。19 项 InputConnection 检查、27 条网页事件，中文、emoji、选区及跨框焦点通过；21 个客体 PID 全退，临时 ADB reverse 已撤销 | `local/ime-20261231-161054/` |

沿用[SDK 与构建依赖](2026-12-31-m5-art-framework.md)。在 `gfxprobe/` 下执行，实屏检查要求自家容器已退出、手机已解锁、私有应用库已有 WebMonkey：

```sh
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build_activity.sh home
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py "$serial"
python3 tests/local_sf/ime_check.py "$serial"
```

## 还不能脱离样本的原因

本次包中可在 DEX 字符串中直接定位到定制行为的外部文件包括 `framework.jar`、`services.jar`、`SystemUI.apk`、`service-connectivity.jar` 和 `service-wifi.jar`；自研 `bootstrap.jar` 也有上述兼容类的可选查找。启动日志显示仍使用定制最小服务启动、无 vold 存储、合成网络状态。还有 KeyChainService、DownloadsProvider 缺失和客体 shell fork 失败。字符串扫描无法判定所有组件来源，102 只是路径数。

下一步优先对齐同版公开 `framework.jar`、服务接口和资源，把容器的启动裁剪从旧 SystemServer 移出；[此前混搭失败](2026-12-31-m5-art-framework.md)的 `IDisplayManager.getDisplayIds()` 是第一处需要核对的接口。部分 HAL 入口、SurfaceFlinger、WebView 和其他共享库也还取自样本。未复测旧后端、长期待机或所有应用，未编完整 AOSP 镜像。

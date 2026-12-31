# 默认系统包切换公开 Android 13 QPR3 Framework

默认 `--system` 的 `system/framework/framework.jar` 改用 Google 公开 AOSP GSI 中的原样文件，替换两仪样本的同一路径。只提取文件，不启动或刷入 GSI，不编完整 AOSP；手机写入仍限于普通宿主应用的私有 `/data`。`services.jar`、SystemUI、Framework 资源和其他部分组件仍来自兼容样本，当前还不能脱离该样本。

## 版本与复现输入

来源：[Google Android 13 GSI 发布页](https://developer.android.com/topic/generic-system-image/releases#13-stable)，选择 ARM64 的 AOSP 包，未选择 GMS 包。固定构建 `TQ3A.230805.001.A3/10454027`，与旧样本 `TQ3A.230805.001.S2` 同属 QPR3。

| 输入 | SHA-256 |
| --- | --- |
| `aosp_arm64-exp-TQ3A.230805.001.A3-10454027-66e107ed.zip`（832,870,349 B） | `66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905` |
| `system/framework/framework.jar`（37,332,928 B） | `d61bc927fbbda581c1e9b6dbb0a08acbc42c218b69a7c666f7e3d9231e447a1d` |
| `system/etc/NOTICE.xml.gz` | `475b4139c06a9aac7a6335ffbe981a13fc73f23d551fea21d0ee35f892c9c850` |

[framework33.py](../gfxprobe/tests/local_sf/framework33.py) 校验整包 SHA，临时解出固定包内的 raw ext4 `system.img`，用 `debugfs` 只读提取 Framework 和 NOTICE；不挂载镜像。缓存位于 `~/.cache/android-container/qpr3-java/`，NOTICE 在客体包内保存为 `system/etc/licenses/NOTICE.qpr3.xml.gz`。首次准备后删除临时镜像；本机调研用的额外解包副本不入库。缓存文件、打包文件及手机实际解包路径均核对摘要。

之前 SDK default API 33 r02 的 Framework 需要 `IDisplayManager.getDisplayIds()`，与当前 QPR3 服务的 `getDisplayIds(boolean)` 不兼容。此次公开 QPR3 文件使用后者。两者都是 API 33，API level 相同不能替代 Binder/内部类接口配对。平台原生库仍沿用已验证的 SDK r02 组件，[17 个 SDK Camera 类](2026-12-31-m5-art-framework.md)继续在此 Framework 前加载，与 Camera JNI 配套。没有改写公开 `framework.jar`，也没有保留旧 `ActivityThread`、`ViewRootImpl` 的两仪方法实现。

## 标准 ViewRoot 所需的音效状态

第一轮冷启发现：标准 `ViewRootImpl` 构造时调用 `AudioManager.areNavigationRepeatSoundEffectsEnabled()`；当前最小服务集未启动 AudioService，因空指针使 HOME 和 SystemUI 重启。旧 Framework 中的专用分支曾掩盖这一缺口。

[AudioStatus.java](../gfxprobe/tests/local_sf/server/AudioStatus.java) 在客体发布范围有限的 UI 音效端点：导航重复音效、HOME 音效及音效资源加载均返回 false；单向 UI 音效提示不播放，首次收到时明确记录丢弃。操作码从同一 Framework 的 `IAudioService.Stub` 读取，检查描述符、参数长度及单向/同步调用形态。音量、设备、路由、录音和播放等其他操作返回未实现，不虚构播放或设备成功。它没有音频硬件后端，也不是完整 AudioService。没有访问宿主音频设置或向宿主申请音频设备。

## 验收方式

沿用[系统服务和浏览器输入检查](2026-12-31-m5-platform-services.md)，在 `gfxprobe/` 中执行：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
serial=192.168.31.124:5555
bash tests/local_sf/build_activity.sh home
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py "$serial"
python3 tests/local_sf/ime_check.py "$serial"
```

沿用既有构建依赖，首次准备需要约 833 MB 下载和临时解包空间。所有第三方输入保留其原许可和 NOTICE；仓库只提交自研提取、适配源码与摘要，不分发 GSI 或由其提取的二进制。

## 真机结果

2026-12-31，marble / Android 13，宿主 `io.androidcontainer.localsf`，普通 `untrusted_app` 域、Linux UID 10227。未重装宿主 APK，使用隔离 `files/b-test`；正式 `files/b` 会话保留。本轮不调用 su，不改宿主分区、设置或其他应用。结果位于本机 `gfxprobe/out/`，未入库截图、镜像或二进制。

| 场景 | 结果 | 本地记录 |
| --- | --- | --- |
| 最终包离屏冷启 35 秒 | 57 帧、2698 命令；104 条现场路径摘要、9 角色、6 HAL、8 项权限检查通过；HOME、SystemUI 单次启动、phase 1000、开机广播、键盘 a/Shift+A、AppSearch 空查询通过；普通闹钟本次晚 8 ms | `runtime33/qpr3-boot-final.log`、`runtime33/qpr3-guest-final.log` |
| WebMonkey HTTPS | 自研 DNS 返回 4 条地址；人工查看截图可见 example.org 中英法正文，其他部分文字仍缺字；20 个客体 PID 退出后无残留 | `local/resolver-20261231-164854/`、`runtime33/qpr3-https.log` |
| 真实点击 → WebView 中文输入 | 19 项 InputConnection 检查、27 条 DOM 事件；中文组合、emoji、选区和跨框焦点通过；21 个客体 PID 全部退出，临时 ADB reverse 已撤销 | `runtime33/qpr3-ime.log`、`runtime33/qpr3-ime-server.log` |

第一轮失败属于缺少客体音效服务；补上范围有限的端点后通过最终包检查。其间添加过用 HOME 反射查询隐藏音效 API 的检查，因标准隐藏 API 策略拒绝而删除；没有放宽隐藏 API 策略。最终由标准 ViewRoot 正常构造、HOME/SystemUI 稳定及真实浏览器交互验证该路径。音效提示的首次丢弃日志是否出现取决于应用是否发送提示，不用它证明实际播放。KeyChainService、DownloadsProvider 缺失和客体 shell fork 失败仍存在，与替换前相同；未重新验收所有桌面功能、旧后端、音频或任意第三方应用。

## 剩余依赖

下一步是把 `services.jar` 的启动裁剪、无 vold 存储和网络适配移到自研层，再切换公开服务实现；SystemUI 仍含最小组件裁剪。Framework 资源、其他启动类路径 JAR、部分 HAL、SurfaceFlinger、WebView 等仍需逐项核对和替换。公开 Framework 能运行不代表所有这些组件都已独立，也不代表音频或任意 APK 已兼容。

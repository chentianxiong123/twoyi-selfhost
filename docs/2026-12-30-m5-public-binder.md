# 系统桌面默认切换 Binder/HIDL 传输与独立 DNS（2026-12-30）

Android 13 系统桌面现在默认由自研 Registry 启动公开源码的用户态 Binder broker。
客体普通 Binder 和 HIDL 有独立上下文，不再启动兼容镜像内的 `bcs/bis` 服务。
[独立 DNS](2026-12-30-m5-independent-resolver.md) 也改为默认，关闭旧 `twoyi_hal`
监听。`--ez nativeBinder false` 和 `--ez nativeDns false` 可以分别回退，按会话
生效，失败不会静默切换。非系统的旧图形演示仍用兼容路径。

## 替换到哪一层

公开的 [MIT Binder 实现与构建说明](../gfxprobe/binder/README.md) 提供客户端和
broker 核心。自研 `libcontainer_binder.so` 适配镜像驱动 ABI，Registry 启动时
设置身份回调。`pack.py` 仅改客体输出副本，给带 PT_INTERP 的入口添加首项依赖，
跳过 linker；system 和 vendor 两个命名空间分别带库。应用、SystemServer 和
Zygote 的 DNS 适配仍生效。无 AOSP 镜像编译，未换底包，未改原镜像和 loader。

客体普通 Binder 使用启动表核实 PID 与启动时间，映射已登记的客体 UID。
HIDL 按已有 hwservicemanager 的规则使用已校验的同应用 Linux UID。若给 HIDL
也传 guest UID 1000，ISensors 注册会被拒绝。本轮保留该权限检查，HIDL 启动
还要等 broker 真正完成握手。所有进程仍共享宿主普通应用 Linux UID。

仍需兼容镜像的 `libbinder.so` / `libhidlbase.so` 上层 API、`hwservicemanager`、
定制 Bionic、Framework、ART 等；DNS 只覆盖已测 getaddrinfo 族。下一项优先
替换 HIDL 服务目录和发布/查询规则，保留图形 HAL、传感器注册和拒绝路径作验收。
不把上游组件称为完全自研，不以本轮结果推断通用镜像已可启动。

## 真机结果

marble / Android 13，普通 `io.androidcontainer.localsf`，隔离 `files/b-test`。
手机只写自家 `/data`，没有 su、宿主系统分区或设置修改。独立 observer 成功查询
SurfaceFlinger、应用包 `android` UID 1000、480×800 默认窗口，未授权存储读写被拒绝。
新模式检查三个新端点和两套旧目录均无 `bcs/bis`；回退要求两个旧目录都能看到它们。

| 最终场景 | 实屏及解析 | HWC 帧 | 窗口租借峰值 |
|---|---|---:|---:|
| 默认 HTTPS example.org | 4 地址，正文可见 | 87 | 22 |
| 默认 `.invalid` | error 7，`ERR_NAME_NOT_RESOLVED` | 88 | 25 |
| 旧 Binder + 旧 DNS | 通道 2 返回 4 地址，正文可见 | 81 | 17 |

最终包另跑 35 秒无界面启动，234 帧、8931 条命令。PermissionController 八项、
HOME 首绘、SurfaceFlinger、phase 1000 与 BOOT_COMPLETED 均通过。

浏览器每轮记录到 20 个客体 PID，WebViewLoader 已提前结束，退出时另外 19 个均回收。
三轮 SystemUI 各启动一次，未见 ART abort、渲染器崩溃或 ANR。实屏和日志保存在
`gfxprobe/out/local/resolver-20261230-{225942,225904,230018}/`（不入库）。

开发中负例曾出现错误页已画出但 SystemUI 随后崩溃，另一次 WebView 跟着退出。
410×86 Toast 同时需要第 23、24、25 个窗口槽，超过旧上限 24。现设 32，保留
独立 64 MiB 窗口预算、租约和帧引用检查；负例峰值实测 35,759,872 字节。
脚本增加延时、原生崩溃、SystemUI 重启、浏览器存活和 Zygote 子进程核对。
一次级联故障中出现过 `getAndExecuteCommand ... -14`，修复后未再观察到，
尚未独立定位该错误；未做长期压力验收。

## 复跑

在 `gfxprobe` 目录按[完整构建顺序](2026-12-30-m5-browser-input.md#构建与复跑)
构建，需 `patchelf` 和 `readelf`。手机自家应用库中需已有 WebMonkey。先退出当前会话：

```sh
python3 tests/local_sf/system.py 192.168.31.124:5555 --install --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --negative
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --legacy
```

首条完整安装并投放系统 ZIP；若已投放匹配版本，用 `--staged` 替代 `--install`。
浏览器脚本默认不传任何传输开关，检查默认行为；网页正文和具体错误文字仍须看实屏。

# 自研网络管理边界与旧控制服务移除

本轮从默认系统包的 `services.jar` 实际删除 20 个样本类，范围为 `TwoyiOfflineNetworkManagementService`、`TwoyiOfflineVpnManagerService`、`TwoyiControlService` 及其内部类。自研 `NetworkControl` 承接前两者的标准 Android 13 Binder 接口；旧控制服务不再启动。`Bootstrap` 与电源 JNI 取消对旧 VPN 类的查找及 8 个专用 native 方法绑定。

**SystemServer 主类及其启动裁剪仍来自样本**，本轮只改两个服务创建点和一个控制服务启动调用。`TwoyiOfflineNetworkPolicyService`、`service-connectivity.jar`、`service-wifi.jar` 仍未替换，不能称整个网络栈或 SystemServer 已独立。此前已切换的公开 Framework、存储类、运行库和图形输入实现保持在默认包中。

## 实现和行为

[NetworkControl.java](../gfxprobe/tests/local_sf/server/NetworkControl.java) 是自研 Binder 端点，发布在客体私有服务目录，不连接宿主 Binder/netd，不打开 TUN，不配置宿主网络。普通 socket 使用宿主 APK 的网络能力，自研 DNS 通道维持原路线。这里的能力查询只描述客体自身能管理的后端，不代表宿主的防火墙、VPN 或转发状态。

| 请求 | 行为 |
| --- | --- |
| 带宽控制能力、调用者是否为常开 VPN 应用 | 返回 false，无相应客体后端 |
| 客体网络接口、转发和防火墙状态 | 仅客体系统身份可查；自身管理列表为空、功能未启用 |
| 网络观察者 | 仅客体系统身份可注册，Binder death 跟踪，最多 32 项；没有客体接口变化可发送 |
| VPN 配置、常开包和 lockdown 状态 | 要求 `CONTROL_VPN`，只支持 user0；返回没有配置/功能关闭 |
| StrictMode 默认明文策略 | 仅自身 UID 或客体系统身份可请求；策略 0 表示无需规则，幂等完成，不声称有强制后端 |
| StrictMode 非默认明文策略 | 明确抛不支持，不伪装完成内核日志或阻断 |
| 改路由、接口、防火墙、共享网络或建立 VPN | 无授权先抛权限错误，获准调用仍抛不支持 |

端点从公开 QPR3 Framework 的 AIDL Stub 解析事务号，要求网络管理 55 个、VPN 25 个方法且编号唯一；不依赖原服务实现。同步查询核对接口 token 和尾部数据；不接受错误的一向调用。客体应用与服务仍共享宿主 Linux UID，这些 Binder 身份检查不构成 Linux 用户隔离。

首轮真机暴露了 StrictMode 的初始化调用：所有应用绑定时都会对自身 UID 提交默认明文策略，原来一概限制系统调用会令 PermissionController 和 SystemUI 启动失败。修正只允许上述无需规则的默认状态；新增跨 UID 拒绝及非默认策略明确失败检查。失败包已先恢复上一轮已通过版本，再投放修正版。

## 构建范围

[network33.py](../gfxprobe/tests/local_sf/network33.py) 从已替换存储类的派生 JAR 提取单个 SystemServer，核对两个构造位置与旧控制入口，分别改为自研端点创建和删除旧启动调用。[NetworkDex.java](../gfxprobe/tests/local_sf/NetworkDex.java) 删除 20 类，检查剩余类的父类、接口、字段、方法签名和指令引用中没有这三组被删服务；原其他类与资源保留。它不会把剩余样本类改名后当作自研类。

继续使用固定输入：公开 QPR3 GSI 的 `services.jar` SHA `7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef`；样本输入 SHA `87e28bb5e72bd2d3d28d73cff36584d943f5584e4af707dee13bda0b017d6346`。派生产物、改动范围与剩余来源随 `system/etc/container/services33.json` 打包。单线程排序汇编；Java 堆限 384 MiB，编译并发不超过 2。第三方 DEX、JAR、反汇编和镜像不入库。

最终派生 `services.jar` SHA：`c027fa19513aa9547f4029c053ea6f7ec4090b91dd9e61f31cd6b81cac1b572a`。独立生成和最终打包的摘要一致。

## 真机结果

2026-12-31，marble / Android 13，`io.androidcontainer.localsf` 普通 `untrusted_app`，Linux UID10227；使用 `files/b-test`。本轮未重装宿主 APK。

| 检查 | 结果 | 本机记录，未入库 |
| --- | --- | --- |
| 修正版离屏冷启 35 秒 | 54 帧、2636 命令；106 路径摘要；HOME、SystemUI 单次启动、PermissionController、phase1000、BOOT_COMPLETED 通过 | `gfxprobe/out/runtime33/network-boot-final.log` |
| 客体 HOME 独立进程调用 | 3 项无后端能力查询、6 项越权拒绝、1 项畸形 payload 拒绝、自身默认策略成功与非默认策略明确不支持，全部通过 | `network-guest-final.log` 中 `network controls capabilities=3 unauthorized=6 malformed=1 cleartext-default=1 unsupported=1 passed` |
| 既有系统服务 | 4 类存储越权拒绝、虚拟键盘、AppSearch 空查询通过；普通闹钟本次晚 15 ms | 同上 |
| 原版 WebMonkey HTTPS | DNS 返回 4 地址；人工查看 example.org 截图，中英法正文正常，部分其他文字仍缺字；SystemUI 单次启动；20 个客体 PID 退出后无残留 | `out/local/resolver-20261231-173511/`、`runtime33/network-https-final.log` |

完整 NDK 构建、Java/DEX 打包、Python 编译和 `git diff --check` 通过。本轮未重跑中文输入、旧后端回退、下载或媒体功能；先前缺失的 MediaStore、DownloadsProvider、KeyChainService 和客体 shell fork 等仍未解决。

下一步继续替换客体网络策略和 Connectivity 状态/回调适配，再把剩余启动裁剪迁到公开 SystemServer。不能只删去两仪字符串就称独立，也不把没有 netd 的实现当作完整系统级网络管理。

复现，在 `gfxprobe/`：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
serial=192.168.31.124:5555
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build_activity.sh home
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py "$serial"
```

手机只使用普通应用域和自家 `/data`；不调用 su，不改宿主设置或分区，不改 loader/假根，不编完整 AOSP 镜像。本轮不提供 VPN、抓包、宿主网络控制、客体独立网络命名空间或独立 UID 隔离。

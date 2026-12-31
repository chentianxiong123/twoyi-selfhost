# 自研网络策略服务替换

默认系统包不再启动或包含 `TwoyiOfflineNetworkPolicyService` 及两个内部类。`netpolicy` 由自研 [PolicyControl.java](../gfxprobe/tests/local_sf/server/PolicyControl.java) 承接公开 Android 13 QPR3 的 `INetworkPolicyManager`，SystemServer 的进程内策略接口也改接自研实现。加上前轮，网络管理、VPN、控制、策略共四组 **23 个样本类实际删除**。

仍未替换的是定制 Connectivity、网络统计、Wi-Fi 和 SystemServer 主类及启动裁剪；本轮不能称整个网络栈独立。普通 socket 和 DNS 继续使用已有宿主 APK 网络路线。

## 接口和能力

| 范围 | 实现 |
| --- | --- |
| Binder ABI | 从固定公开 Framework Stub 解析 26 个事务；校验 token、同步标志和已支持查询的尾部数据 |
| 应用自身后台限制状态 | 要求 ACCESS_NETWORK_STATE；返回客体未安装后台限制规则，不代表宿主策略 |
| UID 策略、策略列表、限制状态查询 | 按请求核对 MANAGE_NETWORK_POLICY、OBSERVE_NETWORK_POLICY、网络栈权限等；查询仅反映空的客体策略库 |
| 策略监听 | 要求 OBSERVE_NETWORK_POLICY 或 CONNECTIVITY_INTERNAL；Binder death 跟踪、最多 32 项、重复注册幂等；策略不可变，因此没有变更事件 |
| 修改 UID 策略、Data Saver、设备空闲网络控制等 | 无权限先拒绝；有权限仍抛不支持，不伪装完成 netd/配额控制 |
| 订阅计划 | 不提供运营商授权或订阅后端；获准的计划操作明确报不支持；仅系统身份可查询空的 owner |
| 进程内接口 | 固定公开 NetworkPolicyManagerInternal 基类 + 自研生成的 PolicyLocal 子类，9 个抽象方法签名逐项核对 |
| 内部生命周期 | 电源允许名单与 admin-ready 是通知，无规则后端，只记录 advisory；空 user0 重置和空计费限制幂等完成；非空计费限制和开启 standby 网络强制执行明确报不支持；机会配额返回 UNKNOWN=-1 |

这些接口只存在于客体私有服务目录，不连接宿主 Binder/netd，不改接口、路由、流量规则或宿主设置。客体仍共享宿主 Linux UID；Binder 权限不等于独立 Linux 用户隔离。

getNetworkPolicies 要求特权 phone-state 权限，较公开实现的普通 phone-state/app-op 回退更严格；没有提供运营商授权回退。公开基类的静态 blocked-reasons helper 仍引用保留的 NetworkPolicyManagerService$UidBlockedState，本轮未替换整个标准 NetworkPolicyManagerService 类族，也不实例化它。

## 构建

[network33.py](../gfxprobe/tests/local_sf/network33.py) 修改剩余样本 SystemServer 中的策略创建点，将原本单独注册 LocalServices 的调用合入 PolicyControl.create(Context)。公开基类来自与 Framework/存储相同的固定 QPR3 GSI，来源和原始摘要见[公开存储替换](2026-12-31-m5-public-storage.md)。

[NetworkDex.java](../gfxprobe/tests/local_sf/NetworkDex.java) 从各 DEX 删除旧策略三类和旧基类，再加入公开基类、自研子类与修改后的 SystemServer；检查剩余父类、接口、字段、方法签名和指令引用不存在四组删除服务。清单仍保存所有 23 个删除类与剩余样本范围。排序输入、单线程汇编，Java 堆不超过 384 MiB；第三方源码、DEX、JAR 和反汇编不入库。

最终派生 services.jar SHA：99266646ef67f598c2f25ab2950478c4435b0733215ccec1e6c9564a1bb3caf4。独立构建与打包均核对这一摘要。

## 验证

marble / Android 13，普通 untrusted_app / Linux UID10227，自家 files/b-test；未重装宿主 APK。

- 最终包离屏冷启 35 秒，59 帧、2569 命令；通过 HOME、SystemUI 单次启动、PermissionController、phase1000、BOOT_COMPLETED，106 路径摘要核对。
- [PolicyCheck.java](../gfxprobe/tests/local_sf/home/PolicyCheck.java) 在 HOME 独立进程执行真实 Binder 调用：自身状态成功，11 项越权请求拒绝，1 项多余 payload 拒绝。事务号逐项对照固定公开 QPR3 DEX。HOME 仅新增普通 ACCESS_NETWORK_STATE 权限。
- 前轮网络管理/VPN/StrictMode、四类存储越权拒绝、虚拟键盘、AppSearch 空查询继续通过；普通闹钟本次晚 13 ms。
- 原版 WebMonkey 打开 HTTPS example.org，DNS 返回 4 地址；人工确认中英法正文可读，其他部分语言仍缺字。SystemUI 单次启动，20 个客体 PID 退出后 remaining=[]。

本机未入库记录：gfxprobe/out/runtime33/policy-boot-final.log、policy-guest-final.log、policy-pack-current.log、policy-https-final.log；浏览器截图、日志及进程回收清单在 gfxprobe/out/local/resolver-20261231-180509/。Java/DEX 构建、Python 编译和 git diff --check 通过。本轮没有 native 改动，未重建 NDK；未重跑输入法、旧后端回退、下载或媒体；既有 DownloadsProvider、MediaStore、KeyChainService 和 shell fork 等缺口仍在。

下一步集中替换 service-connectivity.jar 的网络状态、回调及统计初始化链，再处理 Wi-Fi 和公开 SystemServer 启动裁剪。不能仅把类名改掉或删除字符串就称已摆脱样本。

复现（gfxprobe/）：

    root=/home/a1/android-container-reference/guest13/erofs_out
    serial=192.168.31.124:5555
    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py "$root" --system
    python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
    python3 tests/local_sf/resolver_ui.py "$serial"

手机只写自家 /data；不使用 su、不碰宿主 system/vendor 分区，不改 loader/假根，不编完整 AOSP 镜像。

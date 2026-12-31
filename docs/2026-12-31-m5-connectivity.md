# 自研默认网络状态与回调

默认系统包的 connectivity 已改用自研服务，实际删除 TwoyiOfflineConnectivityService 类族 21 类和 TwoyiNetworkValidator 两类。加上前轮网络管理、VPN、控制和策略，网络替换累计删除 **46 个样本类**。service-connectivity.jar 中的统计、tethering、未选中的标准类以及定制 Wi-Fi 仍保留；SystemServer 主类和其他启动裁剪也未完成替换。

## 实现边界

[HostNetwork.java](../gfxprobe/tests/local_sf/HostNetwork.java) 在宿主 APK 注册公开的默认网络回调，仅申请普通 ACCESS_NETWORK_STATE 权限。等待真实 NetworkCapabilities 和 LinkProperties 到齐后，向自家客体目录的 data/host-network 原子写入版本化快照；每两秒刷新心跳，退出前注销回调并等待写入线程结束。

[NetworkSnapshot.java](../gfxprobe/tests/local_sf/network/NetworkSnapshot.java) 使用明确字段格式，跨进程不传 vendor Parcel：真实网络句柄、能力/传输位、阻断状态、带宽、接口、地址、DNS、路由、MTU 和网络代理。SSID、BSSID、TransportInfo、owner UID 等不传入。读取有版本、大小、计数、地址和新鲜度校验；超过 6.5 秒或读取失败后视为离线。私有 DNS 状态、NAT64 和 stacked links 等暂未投射，不能称完整 LinkProperties 复制。

[ConnectivityControl.java](../gfxprobe/tests/local_sf/server/ConnectivityControl.java) 在客体 SystemServer 中读取快照、匹配请求和派发回调，不调用宿主网络管理端点。

| 范围 | 行为 |
| --- | --- |
| 默认网络查询 | 反映宿主 APK 实际默认网络，含其真实句柄；当前可见网络清单最多一个，不枚举所有物理网络 |
| VALIDATED、计费与阻断 | 来自宿主实际能力/阻断回调；没有自造在线或验证结论 |
| NetworkCallback | 默认、LISTEN 和可匹配请求；公开 CallbackHandler 按 available、capabilities、link properties、blocked 顺序展开首次通知，后续发送变化/lost |
| 请求生命周期 | UID/包名校验；每 UID 最多 100、总计 256；token death、释放、超时移除；曾满足的请求不再触发初始超时 |
| requestNetwork | 只能观察并匹配 APK 默认网络，不能唤起另一个宿主网络；其他类型/后端控制明确拒绝或报不支持 |
| 权限 | 状态要求 ACCESS_NETWORK_STATE；请求另核对 CHANGE_NETWORK_STATE；跨 UID、调用包名和管理请求分别检查 |
| 默认代理 | 按 ActivityThread 启动要求允许无网络状态权限的应用查询；仅返回此 APK 默认网络的代理或已匹配网络的代理 |
| 管理 | 无宿主开关、接口配置、路由修改、netd、防火墙、VPN、配额或蜂窝激活后端 |

流量活动监控未实现：isDefaultNetworkActive 当前保守返回 false，不是已验证的宿主流量状态；诊断、keepalive、PendingIntent 请求、provider/agent 控制等未完成。85 个 AIDL 方法是已核对的接口数，不代表 85 项功能全部实现。指定 Network 的 DNS、socket 绑定以及物理 Wi-Fi/移动网络切换尚未验收。

普通 socket 和 DNS 仍使用已有宿主 APK 网络路径。客体进程仍共享宿主 Linux UID，Binder 中的 UID/权限检查不等于独立 Linux 用户隔离。

## 公开接口与构建

[connectivity33.py](../gfxprobe/tests/local_sf/connectivity33.py) 从固定公开 QPR3 GSI 提取 framework-connectivity.jar，只替换 IConnectivityManager、Default、Stub、Proxy 四个公开接口类；85 个方法签名和事务号逐项与现有 ABI 核对。自研生成的 ConnectivityBinder 继承该 Stub，统一转发到 ConnectivityControl。APEX 初始化器直接创建适配类，避免从 bootstrap 父 ClassLoader 反射查找子加载器类。

[ConnectivityDex.java](../gfxprobe/tests/local_sf/ConnectivityDex.java) 删除全部 23 个旧类，并检查剩余父类、接口、字段、方法签名和指令引用。来源、输出摘要和删除清单写入产物 system/etc/container/connectivity33.json。原镜像只读，不把第三方反汇编、JAR、APEX 或 APK 入库。

- 公开 GSI：TQ3A.230805.001.A3 / 10454027；下载地址和整个 ZIP 摘要沿用 [framework33.py](../gfxprobe/tests/local_sf/framework33.py)。
- tethering.capex SHA256：7f99d9abb72fae9f53fdd6bfb81dd60d8c43047c9b08278578c2e4dde04ab681。
- 公开 framework-connectivity.jar SHA256：2edf7c35fee49a193a829a7c9fb47c0716bfa636a4bc0c002614d2ec5b69e00f。

最终派生 framework-connectivity.jar SHA256：d39ff5ea1a6cb016113240487be62a099d3c629e28ab26eb5913c677229bee5a；service-connectivity.jar SHA256：0c39be1ef88c790df3ca41f18436bd1d0b66e821792a2989f1de2e5712992026。

## 最终真机结果

2026-12-31，marble / Android 13，宿主 io.androidcontainer.localsf，普通 untrusted_app、Linux UID10227；测试目录 files/b-test。以下结果来自包含有界快照读取、请求超时任务回收的最终包。

| 检查 | 结果 | 本机记录，未入库 |
| --- | --- | --- |
| 离屏冷启 55 秒 | 63 帧、2846 命令，109 路径摘要；HOME、SystemUI 单次启动、PermissionController、phase1000、BOOT_COMPLETED 通过 | gfxprobe/out/runtime33/connectivity-boot-final.log |
| HOME 独立进程 | 默认和 LISTEN 两个回调首次通知顺序、未匹配请求超时、5 项越权拒绝及畸形请求通过 | connectivity-guest-final.log，标记 connectivity default+listen=2 ordered=4 timeout=1 unauthorized=5 malformed=1 passed |
| 快照 I/O 故障 | 心跳过期后收到 lost，解除临时文件阻塞后重新收到完整通知；未切换手机实际网络 | 同上，stale snapshot lost / snapshot recovered |
| 既有服务 | 网络管理、VPN、netpolicy 和存储权限检查、虚拟键盘及 AppSearch 通过；普通闹钟晚 17 ms | 同上 |
| 原版 WebMonkey HTTPS | DNS 返回 4 地址；人工查看 example.org 截图，中英法正文显示；SystemUI 单次启动；21 个客体 PID 退出后 remaining=[] | gfxprobe/out/local/resolver-20261231-194600/；out/runtime33/connectivity-https-final.log |

宿主 APK 和系统包完整构建、最终安装及上述回归通过。部分语言仍缺字；MediaStore、DownloadsProvider、KeyChainService 和客体 shell fork 等既有缺口未解决。本轮未重跑中文输入、旧传输回退或物理切网。

## 复现

复现（gfxprobe/）：

    root=/home/a1/android-container-reference/guest13/erofs_out
    serial=192.168.31.124:5555
    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build.sh --bundle
    adb -s "$serial" install --no-incremental -r out/local/container.apk
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py "$root" --system
    python3 tests/local_sf/system.py "$serial" --home --window --network-recovery --seconds 55
    python3 tests/local_sf/resolver_ui.py "$serial"

network-recovery 仅在自家私有目录用目录占据原子写入临时文件名，制造本地快照 I/O 故障；观察过期 lost 后移除目录并等待恢复。它不切换手机实际网络，不能作为真实物理网络切换验收。

手机只写自家 /data，不使用 su、不碰宿主 system/vendor、不改宿主设置或其他应用，不改 loader/假根，不编完整 AOSP 镜像。下一步继续移除统计、tethering 和 Wi-Fi 私有服务，再收敛到公开 SystemServer 启动。

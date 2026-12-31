# 自研网络统计能力边界与旧统计实现移除

默认系统包已删除 TwoyiOfflineNetworkStatsService 及其空会话、provider callback 等 **5 个类**；网络管理、策略、Connectivity 与统计替换累计删除 **51 个样本专用类**。NetworkStatsServiceInitializer 的实现也已用自研发布代码替换。tethering、Wi-Fi、SystemServer 主类及其他未选择的类族仍保留，尚不能只克隆仓库就构建独立完整系统包。

## 实现与行为

[StatsControl.java](../gfxprobe/tests/local_sf/server/StatsControl.java) 承接公开 Android 13 INetworkStatsService 的 17 个事务入口。字节和包计数查询返回 TrafficStats.UNSUPPORTED（-1），不再把未测得的流量写成 0。客体应用仍共用宿主 APK 的 Linux UID，无法用宿主 UID 总流量代替各客体应用流量；本轮没有引入这种归属混淆。

| 范围 | 行为 |
| --- | --- |
| UID、接口、总字节/包计数 | 校验参数后返回 -1；其他 UID 查询同样返回 -1，不暴露宿主流量 |
| 移动接口清单 | 返回客体自身统计后端的空清单，不枚举宿主手机接口；公开 TrafficStats.getMobile* 方法对该清单求和仍返回 0，不能解释成测得宿主移动流量为零 |
| 数据层快照 | 拦截跨 UID 请求；自身查询明确报不支持，不生成空计量结果 |
| 历史会话 | openSession 保留 READ_NETWORK_USAGE_HISTORY 权限检查；公开应用入口核对包名和 flags，随后报不支持；不创建空历史会话 |
| 操作计数 | 检查 UID 和非负 count；count=0 幂等完成，非零报不支持 |
| UID 前后台、网络状态通知 | 仅客体系统身份，作为 advisory 接收；不声称开始计量 |
| provider、配额、持久化、强制更新、使用量回调 | 校验身份、包名或必要参数后明确拒绝/报不支持；不注册假 provider 或无效回调 |

目前没有每客体 UID 字节计量、历史记录、流量配额或 socket tag 归属后端。依赖这些能力的应用功能仍不可用；本轮没有验收数据用量页面。Binder 身份检查也不等于独立 Linux UID 隔离。

## 公开接口与构建

[netstats33.py](../gfxprobe/tests/local_sf/netstats33.py) 从固定公开 QPR3 GSI 的 framework-connectivity-t.jar 选择 INetworkStatsService、INetworkStatsSession 的接口/Default/Stub/Proxy 共 8 类；逐项核对 17 个服务方法、10 个会话方法及事务号。10 个会话方法只替换公开接口，未实现会话后端。自研生成的 StatsBinder 继承公开 Stub、转发到 StatsControl。自研初始化器仅发布 netstats 并初始化 TrafficStats，无原样本的构造逻辑和 dormant 真实服务创建方法。

[ConnectivityDex.java](../gfxprobe/tests/local_sf/ConnectivityDex.java) 复用既有 DEX 选择与引用校验流程，严格核对删除 5 类、替换初始化器及生成适配器的集合。公共 ABI 缓存提取和适配器生成扩展复用 [connectivity33.py](../gfxprobe/tests/local_sf/connectivity33.py)，原 Connectivity 两个派生 JAR 的摘要保持不变。

构建顺序为原镜像只读输入 → Connectivity 替换 → netstats 替换；两阶段各保留 sources.json。connectivity33.json 中 service-connectivity.jar 摘要描述中间产物，netstats33.json 记录该输入摘要与最终输出。最终手机展开目录校验覆盖 **111 个路径**，以 netstats 阶段的 service-connectivity.jar 为准。第三方 JAR、反汇编、镜像、APK 和截图不入库；Java 堆不超过 384 MiB，汇编/反汇编并发不超过 2。

- 公开 GSI：TQ3A.230805.001.A3 / 10454027，URL 与 ZIP SHA256 沿用 [framework33.py](../gfxprobe/tests/local_sf/framework33.py)。
- tethering.capex SHA256：7f99d9abb72fae9f53fdd6bfb81dd60d8c43047c9b08278578c2e4dde04ab681。
- 公开 framework-connectivity-t.jar SHA256：40561ccccb7e0e6ed5fbbfe174cb9fd574ccafee9831a5cc915c65c3bc80f040。
- 派生 framework-connectivity-t.jar SHA256：1decfb70b699a3d4589a0ee5f216ccafb505cbef55509d918a4f09b190cd86b5。
- 最终 service-connectivity.jar SHA256：3427aa3fab0fbba1c51a3ff8af87c4d9cd8f40738210f735477cd13898e9973a。

## 真机结果

2026-12-31，marble / Android 13，宿主 io.androidcontainer.localsf，普通 untrusted_app、Linux UID10227；使用 files/b-test。宿主代码未变，无需重装宿主 APK；只更新自家私有系统 ZIP。

| 检查 | 结果 | 本机记录，未入库 |
| --- | --- | --- |
| 离屏冷启 35 秒 | 62 帧、2832 命令；111 路径摘要；HOME、PermissionController、SystemUI 单次启动、phase1000、BOOT_COMPLETED 通过 | gfxprobe/out/runtime33/stats-boot-final.log |
| HOME 独立进程 | 16 项公开 TrafficStats 查询返回 -1；12 项权限拒绝、3 项不支持、3 项畸形请求及 count=0 幂等操作通过 | stats-guest-final.log，network stats unavailable=16 unauthorized=12 unsupported=3 malformed=3 no-change=1 passed |
| 既有服务 | Connectivity 回调/超时、网络管理与策略权限、存储、虚拟键盘和 AppSearch 通过；普通闹钟晚 9 ms | 同上 |
| 原版 WebMonkey HTTPS | DNS 返回 4 地址；人工查看 example.org 截图，中英法正文正常，部分其他文字仍缺字；SystemUI 单次启动；21 个客体 PID 退出后 remaining=[] | gfxprobe/out/local/resolver-20261231-200354/；out/runtime33/stats-https-final.log |

本轮两个真机检查均首轮通过；公开接口提取、Java 编译、DEX 汇编和系统打包通过。完整构建日志在 out/runtime33/stats-home-build.log、stats-pack.log。Python 编译与 git diff --check 通过。

下载、媒体、KeyChain 和客体 shell fork 等此前缺口仍在；本轮不重新声明中文输入、旧后端回退或物理切网验收。下一步继续替换 tethering 和 Wi-Fi，再迁移剩余 SystemServer 启动策略。

复现（gfxprobe/）：

    root=/home/a1/android-container-reference/guest13/erofs_out
    serial=192.168.31.124:5555
    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py "$root" --system
    python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
    python3 tests/local_sf/resolver_ui.py "$serial"

使用现有已安装宿主，不调用 su，不改宿主设置/其他应用，不碰宿主 system/vendor；手机所有写入仅自家 /data。不改 loader/假根，不编完整 AOSP 镜像。

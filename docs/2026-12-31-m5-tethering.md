# 自研 tethering 能力服务与 Connectivity 初始化器

默认系统包已删除最后一个 TwoyiOfflineTetheringService 类，网络替换累计删除 **52 个样本专用类**；ConnectivityServiceInitializer 也已改成自研代码，只发布 Connectivity 和 tethering 两个端点。Wi-Fi、SystemServer 主类、其他未选择类族、SystemUI 与资源仍有兼容样本依赖，尚不能独立生成完整系统包。

本轮解决旧共享服务的依赖和接口行为；**没有实现热点、USB 网络共享、DHCP、NAT、硬件 offload 或运营商授权后端**。不调用宿主的这些控制能力，也不把“不支持”报告为功能已完成。

## 行为与边界

[TetheringControl.java](../gfxprobe/tests/local_sf/server/TetheringControl.java) 承接公开 Android 13 ITetheringConnector 的 11 个入口。该接口是 oneway，不能依赖同步抛异常向调用者报告权限错误；使用 IIntResultListener、事件回调或 ResultReceiver 返回公开错误码。

| 请求 | 行为 |
| --- | --- |
| 是否支持 | 核对客体包名及网络读取权限，返回 TETHER_ERROR_UNSUPPORTED=3；包名伪造返回 NO_ACCESS=15 |
| 初始事件 | supportedTypes=0、无上游、offload 停止、接口与客户端清单为空；配置数组非空引用但长度为零，不读取宿主热点配置 |
| 回调注册 | 校验包名与读取权限；按 Binder token 去重，核对 token 所有者；每客体 UID 最多 16 项、总量最多 128 项；超额以 onCallbackStopped(INTERNAL_ERROR=5) 拒绝 |
| 释放与死亡 | 仅 token 所有者能注销；linkToDeath 后清理注册表；正常释放 unlinkToDeath，不把其他 UID 的注销请求当作有效操作 |
| 共享控制 | 本配置只接受客体 TETHER_PRIVILEGED 权限；无权限通过结果回调返回 NO_CHANGE=14，有权限仍明确报告后端不支持；不实现 WRITE_SETTINGS/AppOps 委托 |
| entitlement | 无修改权限返回 14；已授权仍返回 ENTITLEMENT_UNKNOWN=13，不伪造运营商授权 |
| 测试网络偏好 | 检查 MANAGE_TEST_NETWORKS；未授权返回 14，已授权返回不支持 |

共享宿主 Linux UID 的身份边界与前轮相同；Binder 客体 UID 检查不等于独立内核 UID 隔离。死亡清理已接入，本轮未单独做进程死亡注入测试。

## 构建与来源

[tethering33.py](../gfxprobe/tests/local_sf/tethering33.py) 从固定公开 QPR3 GSI 的 framework-tethering.jar 选择 ITetheringConnector、ITetheringEventCallback、IIntResultListener 的接口/Default/Stub/Proxy 共 12 类；逐项核对方法和事务号，分别为 11、8、1 个方法。生成 TetheringBinder 继承公开 Stub，转发自研控制代码。

自研 ConnectivityServiceInitializer 替换原初始化器的全部方法，不再保留原样本关闭硬件服务的字段、构造分支与 dormant 创建方法。当前配置只发布 connectivity 和 tethering，不宣称提供 Ethernet/IPsec/NSD/Nearby 服务；相关未选择实现类仍留在 JAR 中。

构建顺序为 services33 → connectivity33 → netstats33 → tethering33。三阶段 sources.json 分别描述各自产物，并记录上一级输入；展开目录校验以 tethering33 最终 service-connectivity.jar 为准，覆盖 **113 个路径**。上游源码、DEX、JAR/APK、镜像、截图与二进制均不入库；Java 堆不超过 384 MiB，编译/汇编并发不超过 2。

- 公开 GSI：TQ3A.230805.001.A3 / 10454027，地址和 SHA256 沿用 [framework33.py](../gfxprobe/tests/local_sf/framework33.py)。
- 公开 framework-tethering.jar SHA256：22e5a6e163230b924b386b83636407c21cad6e89dd4736c1995e5ef6aa853b11。
- 派生 framework-tethering.jar SHA256：de85c69bd3eaf36c6e171dc62704305181ebeedce2c1c8d46b7a837c2740067f。
- 最终 service-connectivity.jar SHA256：fba0f43460357b1335d2a7ed968cb8aeaf104edd4a526a7be14223b9d8279657。
- 上级 netstats 输入摘要：3427aa3fab0fbba1c51a3ff8af87c4d9cd8f40738210f735477cd13898e9973a。

## 真机结果

2026-12-31，marble / Android 13，宿主 io.androidcontainer.localsf，普通 untrusted_app、Linux UID10227，使用 files/b-test。宿主代码未变、未重装 APK，只更新自家私有系统 ZIP。

- 离屏 35 秒，**59 帧、2617 命令**；113 路径摘要、HOME、phase1000、BOOT_COMPLETED、SystemUI 单次启动通过。
- [TetheringCheck.java](../gfxprobe/tests/local_sf/home/TetheringCheck.java) 在 HOME 独立进程使用真实 oneway Binder 调用：1 项不支持、10 项越权异步拒绝、空初始事件、重复注册、注册上限及释放后恢复通过。
- 前轮网络管理/策略权限、Connectivity 默认/LISTEN 回调与超时、统计边界、存储、虚拟键盘、AppSearch 回归通过；普通闹钟晚 6 ms。
- 原版 WebMonkey 的 example.org HTTPS 正文实际显示；中英法可见，部分其他文字仍缺字。SystemUI 单次启动，退出后所收集的 21 个客体 PID 全部回收，remaining=[]；记录位于 gfxprobe/out/local/resolver-20261231-203549/，终端日志 tethering-https-final.log。

首轮新检查因普通应用不能反射读取隐藏 CREATOR 字段而失败；服务和桌面正常。只修改测试，按固定公开 stable-AIDL 格式读取回调，保留应用隐藏 API 限制；更新 HOME 后第二轮通过，未为此重构建上游组件。初始失败不能计作首轮全绿。

本机日志：gfxprobe/out/runtime33/tethering-{home-build,pack,boot-final,guest-final}.log；首轮记录 boot-attempt1、guest-attempt1。下载/媒体、KeyChain、客体 shell fork 等已有缺口未处理；物理切网、中文输入和旧传输回退未重跑。

复现（gfxprobe/）：

    root=/home/a1/android-container-reference/guest13/erofs_out
    serial=192.168.31.124:5555
    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build_activity.sh home
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py "$root" --system
    python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
    python3 tests/local_sf/resolver_ui.py "$serial"

下一步替换 Wi-Fi 服务，再迁移剩余 SystemServer 启动策略。所有手机写入仅自家 /data，不用 su、不改宿主设置/其他应用、不碰 system/vendor；不改 loader/假根，不编完整 AOSP 镜像，不依赖 Debian 在线。

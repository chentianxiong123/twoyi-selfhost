# Wayondroid 用户态 Binder 源码核验

> 2026-12-11，固定提交 `yoro1836/wayondroid`：`99f64b19a62500f03ee3b82175fe06ebcf54299c`。本笔记记录本机源码静态阅读结果；没有在本项目设备上运行，不能把仓库自述升级为本项目实测。

## 结论

【已证，源码静态】这条实现不是把 Binder 调用改成一个普通 Unix RPC。它保留 Android Binder UAPI 的主要调用形状：guest 仍 `open` 三个 Binder 设备名、`mmap` 驱动接收区、用 `BINDER_WRITE_READ` 发送 BC/读取 BR，并继续使用 Binder 的 node/ref、同步/oneway、嵌套事务、死亡通知、FD 与 PTR/FDA 对象语义。

【已证，源码静态】真正替换的是内核驱动的承载层：guest 进程内的 `src/binder.c` 是 syscall/FD shim；宿主独立的 `binderd/binderd.c` 是单线程 epoll broker；两者用 `SOCK_SEQPACKET`、memfd 和 `SCM_RIGHTS` 交换固定 wire protocol。

【推断】对自研 Android 13，最重要的可复用思想是“保留 libbinder 看到的 UAPI，替换驱动内部实现”，而不是重新定义 framework Binder API。这样才能让 servicemanager、hwservicemanager 和 system_server 继续使用标准 libbinder；但必须逐项验证 Android 13 依赖的 ioctl、对象类型和安全上下文。

## 1. Guest 端 open 与进程连接

【已证，`tawcroot/src/binder.c:255-369`】shim 只识别 `binder`、`hwbinder`、`vndbinder`，并要求存在绑定到 guest `/dev/binderfs` 的宿主目录。打开设备时：

1. 通过 Unix `SOCK_SEQPACKET` 连接对应 broker socket；
2. 创建 4 MiB `memfd`，本地映射一份 RW alias；
3. 发送 `BW_HELLO`，携带 host pid、guest pid、euid 和 buffer memfd；
4. broker 映射同一 memfd 后回 ACK；
5. shim 将 socket 复制到保留 FD 区间，并把 memfd 记录为内部 FD。

【已证】guest 看到的 Binder fd 实际是 Unix socket，但被放在内部保留区，`poll/epoll` 仍可等待它；shim 对 `close` 和该 fd 的 `mmap` 做单独处理。

【推断】这种设计避免了伪造一个完整 `/dev/binder` 字符设备，也避免普通 App 创建真实 Binder driver 节点；代价是每个受影响 syscall 都要经过运行层 dispatch，不能只靠文件路径重定向。

## 2. mmap 与每线程 staging

【已证，`src/binder.c:730-749`】Binder 接收区的 `mmap` 被 shim 拦截：拒绝可写映射、只允许一次且不超过 4 MiB，然后把 guest 地址映射到同一个 buffer memfd 的共享只读视图。

【已证，`src/binder.c:384-438` 与 `binder_wire.h`】每个 guest 线程第一次使用 Binder 时创建一个 Unix socketpair 和 2.25 MiB staging memfd（请求区 2 MiB、响应区 256 KiB），以 `BW_NEW_THREAD` 注册到 broker。大块 BC 数据、事务 data/offsets/PTR 拷贝和返回 BR 数据不放在 handler 栈上。

【推断】“进程级接收 buffer + 线程级 staging”是兼顾 Binder 地址语义和 syscall handler 栈限制的合理分层；尺寸、一次 mmap 限制和 MAX_FDS=64 只是该实现的边界，不应未经 Android 13 压力测试就当作通用上限。

## 3. Wire protocol 与 syscall 语义

【已证，`include/binder_wire.h:1-124`】协议消息只有 `HELLO/NEW_THREAD/POLL/GO/DONE/CANCEL` 六类。请求头带 kind、guest pid/euid、guest 接收区地址与大小、BC 写入/BR 读取长度以及 ioctl 参数；事务 section 另带 data、offsets、scatter-gather 大小和 FD 数。返回头带状态、消费字节数、BR 长度和 FD fixup 表。

【已证，`src/binder.c:627-706`】`BINDER_WRITE_READ` 处理流程是：从 guest 拷入 `binder_write_read`，复制 BC stream 和事务 payload 到 staging，收集 `BINDER_TYPE_FD/FDA/PTR`，向 broker 发 `BW_GO`，等待 `BW_DONE`，把返回 BR 拷回 guest，并把 SCM_RIGHTS 得到的 fd 写回共享接收 buffer 的对象字段。阻塞等待同时观察线程 socket 和 guest 未屏蔽信号；信号到来时发 `BW_CANCEL`，返回 `-EINTR`。

【已证，`src/binder.c:709-727`】当前直接处理 `BINDER_VERSION`、`BINDER_THREAD_EXIT`、`BINDER_WRITE_READ`，其他 `b` 类型 ioctl 进入 broker；未知类型返回 `-ENOSYS`，broker 未实现的 ioctl 返回 `-EINVAL`。

## 4. Broker 保留的 Binder 语义

【已证，`binderd.c:330-519`、`:672-965`、`:1091-1165`、`:1228-1354`】broker 内部显式维护：

- 每个 context 的 manager（binder/hwbinder/vndbinder 分开）；
- proc/thread/node/ref/buffer/transaction 对象和强/弱引用计数；
- 同步事务的 transaction stack 与嵌套回调路由；
- oneway 按 node 排队；
- `BR_INCREFS/ACQUIRE/RELEASE/DECREFS`；
- `BC_REQUEST_DEATH_NOTIFICATION`、clear 和 `BR_DEAD_BINDER`；
- `BINDER_TYPE_BINDER/HANDLE/FD/FDA/PTR` 的跨进程翻译；
- `BR_TRANSACTION_SEC_CTX`、`BR_SPAWN_LOOPER`；
- 目标进程死亡时的 `BR_DEAD_REPLY`、引用释放和节点保留/回收。

【已证】PTR 数据先复制到目标进程的 buffer memfd；FD 通过 SCM_RIGHTS 送到目标 shim，再由 fixup 把接收 fd 写入目标 Binder buffer。目标节点是否允许 FD、回复是否继承 `TF_ACCEPT_FDS` 都在 broker 中检查。

【已证，源码注释与 `do_ioctl`】没有实现 priority inheritance、冻结 ioctl、oneway spam detection 和 async space accounting；`BINDER_SET_IDLE_*` 与 spam detection 开关直接成功返回，features 文件也把 oneway spam/freeze notification 报为关闭。

【推断】这已经足以作为“标准 libbinder 基础事务”的公开设计参照，但不能直接宣称覆盖 Android 13 全部 framework/HAL Binder 行为。尤其是 freeze、优先级继承、异步空间计费、安全上下文和 vendor 特定对象需要逐项按目标 ROM 日志补齐。

## 5. 测试证据的范围

【已证，测试源码静态】`tests/integration/test_binder.c` 启动 broker、构造 rootfs、用生产 tawcroot 跑 `static_binder_check`，并覆盖普通事务、长 socket 路径、嵌套调用中的死亡回复、最后一个引用释放、oneway buffer 保活、vfork 子进程关闭 fd 和 abstract socket。

【已证，fixture 源码静态】`static_binder_check.c` 进一步检查 `BR_TRANSACTION_SEC_CTX`、epoll 可读、oneway scatter-gather + FDA、Binder object 转 handle、FD 传递、嵌套 callback、死亡通知和 `BR_RELEASE/BR_DECREFS` 顺序。

【未验证】本轮没有构建或运行这些测试；源码和测试存在只能证明作者设计了这些覆盖，不能证明当前工作区已通过，也不能证明 servicemanager/system_server 在 Android 13 目标设备上已工作。

## 6. 对两仪自研路线的影响

【已证】用户态 Binder 不要求把 Android framework 重写成自定义 RPC；至少有一条公开实现路线保持 Binder UAPI，在运行层截获设备打开、mmap、ioctl、阻塞读写，并把核心事务放到宿主 broker。

【推断】若承接两仪 Android 13，P3 的最小验收应按以下顺序，而不是直接启动桌面：

1. guest `servicemanager` 能打开对应 virtual Binder 设备并成功 `BINDER_VERSION`；
2. 两个 guest 进程完成 context manager 注册、同步事务和 reply；
3. 完成 FD、PTR/FDA、oneway、嵌套回调和 death notification；
4. `service list`、`hwservicemanager` 和一个真实 HAL/控制服务完成发现与调用；
5. 再把 system_server 的 Binder 服务图接入默认 display 和 framework boot phases。

【未验证】两仪 13 的 `virtual_binder_*` 导出函数是否与该 wire/broker 方式 ABI 相容；两仪的 `/dev/vbinder` 具体 ioctl 子集、身份/安全上下文和图形启动顺序仍需恢复 Debian/目标设备后从真实 guest 日志确认。

## 7. 许可与边界

【已证，仓库文件】`tawcroot/LICENSE.MIT` 和仓库根 LICENSE 为 MIT；这只说明该固定仓库的代码许可，不替代对 Android/Waydroid/gfxstream 等组合依赖的逐项审查。

【推断】可以重新实现同样的接口思想而不复用两仪私有 loader、renderer 或 ROM 包；产品实现仍需设计自己的 wire protocol、身份模型和图形协议，避免把第三方代码或协议字段误当成两仪事实。

## 8. AOSP13 真实消费者对兼容层的要求（续核）

【已证，android-13.0.0_r1 选定函数；非 Android 运行结果】

| 消费者 | 实际要求 | 对 P3 的影响 |
|---|---|---|
| ProcessState::init/open_driver/构造 | 先 access；设备 open/version/只读 mmap 必须成功，协议必须匹配 | 路径别名要在 access 阶段生效；不能只实现 ioctl |
| BINDER_VM_SIZE | 1 MiB 减两个系统页 | 不把候选 4 MiB 上限称为 AOSP 的实际映射大小 |
| open_driver 的可选请求 | SET_MAX_THREADS 失败日志；spam 检测错误日志还受 feature 条件影响 | 不将所有未实现 ioctl 一律描述为启动必败 |
| becomeContextManager/setupPolling | EXT 失败可回旧请求；BC_ENTER_LOOPER、flush、fd 与 Looper 必须配合 | broker ready 不能替代 manager 和 polling 就绪 |
| talkWithDriver | 重试 EINTR；成功且 write_consumed 为正但不足总量会 FATAL | 消费长度、返回 BR、阻塞/中断都属于接口 |
| Access 与 addService | 标准构造有 SELinux CHECK；appId >= AID_APP 的注册另行拒绝 | 使用容器适配 guest，并把逻辑身份传到 Binder |

【推断】自研应由可信启动/运行层维护 guest 身份对应关系，并在 broker 侧核对；不是由任意客户端自行声明特权，也不是把全部 guest 的宿主 App UID 一律映为 system。宿主仍是原普通 UID。P3 增加实际 service 注册/发现/调用及相反身份拒绝结果；PID、可连接 socket 和返回成功都不能单独判通过。

## 9. 上游 guest 的实际改造和可选 host 路由

【已证，官方 vendor 4dced17d 补丁】native/0002、0003、0009 与 hwservicemanager/0001 涉及 guest SELinux 检查、SID 请求与 host UID 归属。它们是选择预制 guest 的具体前提；只证明该源码提交的内容，尚无对应所选 OTA 的逐镜像编译来源。

【已证，native/0015 选段】双 ProcessState/IPCThreadState/Parcel 支持 /dev/host_binder；hostaidls.conf 控制回退 host 服务的白名单，配置缺失/无项时不匹配。无权限路径有返回分支，未审阅所有错误情形，不能声称整个 host 接入总能无害忽略。

【已证，四份 libhidl 补丁全文】/dev/host_hwbinder 的存在/读写检查、host 分支等待差异、manager 缓存重取与 hosthals.xml 白名单分别有代码。白名单解析直接解引用根节点，因此删除/清空 XML 会有崩溃风险。0003 跳过某次 host 等待不等于后续获取无循环。

【推断】自有 App 可保持可选 host AIDL/HIDL 路由关闭，自己提供 guest 所需服务和能力桥；对该 XML 解析器应试合法空根，不能置空文件。关闭路由不提供任何 HAL 实现，仍须核实际 VINTF、服务、库与调用。其他 libhidl 补丁未全部审阅；本轮没有修改或启动 Android。

【证据】补丁路径/哈希/范围见 ../../source-evidence/waydroid-vendor-4dced17d/binder-access-source-index.json；AOSP 页面提取物及已保留的 raw 404 尝试见 aosp13-binder-consumer-review-index.json、aosp13-binder-consumer-source-index.json。页面摘要不是原始源码 blob 摘要。

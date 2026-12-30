# 两仪设备桥接与客体设备信息修改（2026-12-30）

> 同日后续：下文是原始静态定位；主线已据此实现自研宿主DNS通道2并完成真实外网HTTP/HTTPS和失败路径。通道19及其他设备HAL仍未实现。见[实际运行结果与边界](../2026-12-30-m5-browser-network.md)。

本轮按公开源码、Android 13 镜像反汇编及当前工程三层核对。**可见实现主要把宿主能力经用户态协议提供给客体 HAL/系统库；不是把整台手机的物理设备节点交给客体。** 属性修改、设备桥接和能力停用需要分别实现。

本轮仅审阅和记录；未改运行代码、未操作手机、未实现 DNS 对端。当前浏览器仍是本地 HTTP 已通、外网 ERR_NAME_NOT_RESOLVED，见[运行基线](../2026-12-30-m5-browser.md)。

## 1. 样本与版本边界

| 样本 | 固定版本/位置 | 本轮能证明什么 |
|---|---|---|
| 官方公开 App | twoyi/twoyi，commit `dd052a07a812e742ec7583da393466ccc066a8b1`，旧 0.5.4 / Android 8.1 线 | Java/Rust 宿主入口、输入 socket、私有 rootfs 属性写入、文件共享、控制消息 |
| 官方旧平台补丁 | libhardware_legacy `0e5bd31e8118be5887de24cf458b79a9232661d3`；wificond `5b1efdabf42defb23749ec65b0b3a9e08f13a88f` | 特定电源/uevent/Wi-Fi 操作如何被停用；不能外推成 13 的完整实现 |
| 当前兼容镜像 | iOS 1.5.1 的 Android 13 guest；`/home/a1/android-container-reference/guest13/erofs_out` | 客体 HAL、libc、framework 内实际存在的宿主桥接接口；宿主完整实现不在这份镜像中 |

旧公开源码实际在 `/mnt/shared/ref-project/virtualization/twoyi/source-evidence/twoyi-upstream-dd052a07a812/`。此前失效的上游路径不作为本轮依据。官方组织公开仓库清单本轮返回 8 项，未从中找到可直接复用的完整 Android 13 设备桥；这不覆盖私有仓库或全部第三方 fork。

## 2. 设备“透传”实际分成哪些层

| 功能 | 查到的实现 | 对我们有什么用 |
|---|---|---|
| 显示 | 旧 Rust 从宿主 Surface 获取 ANativeWindow、宽高，调用预编译 renderer；重入/销毁时更新或移除窗口 | Surface 生命周期可借鉴；公开壳不包含完整 renderer。当前继续用公开 gfxstream 加自研 EGL/BufferQueue/AHB |
| 触摸/按键 | 宿主 MotionEvent 转 input_event；私有 rootfs 的 `dev/input/touch`、`key0` 实为 Unix listener，先发设备描述再发事件 | 是虚拟输入协议，不是打开物理触屏或 `/dev/uinput`。设备名称、能力位和坐标范围由宿主构造 |
| 文件 | TwoyiDocumentsProvider 把私有 rootfs 的 sdcard 暴露为文档树，openDocument 返回 FD | 是宿主文档接口与客体文件的桥，不是共享全部手机存储 |
| 相机/音频/传感器 | 13 的定制 HAL 连接 abstract Unix socket `twoyi_hal` | 已定位客体桥接入口，未恢复全部协议或证明真实硬件工作 |
| GNSS/振动/健康 | 13 的 twoyi service 同样连接 `twoyi_hal` | 服务声明、客体实现、宿主能力三者都要接上；只启动服务不算设备可用 |
| DNS | 13 的 libc 在域名解析分支调用定制 resolver，经 `twoyi_hal` 请求宿主 | 当前宿主缺少对端，直接关联浏览器联网主线，详见 §4 |
| 电源/uevent/Wi-Fi | 已读的旧版官方 patch 禁用若干特权操作，部分入口直接返回 | 是减少客体对硬件管理的依赖，不等于真实控制手机电源或 Wi-Fi |

公开输入源码虽然引用 uinput 常量，但传输由 UnixListener 完成，未见打开 `/dev/uinput`。`send_key_code` 还忽略传入 keycode、固定发送 KEY_BACK，不能拿它当现成的文本输入或 IME 桥。

13 的 `camera.twoyi.so` 有 CameraDescriptor/FrameControls/CaptureOutput/FrameResult 等结构，`QemuClient::openTransport` 在 VA `0x2f2b8` 调用 socket_local_client_connect 连接 `twoyi_hal`；类名 QemuClient 本身不表示需要启动虚拟机。音频库含 “Twoyi host-backed audio HAL”，传感器库有设备方向传感器标记。这些是接口证据，不能替代相机出帧、录放音或真实传感器数据的动态验证。

在已读公开 Java/Rust 中未找到 CameraManager、SensorManager、AudioTrack、AudioRecord、LocationManager 的完整宿主实现。不能从公开旧壳补出 13 的宿主协议，也不能据此断言其他版本没有这些能力。

## 3. “修改设备”修改的是哪一层

1. **属性与资源。** 旧 RomManager 把宿主语言、地区、时区、稳定 density 写进 App 私有 rootfs 的 `vendor/default.prop`；不是手机 vendor 分区。13 的 build.prop 包含 `ro.product.system.brand=twoyi`、`manufacturer=Twoyi`、`model=Twoyi Arm64`、`ro.sf.lcd_density=200`。这些影响客体视图，不改变手机硬件。
2. **HAL 选择与能力门控。** 13 有 `ro.hardware=twoyi`、gralloc/hwcomposer/vulkan 等选择，以及 `ro.twoyi.hal.gps/vibrator/audio/camera`。选择库或启用服务并不产生设备实现，仍需 HAL、协议和宿主对端。
3. **HAL/native 行为。** 虚拟输入设备描述可定义名称、ID、能力位和轴范围；相机、音频等通过 HAL 协议提供数据；DNS 在 libc 内改变解析路径。这里只改属性无法替代协议实现。
4. **framework 服务。** 还需适配客体网络状态、设备服务依赖和权限结果。应用经服务查询得到的信息，并不保证能用同名 build.prop 改掉。

本轮没有在公开 App 中找到通用 IMEI/序列号修改器；不能宣称两仪所有版本不存在，也不能把品牌型号属性外推成全部设备标识都能修改。我们的改动范围仍是自家 `/data` 内的客体视图，绝不写手机 system/vendor 分区或宿主设置。

旧官方补丁的具体边界：

- libhardware_legacy 的 power.c 禁用 wake-lock FD 初始化和写入，acquire/release 返回 1；uevent_init 不建 netlink 仍返回 1，next_event 长期 sleep。
- wificond 不再安装 wificond.rc；NetlinkManager::Start 跳过 socket 设置及 NL80211 订阅，置 started 后返回 true。

因此“返回成功/服务 ready”不能当作硬件已透传或 DNS 已通的证据。

## 4. 与当前浏览器直接相关的新发现：libc 宿主 DNS

核对实体 `apex/com.android.runtime/lib64/bionic/libc.so`，1,024,032 B，SHA256：

```text
3c5c0666e26bda6c4411d4fe90f4e9b25a7c283216fef419f4203bbf9d82af65
```

当前 `gfxprobe/out/local-system.zip` 中的 `system/lib64/libc.so` 与其哈希相同。该结论针对正在使用的客体库；宿主 libc 是另一份库。已读调用链：

```text
getaddrinfo [0x6b52c]
  -> android_getaddrinfofornetcontext [0x6b5e8]
     -> 域名分支 [0x6be24]
        -> __twoyi_direct_resolver_getaddrinfo [0x72020]
           -> twoyi_open_channel(2) [0x71d2c]
           -> 发送360 B请求、接收988 B响应、decode_response [0x72520]

另一路：__twoyi_dns_exchange [0x71984] -> twoyi_open_channel(19)
```

数字地址等有本地分支，不是每次 getaddrinfo 都连接宿主。direct resolver 的指定网络参数非零时返回 EAI_SYSTEM/errno95；后续不能直接把宿主 netId 填成客体支持的网络编号。

**当前主线没有这个 DNS 对端，这是明确缺口。** 但本轮没有动态捕获 Chromium 此次失败调用，尚不能宣布它是唯一根因。浏览器日志中的 `Failed to read DnsConfig`、framework 网络状态与实际 DNS/TCP/TLS 要分别确认。

### 4.1 连接与握手

- AF_UNIX / SOCK_STREAM，abstract 名称 `twoyi_hal`。
- nonblocking connect/poll，连接等待 2 秒；随后切回 blocking，并设置收发超时 15 秒。
- 客体发送 4 字节小端 channel ID，宿主必须回复相同 ID。**不是固定回复 1**；不要照搬旧控制通道 17 的握手结论。
- 通道复用名称不表示消息协议相同；旧公开 App 的 `TWOYI_SOCK` 则是另一套 SEQPACKET 控制消息。

### 4.2 通道 2 的固定结构

以下仅为反汇编恢复的静态规格，尚未实现或完成往返验证。控制字段按此 arm64 样本的小端布局，端口/地址另按 sockaddr 语义处理，不能整个记录统一转网络字节序。

| Request 偏移 | 类型/长度 | 含义 |
|---|---|---|
| 0 / 4 / 6 | u32 / u16 / u16 | magic=0x31524e54（字节 TNR1）/ version=1 / size=360 |
| 8 / 12 / 16 / 20 | 各 i32 | family / socktype / protocol / flags |
| 24 / 28 | 各 u32 | node_len / service_len |
| 32 / 36 | 各 u32 | reserved，零 |
| 40 / 296 | 256 B / 64 B | node / service |

| Response 偏移 | 类型/长度 | 含义 |
|---|---|---|
| 0 / 4 / 6 | u32 / u16 / u16 | 同 magic / version=1 / size=988 |
| 8 / 12 | 各 i32 | 客体 EAI 结果 / system errno |
| 16 / 20 / 24 | 各 u32 | entry_count≤16 / canonical_name_len / reserved=0 |
| 28 | 256 B | canonical_name |
| 284 | 16×44 B | 地址条目 |

每个 44 B entry：偏移 0/4/8/12 为 i32 flags/family/socktype/protocol；16 为端口 2 字节；18 为 reserved u16=0；20/24 为 u32 flowinfo/scope_id；28 为 address[16]。端口按字节复制进 sockaddr；AF_INET 的 flowinfo/scope_id 与地址剩余区域须零。

字符串长度包含 NUL；未用区域、未用 entry 要归零。客体还校验 flags、socket 类型、协议、EAI 与 errno 的组合。宿主实现必须做明确的常量/地址转换，不能直接 memcpy 宿主 addrinfo 指针结构或假定另一种 libc 的 EAI 数值相同。

### 4.3 通道 19

`__twoyi_dns_exchange` 发送 8 B 请求头：magic=0x534e4454（字节 TDNS）、version=1、16 位 DNS 长度，再发原始 DNS 报文；接收含错误码/长度的 16 B 响应头及报文。本轮只核对 framing 和长度检查，没有恢复全部错误语义，也未证明本次 Chromium 走这一路。

### 4.4 framework 网络状态不是改一个“在线”布尔值

已读 `service-connectivity.jar` 的选定 DEX 方法。`TwoyiOfflineConnectivityService` 虽有 Offline 名称，仍维护 AgentRegistry、NetworkSnapshot、callback 和 validator；active network/link properties 来自可用 agent，缺少时为 null。其 systemReady 本身不建立真实宿主网络。

`TwoyiNetworkValidator.resolveHost` 实际调用 InetAddress.getAllByName；probeUrl 用 HttpURLConnection 判定 HTTP204、空200或跳转，并非硬置 validated。不要据类名把它当完整离线 stub，也不要用假网络状态掩盖 DNS/连接失败。services.jar 内的 TwoyiControlService 连接同名 socket，但不是这里的 DNS 实现。

## 5. 当前工程采用的方向

1. **先补宿主自己的 DNS 对端。** 利用宿主正常解析能力，实现当前镜像通道 2 的窄兼容层；先处理 EAI/errno、地址条目和失败语义，再用同一个原版浏览器验证真实域名 HTTP/HTTPS。通道 19 按实际调用需求补齐，不扩散到重建整套 netd/Wi-Fi。
2. **复用已有会话认证。** 固定 abstract 名称需处理占用、会话归属和退出回收；连接应校验同会话 PID/starttime 与 SO_PEERCRED，限制请求大小和并发，不能开一个任意进程可用的全局解析代理。
3. **图形桥继续自研主线。** 保留公开 gfxstream codec 与自研窗口/AHB，不切回两仪私有宿主图形库。当前 libc/framework/socket Binder 仍来自兼容镜像；实现兼容 DNS 对端不等于已去除所有两仪依赖。
4. **外设逐项提供真实语义。** 后续若需要音频、相机、传感器，再接宿主能力、客体 HAL 与寿命/权限；当前 `server/sensors.h` 的 EmptySensors 仍是零传感器，不冒称硬件已通。浏览器联网之后继续文本输入。

这份调研明确了下一实现位置，不构成 DNS 已通、浏览器全面兼容或其他物理设备已透传的运行结果。

## 6. 固定源码入口与复查材料

- 旧 App：[renderer 入口](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/rs/src/lib.rs#L40)、[虚拟输入](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/rs/src/input.rs#L21)、[Surface 生命周期](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/src/main/java/io/twoyi/Render2Activity.java#L68)。
- 属性和文件：[RomManager](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/src/main/java/io/twoyi/utils/RomManager.java#L66)、[DocumentsProvider](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/src/main/java/io/twoyi/provider/TwoyiDocumentsProvider.java#L58)、[旧控制 socket](https://github.com/twoyi/twoyi/blob/dd052a07a812e742ec7583da393466ccc066a8b1/app/src/main/java/io/twoyi/TwoyiSocketServer.java#L89)。
- 已读完整补丁：[libhardware_legacy](https://github.com/twoyi/hardware_libhardware_legacy/commit/0e5bd31e8118be5887de24cf458b79a9232661d3)、[wificond](https://github.com/twoyi/platform_system_connectivity_wificond/commit/5b1efdabf42defb23749ec65b0b3a9e08f13a88f)。

本地反汇编、选定 DEX 方法、组织清单和 patch JSON 均在 ignored `gfxprobe/out/local/twoyi-device-reference-20261230/`，未把上游源码或镜像二进制加入 Git。主要文件为 `libc-getaddrinfo.dis`、`libc-dns-transport.dis`、`libc-dns-codec.dis`、各设备 `.dis`、`service-connectivity-classes.dex.selected.txt` 和 `guest-binary-index.json`。该目录中的 `netd-client-stubs.dis` 只是 CFI 导出跳板的摘录，文件名不能作为整个 libnetd_client 是 stub 的依据。

`service-connectivity.jar` SHA256 为 `dc9ac690b786b68f59fd4a528d4f8b6181435bd91ff7298c4ad329af850111f9`；其余大小/哈希见 guest-binary-index.json。反汇编地址为本样本 ELF 虚拟地址，不是手机运行时绝对地址。

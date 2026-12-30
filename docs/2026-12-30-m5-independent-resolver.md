# 逐项替换两仪依赖：独立客体 DNS 首轮（2026-12-30）

用户确认的路线：**自己绝不编译 AOSP 镜像**；先在现有底座逐项替换专用
接口，每项验证稳定并保留回退，再尝试有对应公开源码、可追溯构建的现成
Android lite 镜像。当前未下载或选定替代镜像。

## 本轮实际替换

新增独立 C 实现 libcontainer_dns.so，由客体 app_process 和自研 Zygote
作为首项 DT_NEEDED 加载。只修改打包输出副本的 ELF 依赖表，参考镜像只读。
库提供 getaddrinfo/freeaddrinfo 和 Android13 两个按网络解析入口，保留
其符号版本。宿主 APK 不链接客体库，不修改 loader/假根线。

显式 --ez nativeDns true 开启后，客体解析和 addrinfo 分配释放均使用本项目
源码；直接连接独立 abstract androidcontainer_dns_v1，不调用两仪 resolver
函数、不连接 twoyi_hal。消息复用已验证的有界地址记录格式，采用独立 magic，
不再使用两仪通道握手。宿主仍调用其正常 getaddrinfo；没有自行实现 DNS 递归。

新模式仅启动新监听，presents.log 必须出现：

    dns transport=container-v1 legacy-listener=0
    dns pid=... transport=container-v1 valid=1 error=0 errno=0 entries=4 sent=1

失败不暗中回退旧路径。默认未启用开关时，导出入口委托原 libc，仍使用原先
通道2。新旧模式按会话互斥；不改用户的普通 guest data。

连接保留原有 SO_PEERCRED、同会话 PID/starttime 登记、4连接预算、消息范围和
退出处理；客体同时检查对端 Linux UID。共享宿主 UID 不构成独立安全隔离。

## 已完成验证

最终 APK/ZIP 在 marble / Android13 / 普通应用域上连续三轮，均为独立 b-test：

| 模式 | 场景 | 解析结果及实屏 | HWC帧 | 退出回收 |
|---|---|---|---:|---|
| 新路径 | 原版WebMonkey → HTTPS example.org | 4地址，真实网页已显示 | 83 | 19/19 |
| 新路径 | container-dns-check.invalid | EAI_NODATA=7，浏览器 ERR_NAME_NOT_RESOLVED | 107 | 19/19 |
| 旧路径回退 | HTTPS example.org | 通道2返回4地址，真实网页已显示 | 84 | 19/19 |

三轮真实桌面/SystemUI/浏览器冷启、输入ready、无客体 FATAL/ANR及正常退出检查
通过；没有重跑全部历史浏览器/IME场景，不称长期稳定性验收完成。此前开发版
新路径正/负例两轮也通过，各20客体PID正常回收。

ASan/UBSan 本机检查覆盖 IPv4/IPv6、空node、canonical name、UDP/服务、默认
hints、错误码、新端点冲突/关闭、损坏响应/EOF和不回退；原宿主DNS协议测试、
私有目录保留/模式清理测试通过。NDK客体/宿主、Java、完整APK、系统ZIP构建通过。

最终产物（不入Git）：

    container.apk 129774569 B
      sha256 52d0de29a7d9ee3b636013164ba9d963355ee2445a5fdb56ba0434a66f268bd1
    local-system.zip 270098607 B / 747文件
      sha256 b7806e7cc0ef642aab476991f3918295aebfaedb38a7749c63c9c35c0869837a
    libcontainer_dns.so 12280 B
      sha256 c465c63f1dba4635054a45862768dcd6d2c40043c5d4832c4cc0d7577e57f2f9

忽略目录 gfxprobe/out/local/resolver-20261230-{205339,205413,205452}/ 保存
日志、viewport图和result.json；[正例图](../gfxprobe/evidence/2026-12-30-marble-independent-dns.webp)
和[负例图](../gfxprobe/evidence/2026-12-30-marble-independent-dns-negative.webp)已精选入库。

## 复跑

完整构建沿用[输入阶段](2026-12-30-m5-browser-input.md)命令，新增构建机工具
patchelf（本轮0.18.0）。投放最终APK和系统ZIP后，在 gfxprobe 目录，先退出
当前容器，再执行：

    python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555
    python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --negative
    python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --legacy

脚本仅对自家宿主发起测试和退出；自动检查真实DNS请求、桌面启动及PID回收，
网页内容仍须检查保存截图，不能把DNS成功直接当作HTTPS内容绘制成功。

## 边界与下一步

这只证明原版WebMonkey/WebView的已测 getaddrinfo 路径可绕过两仪DNS实现，
**没有替换整个 libc**。未替换 gethostbyname/getnameinfo、原始DNS通道19；未证明
所有库内部直调或显式查找libc的调用都已覆盖。非默认netId/mark/uid、路由钩子
明确ENOTSUP，未支持的flags明确报错，不模拟指定网络。

客体一轮IO期限3秒；宿主系统resolver仍遵循系统自身超时，慢解析可能使退出
等待。响应最多16地址、node256B/service64B，不是无限制POSIX解析器。
字体中部分文字缺字、WebView DnsConfig警告及tile内存警告仍存在，未在此轮解决。

保持显式开关，继续扩展解析调用覆盖和稳定性；随后在独立模式替换 socket
Binder 的最小服务注册/查询/事务闭环，再补FD、引用、死亡通知和调用身份。不要
直接删除当前 libbinder/libhidlbase；它们及Framework/ART定制仍是实际依赖。
Android13内部按网络接口布局参考公开 AOSP android-13.0.0_r74 的
[resolv_netid.h](https://github.com/aosp-mirror/platform_bionic/blob/android-13.0.0_r74/libc/dns/include/resolv_netid.h)。
新库实现为本项目源码，无AOSP镜像编译。

手机写入全部限自家 /data；未使用su，未写宿主system/vendor或更改宿主设置。
测试已从自家按钮退出，最终APK/ZIP已投放，普通默认仍用旧DNS路径。

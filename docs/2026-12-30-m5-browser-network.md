# 浏览器外网：自研宿主 DNS 桥（2026-12-30）

> 后续：标准InputConnection/客体IME中文输入已完成真机回归，见[输入里程碑](2026-12-30-m5-browser-input.md)。下方“输入尚未实现”等描述保留网络阶段当时状态；网络状态回调/切换仍未完成。

原版 WebMonkey v04.13.02 / 客体 WebView109 已在 marble / Android13 / 普通 untrusted_app 中打开真实外网 HTTP、HTTPS 页面。此前的域名解析缺口已通过自研宿主解析桥补上；没有替换浏览器、WebView、framework 或客体 libc，没有加入证书放行逻辑。**网络状态通知、输入法及全部外设尚未对齐。**

## 实现与来源

根据[前轮源码/反汇编得到的 ABI](android-container/2026-12-30-twoyi-device-bridges.md)，新增 [host_dns.c](../gfxprobe/tests/local_sf/host_dns.c) 和 [固定结构](../gfxprobe/tests/local_sf/host_dns.h)。宿主调用自己的正常 getaddrinfo；只在边缘适配当前客体 libc 的通道2：4B channel ID 原值回显、360B 请求、988B 响应，最多16个地址。地址、端口、flags、family/socket/protocol 与 EAI 错误码显式转换，未复制跨进程指针。

- 主会话拥有 abstract twoyi_hal，占用时拒绝启动，不替换/连接/终止其他应用的服务；退出释放，无文件 socket 遗留。
- SO_PEERCRED 要求宿主 Linux UID，并查询本会话身份表验证 PID+kernel starttime；收齐请求后与回复前再次验证。相同 Linux UID、未登记或 starttime 失配的进程仍被拒绝。这沿用现有身份机制，不新增内核隔离能力。
- 最多4个并发客户端；容量耗尽关闭新连接。每段完整收/发使用3秒绝对期限，不因分片续期。解析在线程内进行，不阻塞 SF 的 GPU/HWC 循环。
- **3秒只约束传输，不约束宿主 libc 的解析时间。** 正在解析的线程遵循系统 resolver 自身超时；关闭会话会等待它结束，尚无强制取消慢 DNS 的保证。退出先终止客体，再唤醒传输等待、shutdown/join，随后释放身份表和日志；不 detach 悬空线程。
- 子进程进入客体前关闭继承的监听/停止 FD。未知 HAL 通道拒绝，不回复成功；按通道限流日志。本次实际见到控制通道17重试，未把它冒充成已实现设备协议。原始DNS通道19尚未提供。

本机对应 NDK 文档核对宿主解析/错误契约；运行层代码为本项目新增，不引入两仪私有宿主库。当前仍依赖兼容镜像的定制 libc、Framework/ART/socket Binder。

## 真机结果

无 adb reverse、无电脑 HTTP 代理、无需 Debian；宿主普通 INTERNET 权限。手机所有写入限 /data，未使用 su、改宿主设置或碰 system/vendor 分区。

| 场景 | 实际结果 |
|---|---|
| https://example.org/ | 通道2：error0、4个地址、sent1；真实页面显示 |
| https://www.iana.org/domains/reserved | 通道2：error0、4个地址；IANA 正文、样式、图片显示；[截图](../gfxprobe/evidence/2026-12-30-marble-browser-https.webp) |
| 最终APK：http://www.iana.org/domains/reserved | 两次成功通道2请求，各4个地址；真实HTTP页面显示；[截图](../gfxprobe/evidence/2026-12-30-marble-browser-http.webp) |
| 最终APK：http://twoyi-dns-test.invalid/ | 宿主真实失败映射成客体EAI_NODATA=7、errno0、0地址；浏览器显示ERR_NAME_NOT_RESOLVED |
| 最终HTTP轮图形 | 4个context、HWC44帧、主窗口codec17帧；无codec拒绝、FATAL EXCEPTION或应用ANR |
| 退出 | HTTPS IANA、最终不存在域名、最终HTTP各轮登记18个客体PID，按自家退出按钮后均全部消失 |

WebMonkey 源码对证书错误的默认行为为 cancel；本轮读取自家客体浏览器偏好，未发现该选项覆盖。没有点击证书放行或更改 CA。上面的正常HTTPS页面不代替完整TLS兼容/证书错误测试。

Failed to read DnsConfig 仍存在，但本轮解析请求已经动态到达宿主并成功返回，实际外网页面正常加载。不能把该警告当作外网仍未通，也不能据此宣称 framework 的 ConnectivityManager/NetworkCallback、网络切换、离线通知或指定 netId 已完成。

最新宿主 container.apk SHA256：628498d372fdbc80aa937231e531b894eed2d1d1230d2611148ec1d3ab48286b。system ZIP 未改，SHA256 仍为 a9b55e5b269641b847a50ae89c34e24587176374e87dc1cfb43dad86a5431295。原始日志/截图位于 ignored gfxprobe/out/local/dns-20261230/。最终会话已退出，无新增常驻服务。

## 验证与复现

[本机检查](../gfxprobe/tests/local_sf/host_dns_test.c)覆盖 IPv4/IPv6、端口字节序、无指定socket类型的UDP、glibc/bionic EAI转换、系统errno、脏填充/超长字符串/错误flags、单字节分片握手与请求、未登记同UID进程、starttime失配、监听冲突、4连接容量、半握手退出和重新绑定。普通编译及 ASan/UBSan 均通过；NDK/Java/完整APK构建通过。

~~~sh
cc -std=c11 -O2 -Wall -Wextra -Werror -pthread \
  gfxprobe/tests/local_sf/host_dns.c gfxprobe/tests/local_sf/host_dns_test.c \
  -o /tmp/twoyi-host-dns-test
/tmp/twoyi-host-dns-test
cd gfxprobe
bash tests/local_sf/build.sh --bundle
adb -s 192.168.31.124:5555 install --no-incremental -r out/local/container.apk
# 先退出旧会话；沿用已有system ZIP和导入的原版浏览器。
adb -s 192.168.31.124:5555 shell am start -W \
  -n io.androidcontainer.localsf/.MainActivity --ez system true --ez hwui true \
  --es package com.github.warren_bank.webmonkey \
  --es url https://www.iana.org/domains/reserved
~~~

## 完整功能对齐的顺序

| 能力 | 当前边界与下一步 |
|---|---|
| 系统/应用/图形 | 真实PMS/AMS/Zygote、原版应用、公开gfxstream+自研EGL/BufferQueue/AHB已通；ES3、任意AHB/YUV、异步fence、SystemServer通用HWUI仍缺 |
| 浏览器联网 | 本轮真实DNS/HTTP/HTTPS通过；通道19、framework网络状态与切换另行补齐 |
| 输入 | 触摸/BACK已有实际回归；**下一主攻文本输入**：标准InputConnection/客体输入法、中文组合/删除/提交与焦点代际，尚未实现，不以ASCII按键替代完整IME |
| 存储/安装 | 原版APK安装、数据保留、真实权限与图片查看已有里程碑；通用MediaProvider/下载仍有缺口 |
| 音频/相机/传感器/GNSS | 参考中发现HAL桥不等于本项目已通；当前EmptySensors仍为0，gps没有真实provider。按宿主授权能力和真实数据逐项接入 |
| 属性与设备信息 | 只改私有客体视图；属性不能替代设备服务，不改手机硬件身份或宿主分区 |

不回到Debian重复首帧/codec，不回退私有图形库，不修改loader/假根线。后续由真实浏览器编辑、网页交互和媒体场景驱动缺口修复。

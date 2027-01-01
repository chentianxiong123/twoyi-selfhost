# 公开 WebView 启动服务与离屏页面回归

目标：替换剩余 WebView 启动服务的两仪定制，保持真实 provider 选择、权限、RELRO 与 WebView Zygote 链路，并将浏览器验证移到不抢宿主焦点的客体窗口中。

## 替换范围

固定来源与前轮一致：公开 QPR3 GSI **TQ3A.230805.001.A3 / 10454027**，services.jar SHA-256 为 `7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef`。

[webkit33.py](../gfxprobe/tests/local_sf/webkit33.py) 提取完整 `com.android.server.webkit` 包：**13 类、103 方法，全部原样**。ProcessDex 删除旧 13 类，写入 `classes10.dex`；生成 DEX 与公开提取结果逐字节一致。类数、重复类、私有引用、保留代码对已删除成员的引用检查继续生效。以样本冒充公开输入会被拒绝。services33.json 记录来源、范围和空 adapted_methods。

旧包有 104 方法；额外的 `startDeferredRelroCreation()`、`mDeferRelroCreation`、构造器对全局兼容位的读取，以及 Binder 首次加载触发的延迟路径均随旧定义移除。未保留或重命名延迟开关；公开 provider 选择、校验、回调和权限代码不改。

本轮替换的是 system_server 里的 WebView 更新服务，不是整个 Chromium/provider。provider APK 及其 libwebviewchromium.so 仍从当前只读兼容样本提取；本轮没有换成另一个独立来源的公开 provider 发行件。

最终 services.jar 的 `ro.twoyi.bringup_minimal` 直接读取类 **5→4**：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController。全局兼容位仍不可删除。

## DNS 有限等待

发现并确定复现的缺陷：旧客体客户端把连接、请求和完整宿主 DNS 解析共用一个 3000 ms 截止时间。模拟服务端在 3400 ms 返回有效地址时，客体约 3003 ms 返回 EAI_SYSTEM/ETIMEDOUT，服务端随后 EPIPE、sent=0。

客户端现分为连接/请求 **3000 ms** 与完整响应 **15000 ms** 两个固定总时限。响应分片不续期；仍保留同 UID 服务端认证、宿主 PID/starttime/身份表认证、四 worker 上限和协议校验，不加入其他 DNS 服务或硬编码地址。宿主日志增加 resolve_ms、authorized、send_errno，区分慢解析、身份失效和发送错误。宿主 libc 解析仍遵循它自己的策略；本次没有实现解析任务取消，也不声称宿主 worker 15 秒内必定退出。

本地集成测试已通过：3401 ms 有效响应成功；只发半截头部时，客体约 15004 ms 超时，未因分片延长。原始实现运行同一新增回归会失败。既有 IPv4/IPv6、畸形响应、EOF、认证、端点冲突、容量和关闭测试通过。

上轮可见浏览器的 sent=0 缺少耗时和发送 errno；它与本次复现一致，但不能据此把历史失败唯一归因于超时。

## 真机回归方式

[WebViewCheck](../gfxprobe/tests/local_sf/home/WebViewCheck.java) 只由 `/data/check-webview` 触发；正常 HOME 不自动加载网页。等待真实 UserManager 解锁、BootReceiver 收到真实 BOOT_COMPLETED，并留 8 秒让原有服务回归完成后，单次创建 WebView，在客体 HOME 中挂载视图，先断言本地 JavaScript、中文 DOM 和计算结果，再通过默认 HTTPS 校验加载 example.org，检查真实标题、正文和 IANA 链接。没有 SSL 错误绕过。最后移除并销毁 WebView。HOME 增加普通 INTERNET 权限。

`system.py --webview` 同时要求：启动期 RELRO 子进程先于测试页面、WebView Zygote 完成预加载、两轮 DOM 通过、成功 DNS 响应发送给真实 HOME PID、既有系统服务回归全部通过。运行时摘要新增 libcontainer_dns.so，共应核对 119 路径。

该离屏长测明确保持**客体测试窗口唤醒**；不启动宿主 Activity、不发送全局输入、不改宿主休眠配置。

```sh
cd /home/a1/twoyi-selfhost/gfxprobe
python3 -u tests/local_sf/system.py 192.168.31.124:5555 --webview --window --seconds 60
```

## 最终运行结果

marble / Android 13，宿主 Linux UID **10227**、`untrusted_app`，本轮离屏运行 **60 秒，103 帧 / 5706 命令**，核对 **119 个运行时路径摘要**。启动期 RELRO creator 子进程先于页面创建，WebView Zygote 完成预加载；本地 JavaScript、中文 DOM 和真实 HTTPS 页面标题/正文/链接均通过。没有专门核验 RELRO 文件内容，不能将子进程启动写成文件内容验证。

实际 HOME PID **11143** 收到成功 DNS 回复：`error=0 entries=4 sent=1 resolve_ms=3 authorized=1 send_errno=0`。HOME/SystemUI 各派生一次，原有用户解锁及 DE/CE 读写、进程死亡重绑、并发属性/socket、网络权限、存储、锁、通知发布列表、AppOps 与键盘检查保留；alarm lateMs=12。

最终原始日志 `out/runtime33/webkit/offscreen-accepted.log` 完整输出全部成功判据；外层采集命令却返回 1，原因未确定。为核对结论，使用**未修改的 system.py 全部后置判据**只读复查同轮结束现场，`accepted-recheck.log` 退出 **0**；没有再启动一轮手机测试。`accepted-{guest,5,8,presents}.log` 保存同轮快照。只读 `ps` 核对结束后 UID10227 无残留进程。此结论限定为页面和现有判据通过，不宣称自动化外层退出问题已修复或 renderer 已稳定。

尤其是最终 `accepted-8.log` 末尾仍有一次 `getAndExecuteCommand(fd=256) returned unexpected error -14, aborting`，日志没有足够信息确定它属于哪个进程、是否发生于退出阶段；不能据此宣称整个会话无 Binder 错误。页面成功与这处待定位故障分别记录。

当前 ZIP 为 `out/local-system.zip`，手机为自家 `files/local-system.zip`，备份 `out/runtime33/webkit-good.zip`。最终 HOME 刷新时逐字节核对其他 ZIP 成员未变。宿主因 DNS 诊断完整重建并以 `--no-incremental -r` 安装；loader/Zygote JNI 未改。摘要如下：

| 产物 | SHA-256 |
|---|---|
| services.jar | `cba19af9230fbaaaa7724e99e628b1a721204c706138d8b819e405c45a73f12a` |
| services33.json | `767934468967deb606908ff412105f73d8484733774e0d45e64499c950eb50e3` |
| bootstrap.jar | `85aafc5c3b460ffac2e3de2c6a306a90abf2036061b1985171c72554cc22f696` |
| HOME.apk | `742847a7f5651b4e9123778a1ff47a9d0af26e5ab0ec0b538de45791b669747d` |
| libcontainer_dns.so | `893672772f2543976c39ed0801754621a9e6223a872cd7be0c702659dd863be6` |
| 宿主 liblocalsf.so | `9efc79b73fa19ba50301c667dc2e97d7ceccd6e1a3ee9f10520c780e077b7839` |

## 本轮失败与尚未解决的边界

首轮 `offscreen-first.log` 未通过：夹具在用户未解锁时初始化 Chromium，触发凭据存储不可用，随后再次初始化又遇到 native command line 已启动。已将测试改为真实解锁后单次创建，不改公开用户生命周期。

同轮还确定暴露独立问题：客体空闲约 60 秒时，PowerManager 的 ColorFade 截图经 SurfaceTexture 导入 EGLImage 返回 0x300c，随后 updateTexImage 异常导致客体 system_server 退出。**此问题尚未修复。** 本轮保持客体测试窗口唤醒，只验活动窗口中的 WebView；不作为空闲熄屏稳定性证明。ColorFade/截图缓冲导入仍需修复，不能只延长休眠时间当作解决。

解锁后即加载的第二轮 `offscreen-early-webview.log` 也未通过：首个 renderer 报 Binder `getAndExecuteCommand ... -14` 后退出，Chromium 随后终止 HOME。新 DNS 日志表明该轮首个 HOME 的发送失败为 `resolve_ms=1855 authorized=0 send_errno=13`，即响应时进程身份已失效；不是 3 秒解析超时。**该 Binder 故障尚未定位修复**；把页面检查延后到启动完成并不等于解决启动并发稳定性。新增硬断言拒绝 native FATAL 和 HOME 重启，DOM 失败会额外打印该固定测试页的标题、正文摘要和链接。

另一次 `offscreen-boot-complete.log` 实际仍用了旧 HOME：本地临时 ZIP 刷新误复用可变 ZipInfo，修改了原包的读取偏移而失败，执行命令又未在该步失败时停止。这轮不能算改后验证。临时脚本已修正为复制 ZipInfo、失败立即停止，刷新后逐字节比较所有未改成员，再运行下一轮。该问题没有改动原始镜像或手机正常会话目录。

正确刷新后的 `offscreen-settled.log` 保持 75 秒、102 帧/5486 命令，只有一次 HOME 派生，无客体致命异常；实际 HTTPS 已读到 Example Domain 标题、文档用途正文及 IANA 链接，但夹具错误要求正文里也出现标题字样，故原脚本仍退出 1，不能算最终通过。固定页的诊断 JSON 已用修正后的正文判据回放通过；随后将运行夹具改为检查实际正文中的 documentation examples。

原始日志、临时反汇编、二进制和 APK 只存忽略目录 `gfxprobe/out/runtime33/webkit/`。手机所有写入仅自家 `/data`，无 su、无系统或 vendor 分区写入，不改其他应用。仍有其余服务、SystemUI、资源/JAR 和部分 HAL 依赖样本；Keystore、KeyChain、downloads、客体加密及 Linux UID 隔离等既有缺口不变。不编完整 AOSP 镜像，无 Debian 依赖。

## 下一步

先定位 renderer Binder `-14`：在自研 Binder 的客体内存复制边界保留原始 errno、实际复制长度及失败方向，以有界诊断区分退出竞态、无效地址和跨进程生命周期问题，再修复根因。当前 `binder/compat.h` 将 process_vm_readv/writev 的非完整复制统一返回 EFAULT，诊断尚不足；本轮未修改 Binder 代码。随后处理 ColorFade 的 SurfaceTexture/EGLImage 导入，验证客体正常熄屏和恢复。

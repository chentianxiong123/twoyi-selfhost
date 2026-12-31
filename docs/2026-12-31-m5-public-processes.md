# 公开 AMS、ProcessList 与 ActiveServices 的容器适配

本轮接续[公开 SystemServer 启动链](2026-12-31-m5-public-systemserver.md)，用固定公开 Android 13 QPR3 实现替换进程与服务启动的三个完整类族。原先对应的 141 类实际移除，加入公开 139 类；旧 EarlySystemUserHomeStarter 及额外合成 lambda 不再保留。UserController、其他未选服务、SystemUI、资源和部分 HAL 仍需兼容样本，不能据此宣称完整系统包已独立。

## 来源与实现

来源沿用固定公开 GSI TQ3A.230805.001.A3 / 10454027，services.jar SHA256 为 7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef，由 framework33.py 校验；没有编译完整 AOSP 镜像，也没有向仓库加入上游源码或反汇编。

| 类族 | 公开类数 | 公开方法总数 |
| --- | ---: | ---: |
| ActivityManagerService 及内部/合成类 | 96 | 998 |
| ProcessList 及内部/合成类 | 20 | 198 |
| ActiveServices 及内部/合成类 | 23 | 210 |

[process33.py](../gfxprobe/tests/local_sf/process33.py)只处理固定公开输入，变动 5 个方法，所有公开方法签名保留。其余 1401 个方法原样保留：

- ProcessList.writeLmkd：转调自研 ProcessPolicy，明确返回 false，表示没有客体 lmkd，命令未应用；不伪造成功 ACK、计量或低内存杀进程能力。
- ProcessList.startProcessLocked：检查固定 QPR3 的存储视图枚举 0..4，未知视图明确拒绝；保留公开权限检查、GID 计算、hidden API 策略及 Zygote 参数构造。这里仍没有独立挂载命名空间或 Linux UID 隔离。
- ProcessList$KillHandler.handleMessage：接到 lmkd 重连消息时明确记录后返回，不循环重试不存在的守护；其他消息保留公开处理。
- ActiveServices.bringUpServiceLocked：没有 app-zygote/preload 后端，保留现有 primary 或公开 WebView 专用 HostingRecord，不再切换到 app-zygote；隔离服务的客体 UID 分配和原权限检查保留。
- AMS.addAppLocked：已有存活的 persistent ProcessRecord 不再次启动，避免显式启动的 SystemUI 又被 persistent-app 遍历启动一份。没有改写公开 systemReady 的 HOME 和用户广播时序。

[ProcessPolicy.java](../gfxprobe/tests/local_sf/server/ProcessPolicy.java)提供上述自有策略。进程仍通过已有 Zygote，由原 SystemServer 的 PID、启动时间及 socket 凭据认证；Zygote JNI 保持原样。回归暴露的 socket 地址并发问题另外做了局部 loader 修复，并完整更新同一宿主 APK，见下文。

[ProcessDex.java](../gfxprobe/tests/local_sf/ProcessDex.java)核对 139/141 类集合、替换数量、两个被移除的额外类，并拒绝未替换类引用已移除的字段、方法或类型。所有旧定义从各 DEX 删除，再将公开类族写入 classes5.dex。构建次序为 storage → startup/network → process → Connectivity/Stats/Tethering，最终摘要仍由 services33.json 与运行包核对。

旧全局 ro.twoyi.bringup_minimal 继续保留给 UserController 等尚未迁移的服务；本轮选择的三个类族不再读取它。网络累计移除 67 个私有类的历史数字不与本轮 141/139 类替换混算。

## 验证

已通过构建、方法集合检查、私有输入拒绝与锚点变化拒绝检查。新增 HOME 独立进程测试服务，分别请求普通进程和 isolatedProcess/useAppZygote 服务，验证 Binder 身份、真实进程死亡及重新绑定；只在离屏回归的 check-services 标记存在时自动执行。

marble / Android 13、普通 untrusted_app、Linux UID10227，最终两组回归均退出 0：

- 离屏 45 秒，75 帧 / 3637 命令，118 个运行路径摘要匹配。公开 systemReady 启动 HOME，phase1000、BOOT_COMPLETED、PermissionController 权限与角色落盘，以及既有网络、策略、统计、tethering、Wi-Fi、存储、键盘、alarm（lateMs=11）、AppSearch 检查通过。
- 普通独立进程与 isolatedProcess/useAppZygote 服务各绑定两次，真实 Binder 身份 4 次、死亡通知与 ServiceConnection 断开 4 次、重新绑定 2 次通过；每轮子 PID 变化，四个子进程的实际 Linux UID 一致。测试子进程只在回复后主动结束自己，相关 Scheduling restart 日志为有意死亡夹具。没有 lmkd 重连循环。
- 独立可见 HTTPS 浏览通过，已查看 WebMonkey 的 example.org 正文截图；中英法正文可见，部分其他文字仍缺字。SystemUI 单次启动，21 个客体 PID 退出后零残留。公开 Binder/HIDL 与 DNS transport=container-v1 均保留。

本地日志：out/runtime33/process-property-after.log、process-property-after-guest.log、process-https-final.log；可见现场为 out/local/resolver-20261231-221006/，含 viewport.png、result.json 与各进程日志。二进制、截图和原始运行日志不入库。

### 回归发现并修复的 socket 并发问题

首轮生命周期夹具误用了 Android 13 没有的 Path.of，改为 BufferedReader/FileReader 后通过。随后可见回归在公开 AMS.finishBooting 写 sys.boot_completed 时遇到属性 socket 的 ENOENT，导致 SystemServer 致命异常；客体私有属性服务已存在，因此没有改写 finishBooting、补假成功或忽略异常。

定位到 loader_shim.c 的 bind/connect 共用进程全局 shim_sockaddr_buf。ART 多线程同时转换不同 Unix 地址时会互相覆盖；[PropertyCheck.java](../gfxprobe/tests/local_sf/home/PropertyCheck.java)在客体 HOME 中并发写属性和连接不存在的 /data socket，修复前直接复现“Connected to an absent guest socket”。此前测试脚本尚未加入该新检查的硬断言，原脚本退出 0 不能作为这项测试通过；失败日志保留在 process-property-before-guest.log。

修复只把 socket 地址改为每次 SIGSYS 调用的栈内存，改用独立 raw syscall 指令位置识别 handler 自身调用。BPF 比较完整 64 位指令地址，且只用于 bind/connect；客体其余调用仍走原路径转换。没有持锁跨越阻塞 connect，没有改变路径规则、凭据或假根其他语义。properties.c 仍只修改客体共享属性区，不向宿主 init 转发。宿主 APK 因这一 native 修复完整重建并用 --no-incremental -r 更新，没有使用 su。

修复后同一夹具的 8 线程 / 1000 次属性写入与读回 / 4000 次不存在 socket 连接通过；system.py 已将成功标记和失败日志作为硬判据。随后同一个运行包通过上述 45 秒完整回归与真实 HTTPS 可见启动，首轮失败现场 out/local/resolver-20261231-215534/ 保留。

复现（仓库 gfxprobe/）：

    _JAVA_OPTIONS=-Xmx384m bash tests/local_sf/build.sh --bundle
    _JAVA_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
    python3 tests/local_sf/system.py 192.168.31.124:5555 --install --home --window --seconds 45
    python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555

手机仅自家 APK 的 /data，不使用 su、不修改宿主设置或其他应用、不触碰 system/vendor 分区。客体进程仍共享宿主 Linux UID；Binder 的客体身份与权限检查不能视为 Linux 安全隔离。

下一目标是公开 UserController 与用户解锁/启动广播链，逐项消除剩余服务对 ro.twoyi.bringup_minimal 的依赖；SystemUI、资源及部分其他服务/HAL 尚未替换。无客体 lmkd、独立 cgroup、app-zygote preload 或 Linux UID 隔离，本轮不将这些能力算作完成。

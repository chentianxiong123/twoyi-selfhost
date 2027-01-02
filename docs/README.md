# 文档导航

本页是仓库文档的主入口，按接手阅读顺序和工程阶段排列。文件仍留在原路径，避免破坏历史记录里的相对链接。遇到状态冲突时，优先采用日期较新的阶段记录和对应原始证据；历史方案文档用于了解决策过程，不代表当前实现状态。

## 1. 接手与当前状态

**2027-01-02 当前：** [默认系统不再读取两仪样本根目录](2027-01-02-m5-generated-profile.md)。默认系统样本负载输入已降到0：最后的APEX清单和linker配置由本项目生成，公开图形HAL成为默认选择。无样本root参数的完整打包、ART普通VM/Zygote、一次真机网页/桌面/计算器/最近任务通过（324帧/74输入/23PID回收）。仅上传124,295B尾部，零宿主APK安装，正常b不变。当前系统out/public-profile/independent-system.zip（5ab74d81…20705），宿主沿用public-equivalent；只写本包/data，无su。下一步迁移build_hidl/platform-binder/InputReader等原生构建的样本链接目录；不能宣称全链路已独立。电脑窗口诊断新旧包均在HIDL注册失败，不计通过。

**2027-01-02 当前：** [公开 SurfaceFlinger、libgui、libui 真机接通](2027-01-02-m5-public-surfaceflinger.md)。图形三项实际替换为公开QPR3，另150个库切公开来源（91字节相同、59仅build-id不同）。一次66.6秒网页/桌面定点运行通过，361帧/70输入/23PID回收；完整打包和315路径摘要检查通过。仅6.7MB尾部更新，零APK安装、正常数据保留。手机系统out/public-native/system.zip（83f83414…d2026）、宿主仍merged-post；未选服务和部分native/HAL仍依赖样本。

**2027-01-02 前轮：** [启动与共享 Java 库统一公开来源](2027-01-02-m5-public-classpath.md)。35个JAR和29份classpath片段改从固定公开QPR3提取，禁止JAR静默回退参考目录。一次完整打包通过，788个解压条目与上一轮重建完全相同，手机零上传/安装/运行。services.jar未选类和部分native/HAL仍依赖样本；下一步转原生组件。手机仍public-webview系统包、merged-post宿主。

**2027-01-02 前轮：** [公开 WebView provider 与平台绘制支持库](2027-01-02-m5-public-webview-provider.md)。默认打包切到固定 Google QPR3 完整 APK、RELRO 加载器及平台绘制支持库；内核仍为109，原包的Java/arm64内核本来就是相同公开实现。一轮51.3秒真机网页点击/滚动/翻页/BACK、HOME、计算器及原任务恢复通过，348帧、67输入、23PID回收。零宿主APK安装，正常数据保留。当前系统out/public-webview/system.zip（a7343684…9259d1），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开SystemUI与媒体服务](2027-01-02-m5-public-systemui-media.md)。公开SystemUI原包与媒体服务已接通：完整媒体包194类换为公开QPR3；真实媒体会话/回调/释放通过。最终43.9秒真机桌面/计算器/HOME/最近任务恢复/退出通过，273帧、19PID回收。新数据默认无锁屏，声音输出仍缺。去掉5项ro.twoyi.*属性，0次APK安装，正常数据保留。当前系统out/public-media/final/system.zip（1a031ddf…e16df），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开框架资源与SystemUI启动缺口](2027-01-02-m5-public-framework-resources.md)。公开framework-res.apk已默认替换，12,336个资源ID一致；去掉两仪默认浏览器配置。一次33.3秒真机桌面/计算器/HOME/最近任务恢复/退出通过，242帧，19PID回收，无APK重装、正常数据保留。当前系统out/public-res/system.zip（2e9911f9…fccb3），宿主仍merged-post版。公开SystemUI整包试跑被缺失media_router服务阻断，失败候选已撤回；下一步补真实媒体服务依赖，SystemUI尚未替换。手机仅本包/data，无su。

**2027-01-02 前轮：** [公开显示、电源与锁屏策略](2027-01-02-m5-public-display-policy.md)。公开显示、电源与锁屏策略124类/1255方法已原样切到固定公开QPR3；删除显示几何属性解析和host_managed_display分支。一次32.6秒真机短测通过桌面/计算器/HOME/最近任务恢复/退出，222帧，18PID回收。未重装APK，仅上传7,719,296B，正常数据保留，手机仅本包/data、无su。当前系统out/public-display/system.zip（e9621a01…d06ae3），宿主仍merged-post版。SystemUI未声明KeyguardService，本轮未实现锁屏认证；下一主攻公开SystemUI与匹配资源，整体镜像尚未独立。

**2027-01-02 前轮：** [公开待机、电池与同步服务](2027-01-02-m5-public-power-sync.md)。待机/电池/同步三组完整类族共199类、1244公开方法原样替换，services.jar旧降级开关读取3→0；兼容SystemUI仍读取，属性暂保留。仅一次47.9秒离屏实测通过三服务查询和真实联网任务，70帧、无APK安装；正常数据保留，仅本包/data，无su。当前系统out/public-power/system.zip（12e279ff…ad420），宿主仍merged-post版。下一主攻窗口管理/系统界面剩余定制，公开镜像独立与通用应用兼容尚未完成。

**2027-01-02 前轮：** [公开任务调度网络约束替换](2027-01-02-m5-public-job-network.md)。任务调度网络控制整组10类/87方法切到公开QPR3，移除两仪无网络降级分支；旧兼容位直接读取类4→3。仅一次47.6秒定向真机运行通过：联网任务实际执行、不可用网络任务保持pending。无APK安装，尾部更新7,698,006B，正常数据保留。当前系统out/public-jobs/system.zip（ea19e3b6…bbd1a），宿主保持merged-post版；手机仅本包/data，无su，后续按改动短测。

**2027-01-02 前轮：** [窗口提交合并与浏览器连续使用](2027-01-02-m5-window-post.md)。硬件绘制版本连续12轮网页/桌面及手机HOME恢复通过，未复现旧点击失效。新增按能力协商的APP_GPU_POST，提交/解绑往返4→2，GPU完成与身份/lease校验保留；改后仅一次58秒定向验证通过，实际264次POST。当前宿主out/merged-post/host/container.apk、系统out/merged-post/system.zip（50929dfb…09e3）；正常数据保留，仅本包/data，无su。后续按改动短测，无新故障不重复长回归。

前轮：[WebView真实硬件绘制](2027-01-02-m5-webview-texture-images.md)。真实纹理 EGLImage 已打通 WebView 硬件绘制：201次OnDrawHardware、220次DrawAndSwap，196个瓦片样本硬预算25MiB。图像支持跨context与源资源删除后的保活，PID/start及lease检查保留。修复首轮8条GPU连接耗尽，上限有界调整为16，窗口仍32槽/64MiB。带观察三轮及撤观察后的生产三轮网页/桌面/手机HOME分别通过；最终736帧/221输入/21PID回收，正常数据保留。原偶发点击问题仍未宣称根治。当前宿主out/texture-image/host/container.apk，系统out/texture-image/final/system.zip（4c70b4fc…c311e98）；仅本包/data，无su。

前轮：[浏览器返回跳位与硬件绘制入口](2027-01-02-m5-browser-scroll-anchor.md)。测试页文字增加 inline span，修正 Chromium 文字锚点返回时 -28px 跳位，严格位置断言保留。六轮带观察的完整联测通过；撤诊断后生产三轮网页/桌面切换及手机 HOME 恢复全部 exit0（732帧/226输入/21PID）。引擎未改，原偶发点击失效尚未确认根治。查到 WebView 硬件绘制要求 EGL_KHR_gl_texture_2D_image，当前仅支持原生缓冲图像源；下一步补真实纹理 EGLImage，不能只加扩展名。零APK安装/全ZIP上传，正常数据与生产载荷恢复，仅本包/data。

前轮：[Binder具体事务与Zygote缓存预热](2027-01-01-m5-browser-desktop-stability.md#binder具体事务与zygote缓存预热)。补齐原生Zygote ICU/数字/日期缓存钩子，三轮真实浏览器/桌面/手机HOME回归通过：106秒、658帧、223输入、21PID退出。首次DOM6.442秒，参考6.341秒，未证明冷启动提速。具体Binder事务已分段，下一步转服务/UI初始化及偶发滑动后点击无导航；后者尚未根治。夹具增加页面帧稳定与真实touch观测，不重试输入。宿主零安装，本轮仅尾部上传323522B，原正常数据恢复、无进程/锁/reverse残留。当前系统out/zygote-hooks/candidate/system.zip（cdcc726f…6a91427），bootstrap8152ec2e…511a84；两份Binder库不变，诊断库已撤。宿主仍out/colorfade/host/container.apk，runner用--staged。仅本包/data，无su，绝不碰宿主system/vendor；-Xint/JIT关闭/显式核心镜像保留。

此前：[公开WebView更新服务](2027-01-01-m5-public-webview.md)。13类/103方法原样替换，删除延迟RELRO定制，旧兼容位读取类5→4。DNS响应改为独立15秒总预算，延迟/分片超时回归通过；provider仍来自兼容样本。

1. [项目交接书](01-交接书-Agent原生OS.md)：目标、边界、工程规则和接手说明。
2. [资产位置索引](00-资产位置索引.md)：镜像、外部资产、工具及证据位置。
3. **当前主线：** [公开WebView provider与加载库](2027-01-02-m5-public-webview-provider.md) · [公开SystemUI与媒体服务](2027-01-02-m5-public-systemui-media.md) · [公开WebView更新服务](2027-01-01-m5-public-webview.md) · [公开AppOps服务与策略](2027-01-01-m5-public-appops.md) · [公开通知包](2027-01-01-m5-public-notifications.md) · [公开 LockSettingsService](2027-01-01-m5-public-locksettings.md) · [公开 UserController](2026-12-31-m5-public-usercontroller.md) · [公开 AMS 与进程/服务启动](2026-12-31-m5-public-processes.md) · [公开 SystemServer 启动链](2026-12-31-m5-public-systemserver.md) · [公开 QPR3 framework.jar](2026-12-31-m5-public-framework.md) · [输入栈](2026-12-31-m5-inputreader.md) · [系统服务 JNI](2026-12-31-m5-platform-services.md) · [ART、平台 JNI 和显示配置](2026-12-31-m5-art-framework.md) · [Bionic、网络、HWUI 和 Vulkan loader](2026-12-31-m5-sdk33-runtime.md) · [平台 Binder](2026-12-31-m5-platform-binder.md) · [公开 HIDL 和供应商 Binder](2026-12-31-m5-vndk-binder.md)。默认已用自研 Binder/HIDL 传输和 DNS；存储、网络、启动、进程、用户、LockSettings及通知包已迁移，AppOps服务及策略、WebView更新服务已迁移，renderer Binder复制与熄屏ColorFade已修复，完整桌面浏览器四轮连续切换、持久启动与手机HOME恢复通过。输入动画等待已移除，后续重点是实际页面冷启动与剩余兼容组件替换。WebView provider与加载库已固定公开来源。尚无客体Keystore。公开SystemUI与资源已替换；仍依赖样本的未选服务、其他 JAR 和部分 HAL；不编完整 AOSP 镜像。[桌面检查点](2026-12-30-m5-full-desktop.md)：壁纸/三键、转场、自研最近任务恢复/关闭已通，通知内容未完整验收。[构建](../gfxprobe/README.md)。
4. [M5 共享 backing 验证](2026-12-16-m5-vulkan-shared-backing.md)：共享内存跨进程读回实验，作为 M5 证据补充。
5. [交接提示词](GPT-handoff-prompt.md)：供新会话接管使用；其中较早章节可能保留历史状态，须以本节第 3 项及其引用证据为准。

## 2. 项目目标与架构决策

- [项目理解审计与自研边界](2026-12-11-项目理解审计与自研边界.md)
- [自研目标纠偏：完整现代 Android 沙箱是必选底座](2026-12-11-自研目标纠偏-完整现代Android沙箱是必选底座.md)
- [自研运行层接口契约矩阵与 P0 验收表](2026-12-11-自研运行层接口契约矩阵与P0验收表.md)
- [不编译 AOSP 的独立 Android 13 底座与启动适配](2026-12-11-不编译AOSP的独立Android13底座与启动适配.md)
- [Android 13 guest 依赖分级与替换边界](2026-12-11-Android13 guest依赖分级与替换边界.md)
- [Android 13 移植依赖与自主底座开工门槛](2026-12-10-Android13移植依赖与自主底座开工门槛.md)
- [自研免 Root 运行层原理与可行性门槛](2026-12-11-自研免Root运行层原理与可行性门槛.md)
- [全项目机制闭环审计与自研切分](2026-12-11-全项目机制闭环审计与自研切分.md)
- [离线推演：自有运行层承接 Android 13](2026-12-11-离线推演-自有运行层承接Android13实现路径.md)
- [并行任务拆分与验收计划（历史计划）](2026-12-12-并行任务拆分与验收计划.md)

## 3. 参考项目、版本与镜像来源

- [两仪设备桥接与客体设备信息修改](android-container/2026-12-30-twoyi-device-bridges.md)：分清旧公开源码、13 客体HAL/native与属性修改；定位当前libc的宿主DNS通道2/19。后续已据此实现自研通道2并完成外网真机，通道19/其他设备HAL仍缺。
- [GLES codec 构建与实际绘制往返](android-container/2026-12-29-gles-codec.md)：公开 gfxstream 状态/编解码层已通过 Android arm64 完整链接和本机像素往返；后续已接入窗口/AHB producer 并完成手机应用 HWUI，当前范围见上述浏览器里程碑。[构建说明](../gfxprobe/codec/README.md)。
- [应用 HWUI：gfxstream、libhybris、Oronix 对照与独立任务提示词](android-container/2026-12-29-hwui-reference.md)：窗口 producer 与 GLES 语义的两项缺口、可复用层和具体适配边界。
- [镜像 provenance 与 Android 13 入口核对](2026-12-13-image-provenance-and-13-entry.md)
- [真实 linker handoff 与 Android 13 入口契约](2026-12-11-真实linker交接验证与Android13入口契约.md)
- [两仪公开源码直接核验：启动输入与二进制边界](2026-12-11-两仪公开源码直接核验-启动输入与二进制边界.md)
- [上游源码位置与版本说明](upstream-sources.md)
- [三版本解包与机制全解（2026-12-09）](2026-12-09-两仪Twoyi项目参考-三版本解包与机制全解.md)
- [三版本解包与混淆分析（2026-12-05，早期记录）](2026-12-05-两仪Twoyi项目参考-三版本解包与混淆分析.md)
- [旧源码启动关键路径与自研改造规格](2026-12-11-旧源码启动关键路径与自研改造规格.md)
- [自研路径与进程连续性：公开实现核验](2026-12-11-自研路径与进程连续性-公开实现核验.md)
- [自研极速安卓容器：公开资料与源码追查](2026-12-11-自研极速安卓容器-公开资料与源码追查.md)
- [libloader 版本差异与自主实现评估](2026-12-10-libloader版本差异与自主实现评估.md)
- [0.7.5 loader 启动与 broker 协议静态规格](2026-12-10-loader075启动与broker协议-静态规格.md)
- [0.7.5 loader libc bridge 与启动交接静态规格](2026-12-10-loader075-libc-bridge与启动交接-静态规格.md)
- [A-0 ROM artifact 协议规格与验证](2026-12-09-A-0-ROM-artifact协议规格与验证.md)
- [Agent 原生 OS 定位文档（2026-12-06）](2026-12-06-Agent原生OS-在封闭移动系统里撕开agent原生入口.md)
- [项目资产总账与进度总纲（2026-12-09，历史基线）](2026-12-09-两仪项目资产总账与进度总纲.md)

## 4. 实施阶段：路径层、guest 与启动

按阶段顺序阅读；较早的断点文档保留作历史，不覆盖后续验收结论。

1. [Android 8.1 QEMU 先试水](2026-12-11-Android81先试水-QEMU原生程序与路径验证.md)
2. [P1 运行期路径 Trap 原型与设备验证门槛](2026-12-11-P1运行期路径Trap原型与设备验证门槛.md)
3. [M1：Android 13 最小可重定位 rootfs](2026-12-13-guest13-min-rootfs.md)
4. [M2a：ELF 映射、auxv 与跳转](2026-12-13-loader-shim-m2a.md)
5. [M2b：双镜像 handoff 与路径 Trap](2026-12-13-loader-shim-m2b.md)
6. [任务 C：linker path/FD 合约](2026-12-13-task-c-linker-path-fd-contract.md)
7. [M3 设备集成断点（2026-12-13，历史）](2026-12-13-m3-shim-device-handoff.md)
8. [M3 设备验收（2026-12-14）](2026-12-14-m3-shim-device.md)
9. [M4：guest exec 二次 handoff](2026-12-14-m4-exec-in-process-handoff.md)
10. [M5：init 到 Java ZygoteInit](2026-12-14-m5-zygote.md)
11. [M5：Zygote 到 SystemServer / Vulkan 设备枚举](2026-12-15-m5-system-server.md)
12. [M5：gralloc backing 导入 Vulkan image](2026-12-16-m5-gralloc-image-import.md)

## 5. 专题清单与调研

- [Android 13 ART / Zygote 文件清单](2026-12-13-guest13-art-list.md)
- [ART 清单任务原始材料](2026-12-13-art/)
- [Android 13 guest 启动依赖与替换边界](2026-12-11-Android13 guest依赖分级与替换边界.md)
- [binder13 独立诊断](../binder13/README.md)：原生 Binder probe 和环境限制记录。
- [Android 13 图形与显示缓冲契约调研](web-evidence/2026-12-11/rootless-display-buffer-contract.md)
- [两仪现代版本公开资料](web-evidence/2026-12-11/twoyi-modern-README.md)
- [Android 启动恢复边界](web-evidence/2026-12-11/android-boot-resume-boundaries.md)
- [Android linker namespace 边界](web-evidence/2026-12-11/android-linker-namespace-boundary.md)
- [Termux exec 边界](web-evidence/2026-12-11/termux-exec-boundary.md)
- [Wayondroid rootless 公开证据（仅对照资料）](web-evidence/2026-12-11/wayondroid-rootless-evidence.md)

## 5.1 假根方向（musl Alpine 假根 · APK 内的 pi 运行环境）

与 §4 的 Android 13 主线共用同一个 loader shim / seccomp 路径层，区别只在 guest world（Alpine musl rootfs，`$R=/data/user/0/com.example.pi/rt`）。`~/桌面/假根文档-20261223` 是指向 `docs/fake-root/` 的软链。

- [假根项目说明与接手提示词（v2 · 2026-12-23）](fake-root/假根项目-单开提示词-20261223.md)
- [假根问题总表与可修性判定（2026-12-23）](fake-root/两仪-问题总表-可修性判定-20261223.md)
- [shim syscall 翻译缺陷排查报告（2026-12-21/24）](fake-root/两仪-shim-syscall翻译缺陷-排查报告-20261221.md)
- [假根能力边界实测（2026-12-23）](fake-root/两仪-假根能力边界-实测-20261223.md)
- [seccomp 实测（2026-12-20）](fake-root/两仪-seccomp实测-20261220.md)
- [exec 限制：AOSP 策略原文与 loader 进 APK 方案](fake-root/两仪-exec限制-AOSP策略原文与loader进APK方案-20261223.md)
- [Enforcing 下的预测：mmap 与 execveat](fake-root/两仪-Enforcing下的预测-mmap与execveat-20261223.md)
- [假根能不能自己实现 /dev](fake-root/两仪-设备根-dev-实测与方案-20261223.md)
- [假根图形化路线思考](fake-root/两仪-图形化路线思考-20261223.md)
- [假根 wine 类比：C 库墙、bionic 独立环境、边界与方案](fake-root/两仪-假根wine类比-C库墙-bionic独立环境-边界与方案-20261221.md)
- [与用户态内核的区别](fake-root/两仪-与用户态内核的区别-20261223.md)
- [两仪、TwoYi 与光速虚拟机内部环境实测](fake-root/两仪-TwoYi与光速虚拟机-内部环境实测-20261223.md)
- [用户级容器生态调研](fake-root/用户级容器生态-调研-20261223.md)
- [pi 住进 musl 路线判断](fake-root/pi-住进musl-路线判断-20261220.md)
- [pi bug：tool_call_id 空值毒化会话](fake-root/pi-bug-tool_call_id空值毒化会话-20261221.md)
- [ANDROID-DEPLOY-agentlink](fake-root/ANDROID-DEPLOY-agentlink.md)
- [假根 shim 修复与实测（2026-12-24）](fake-root/2026-12-24-shim-修复与实测.md)

## 6. 证据目录

| 目录 | 内容与边界 |
|---|---|
| [device-evidence/](device-evidence/) | 手机侧原始报告、trace 和设备检查记录。设备写入始终只允许 `/data`，严禁触碰 system 分区。 |
| [loader-evidence/](loader-evidence/) | loader、guest、M5 图形控制实验的输出、哈希与清单。 |
| [web-evidence/](web-evidence/) | 外部资料、公开仓库核验和技术边界摘录；不是本项目运行证据。 |
| [a0-evidence/](a0-evidence/) | ROM artifact / A-0 分析输入与离线证据。 |
| [upstream-provenance/](upstream-provenance/) | 外置上游仓库的 commit、来源和文件校验记录；上游源码本身不入库。 |

当前 M5 真机结果见 [gfxprobe/evidence](../gfxprobe/evidence/)。早期图形验证位于 `loader-evidence/graphics-control/m5-gralloc-import/` 与 `loader-evidence/graphics-control/m5-shared-backing/`。QEMU/Lavapipe 结果只证明诊断环境中的相应路径，不能写成手机或产品验收。

## 7. 仓库组件入口

- [根 README](../README.md)：项目目标、现状和仓库结构。
- [p0/](../p0/README.md)：自研 runner 与 guest 路径解析原型。
- [broker/](../broker/README.md)：Unix request/reply 原型，不能等同 Android Binder。
- [path-trap/](../path-trap/)：Android probe、loader shim、guest 清单和 QEMU 图形诊断工具。
- [gfxprobe/](../gfxprobe/README.md)：marble / Android 13 / Adreno 725 图形能力探针及报告。
- [binder13/](../binder13/README.md)：Binder UAPI 独立诊断探针。

## 8. 文档维护约定

- 新增阶段记录时，在本页加入链接，并在根 README 更新当前阶段摘要。
- 每份实验记录注明环境、命令、结论等级（已证 / 推断 / 未验证）和证据路径。
- 旧记录保留原文并标为历史；若与新证据冲突，以新记录和原始数据为准，避免静默改写历史。
- 资产绝对路径或外部主机状态变化时更新 [资产位置索引](00-资产位置索引.md)。
- 设备实验只能在 `/data` 读写；不触碰 system 分区、不 remount、不改系统配置。

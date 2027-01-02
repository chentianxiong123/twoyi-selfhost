# 安卓容器 · 显示（gfxprobe）

**2027-01-02 当前：** [SystemUI独立预编译与冷启动](../docs/2027-01-02-m5-systemui-dexpreopt.md)。SystemUI公开ART独立预编译已在手机普通应用域加载（执行映射已确认），两轮网页/桌面通过。第二轮framework 3.879秒、首次DOM 6.434秒；前版参考4.562/7.115秒，首轮含迁移为4.526/7.439秒，有限对照不宣称稳定收益。构建显式加 --precompile-systemui，2线程/384MiB堆，首次约65秒、支持缓存，不编整套AOSP、不在手机编译。当前系统 out/dexpreopt/deployed.zip（dd0de083…f3e6bd），宿主仍 startup-system/final/container.apk；无重装，仅传约14MB尾部，正常b已恢复，仅本包/data、无su。下一步集中framework/SystemServer执行开销。

**2027-01-02 当前：** [完整公开构建与 Java 内容缓存](../docs/2027-01-02-m5-public-build-cache.md)。单入口构建原生组件、宿主/客体应用和系统ZIP，不传样本root；已有公开缓存条件下完整构建256.2秒。六个Java阶段全部命中后，同一系统打包190.4→23.3秒（约8.2倍）；27个Java产物/记录不变，777项系统内容等价，重打包APK内部内容及证书一致。D8显式限堆384MB。本轮零手机操作，手机系统/宿主维持既有好包。下一步集中冷启动首屏；未宣称手机启动提速，尚未验空缓存整链。

**2027-01-02 前轮：** [原生构建退出两仪样本目录](../docs/2027-01-02-m5-public-native-build.md)。build_hidl、平台Binder、InputReader和公开图形HAL统一使用469项固定公开链接输入；无root参数实际构建通过。19个原生产物与修改前逐字节一致，24个入包原生路径与当前真机好包一致，因此本轮零手机上传/安装/运行。默认系统打包与本轮原生构建均不再需要样本root；尚未做空缓存整链构建。系统仍为out/public-profile/independent-system.zip（5ab74d81…20705），宿主仍public-equivalent。下一步收口完整构建入口并减少不变Java服务的重复构建；通用兼容/音频与电脑窗口诊断缺口仍在。

**2027-01-02 当前：** [公开 SurfaceFlinger、libgui、libui 真机接通](../docs/2027-01-02-m5-public-surfaceflinger.md)。图形三项实际替换为公开QPR3，另150个库切公开来源（91字节相同、59仅build-id不同）。一次66.6秒网页/桌面定点运行通过，361帧/70输入/23PID回收；完整打包和315路径摘要检查通过。仅6.7MB尾部更新，零APK安装、正常数据保留。手机系统out/public-native/system.zip（83f83414…d2026）、宿主仍merged-post；未选服务和部分native/HAL仍依赖样本。

**2027-01-02 前轮：** [启动与共享 Java 库统一公开来源](../docs/2027-01-02-m5-public-classpath.md)。35个JAR和29份classpath片段改从固定公开QPR3提取，禁止JAR静默回退参考目录。一次完整打包通过，788个解压条目与上一轮重建完全相同，手机零上传/安装/运行。services.jar未选类和部分native/HAL仍依赖样本；下一步转原生组件。手机仍public-webview系统包、merged-post宿主。

**2027-01-02 前轮：** [公开 WebView provider 与平台绘制支持库](../docs/2027-01-02-m5-public-webview-provider.md)。默认打包切到固定 Google QPR3 完整 APK、RELRO 加载器及平台绘制支持库；内核仍为109，原包的Java/arm64内核本来就是相同公开实现。一轮51.3秒真机网页点击/滚动/翻页/BACK、HOME、计算器及原任务恢复通过，348帧、67输入、23PID回收。零宿主APK安装，正常数据保留。当前系统out/public-webview/system.zip（a7343684…9259d1），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开SystemUI与媒体服务](../docs/2027-01-02-m5-public-systemui-media.md)。公开SystemUI原包与媒体服务已接通：完整媒体包194类换为公开QPR3；真实媒体会话/回调/释放通过。最终43.9秒真机桌面/计算器/HOME/最近任务恢复/退出通过，273帧、19PID回收。新数据默认无锁屏，声音输出仍缺。去掉5项ro.twoyi.*属性，0次APK安装，正常数据保留。当前系统out/public-media/final/system.zip（1a031ddf…e16df），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开框架资源与SystemUI启动缺口](../docs/2027-01-02-m5-public-framework-resources.md)。公开framework-res.apk已默认替换，12,336个资源ID一致；去掉两仪默认浏览器配置。一次33.3秒真机桌面/计算器/HOME/最近任务恢复/退出通过，242帧，19PID回收，无APK重装、正常数据保留。当前系统out/public-res/system.zip（2e9911f9…fccb3），宿主仍merged-post版。公开SystemUI整包试跑被缺失media_router服务阻断，失败候选已撤回；下一步补真实媒体服务依赖，SystemUI尚未替换。手机仅本包/data，无su。

**2027-01-02 前轮：** [公开显示、电源与锁屏策略](../docs/2027-01-02-m5-public-display-policy.md)。公开显示、电源与锁屏策略124类/1255方法已原样切到固定公开QPR3；删除显示几何属性解析和host_managed_display分支。一次32.6秒真机短测通过桌面/计算器/HOME/最近任务恢复/退出，222帧，18PID回收。未重装APK，仅上传7,719,296B，正常数据保留，手机仅本包/data、无su。当前系统out/public-display/system.zip（e9621a01…d06ae3），宿主仍merged-post版。SystemUI未声明KeyguardService，本轮未实现锁屏认证；下一主攻公开SystemUI与匹配资源，整体镜像尚未独立。

**2027-01-02 前轮：** [公开待机、电池与同步服务](../docs/2027-01-02-m5-public-power-sync.md)。待机/电池/同步三组完整类族共199类、1244公开方法原样替换，services.jar旧降级开关读取3→0；兼容SystemUI仍读取，属性暂保留。仅一次47.9秒离屏实测通过三服务查询和真实联网任务，70帧、无APK安装；正常数据保留，仅本包/data，无su。当前系统out/public-power/system.zip（12e279ff…ad420），宿主仍merged-post版。下一主攻窗口管理/系统界面剩余定制，公开镜像独立与通用应用兼容尚未完成。

**2027-01-02 前轮：** [公开任务调度网络约束替换](../docs/2027-01-02-m5-public-job-network.md)。任务调度网络控制整组10类/87方法切到公开QPR3，移除两仪无网络降级分支；旧兼容位直接读取类4→3。仅一次47.6秒定向真机运行通过：联网任务实际执行、不可用网络任务保持pending。无APK安装，尾部更新7,698,006B，正常数据保留。当前系统out/public-jobs/system.zip（ea19e3b6…bbd1a），宿主保持merged-post版；手机仅本包/data，无su，后续按改动短测。

**2027-01-02 前轮：** [窗口提交合并与浏览器连续使用](../docs/2027-01-02-m5-window-post.md)。硬件绘制版本连续12轮网页/桌面及手机HOME恢复通过，未复现旧点击失效。新增按能力协商的APP_GPU_POST，提交/解绑往返4→2，GPU完成与身份/lease校验保留；改后仅一次58秒定向验证通过，实际264次POST。当前宿主out/merged-post/host/container.apk、系统out/merged-post/system.zip（50929dfb…09e3）；正常数据保留，仅本包/data，无su。后续按改动短测，无新故障不重复长回归。

**2027-01-02 前轮：** [WebView真实硬件绘制](../docs/2027-01-02-m5-webview-texture-images.md)。真实纹理 EGLImage 已打通 WebView 硬件绘制：201次OnDrawHardware、220次DrawAndSwap，196个瓦片样本硬预算25MiB。图像支持跨context与源资源删除后的保活，PID/start及lease检查保留。修复首轮8条GPU连接耗尽，上限有界调整为16，窗口仍32槽/64MiB。带观察三轮及撤观察后的生产三轮网页/桌面/手机HOME分别通过；最终736帧/221输入/21PID回收，正常数据保留。原偶发点击问题仍未宣称根治。当前宿主out/texture-image/host/container.apk，系统out/texture-image/final/system.zip（4c70b4fc…c311e98）；仅本包/data，无su。

**2027-01-02 前轮：** [浏览器返回跳位与硬件绘制入口](../docs/2027-01-02-m5-browser-scroll-anchor.md)。测试页文字增加 inline span，修正 Chromium 文字锚点返回时 -28px 跳位，严格位置断言保留。六轮带观察的完整联测通过；撤诊断后生产三轮网页/桌面切换及手机 HOME 恢复全部 exit0（732帧/226输入/21PID）。引擎未改，原偶发点击失效尚未确认根治。查到 WebView 硬件绘制要求 EGL_KHR_gl_texture_2D_image，当前仅支持原生缓冲图像源；下一步补真实纹理 EGLImage，不能只加扩展名。零APK安装/全ZIP上传，正常数据与生产载荷恢复，仅本包/data。

**2027-01-01 前轮：** [Binder具体事务与Zygote缓存预热](../docs/2027-01-01-m5-browser-desktop-stability.md#binder具体事务与zygote缓存预热)。补齐原生Zygote ICU/数字/日期缓存钩子，三轮真实浏览器/桌面/手机HOME回归通过：106秒、658帧、223输入、21PID退出。首次DOM6.442秒，参考6.341秒，未证明冷启动提速。具体Binder事务已分段，下一步转服务/UI初始化及偶发滑动后点击无导航；后者尚未根治。夹具增加页面帧稳定与真实touch观测，不重试输入。宿主零安装，本轮仅尾部上传323522B，原正常数据恢复、无进程/锁/reverse残留。当前系统out/zygote-hooks/candidate/system.zip（cdcc726f…6a91427），bootstrap8152ec2e…511a84；两份Binder库不变，诊断库已撤。宿主仍out/colorfade/host/container.apk，runner用--staged。仅本包/data，无su，绝不碰宿主system/vendor；-Xint/JIT关闭/显式核心镜像保留。

**2027-01-01 前轮：ColorFade 截图导入已打通。** [实现与真机结果](../docs/2027-01-01-m5-colorfade-window-image.md)。应用EGL接受经完整身份/lease校验的窗口截图，补齐GL sibling与共享context/FBO引用保活，32槽/64MiB不变。150秒客体实测三轮熄屏/唤醒与一次60秒自然闲置恢复，四次截图导入成功，无ColorFade崩溃，255帧。外层首次因本地bootstrap参考旧版退出1，对齐构建后同一现场只读复核全部后置判据exit0，未重跑手机。宿主一次覆盖安装保留数据，客体尾部上传2,985,459B；当轮宿主out/colorfade/host/container.apk，系统候选out/colorfade/system.zip（82d2683d…38397），复跑--staged。仅本包/data，无su，结束UID10227零进程。核心镜像仍显式、-Xint；下一主线回到剩余兼容组件替换与可见浏览器/桌面稳定性，Keystore等缺口仍在。下方为历史记录。

**2027-01-01 前轮：[renderer Binder复制已修复](../docs/2027-01-01-m5-renderer-binder-copy.md)。** 真实process_vm复制在renderer后置限制下返回ENOSYS，旧实现误转EFAULT并中止；现用内核检查地址的私有非阻塞管道回退，保留真实坏地址失败。75秒真机实际命中回退，本地JS/中文、HTTPS与全部系统服务检查exit0，无Binder -14；本机两上下文正常/ENOSYS/EPERM的完整事务和ASan/UBSan通过。无宿主APK安装，两次ZIP尾部上传共265722B。手机当前对应out/binder-copy/fixed-system.zip（38e1c817…d0ec2），复跑用--staged。核心镜像仍显式选择、保持-Xint，下一主攻闲置ColorFade。下方为历史记录。

**2027-01-01 前轮：[窗口池耗尽已修复](../docs/2027-01-01-m5-binder-fda-lifetime.md)。** 公开用户态 Binder 缺少 FDA 随事务释放关闭的语义，使 HIDL 窗口 lease 泄漏；现补齐并保留普通 FD/clone。保持32槽/64MiB限制，完整真机 Fossify HWUI、重复弹窗、Settings、SQLite计算、返回及18进程回收通过，峰值16槽。没有宿主 APK 安装，只传两次ZIP尾部差量共324792B。手机系统候选现为out/window-lifetime/final-system.zip（93ab3e11…f0a07），宿主仍为out/art-startup/host/container.apk；核心镜像仍显式选择，保留-Xint，下一优先renderer Binder -14与ColorFade。以下为历史记录。

**2027-01-01 前轮：[核心启动镜像与运行复用已上机](../docs/2027-01-01-m5-core-boot-image-phone.md)。** 修复fork继承宿主ART低地址映射导致的镜像回退，两份客体VM实际加载5个core art；重复启动复用785条目、仅写131430B，离屏prepare274ms、Framework8467ms（单次，不是点击总耗时）。HOME/WebView本地JS/中文与HTTPS通过；前台重复弹窗触发32槽池耗尽/EGL_BAD_ALLOC，完整交互回归失败。候选宿主out/art-startup/host/container.apk，手机已安装；系统候选保留显式选择，不改默认包或-Xint。下一优先窗口/lease回收，Binder -14与ColorFade未修。以下为历史记录。

**2027-01-01：启动文件复用已实现，仅本机验证，未更新手机。** [改动、测试与限制](../docs/2027-01-01-m5-runtime-reuse.md)。正常 b 和隔离 b-test 均复用未变运行文件；正常会话保留 data/storage，隔离测试继续清理用户状态。当前真实包在电脑重复准备时复用769条目，ZIP内容写入从约578MiB降到正常128KiB、隔离131430字节。变化条目校验后原子替换，未变导入APK与开发ZIP均跳过复制/上传。候选宿主在out/runtime-cache-tests/container.apk，尚未安装；实际真机提速、ART加速和Binder/ColorFade故障仍待处理。

**2027-01-01 最新：公开WebView更新服务13类/103方法原样替换。** [实现、运行结果与边界](../docs/2027-01-01-m5-public-webview.md)。真实HOME离屏本地JS、中文和HTTPS正文通过，60秒103帧/5706命令、119路径及既有服务判据通过，同轮只读复核退出0；外层采集返回1原因未定。DNS客户端分开3秒请求/15秒响应预算，延迟及分片超时回归通过。旧兼容位读取类5→4，不可删全局位。下一主攻renderer Binder `-14`与熄屏ColorFade；最终8.log仍有一次Binder -14，尚不能判定发生进程/时机。provider APK和Chromium库仍来自兼容样本。手机仅自家/data、不用su、不抢宿主焦点；本轮更新宿主DNS实现，loader/Zygote JNI未改。以下为历史记录。

**2027-01-01 最新：公开AppOps服务与策略97类整体替换。** [实现与真机结果](../docs/2027-01-01-m5-public-appops.md)。757方法全部原样，删除旧定位缺失兼容位；普通应用check/note/start-finish及7项越权拒绝通过。最终离屏45秒57帧/2688命令、118路径和既有回归通过，SystemUI单次。旧兼容位读取类6→5，下一步WebView启动链；本轮未重试可见浏览器，前轮DNS/焦点失败仍待复测。手机仅自家/data，不用su，宿主APK/loader未改。以下为历史记录。

**2027-01-01 最新：公开通知包232类已整体替换并真机通过。** [实现与验证](../docs/2027-01-01-m5-public-notifications.md)。2337方法中2332原样、5处适配；使用明确的visual-user0-v1配置，无音频/振动/硬件灯输出，保留自研不可用音效查询端点。渠道、发布/更新/取消/删除与7项越权拒绝通过，Zen状态不变；45秒90帧/4089命令、118路径及原有回归通过。同一服务前次可见HTTPS正文通过、21PID退出零残留；最终可见重试遇DNS错误和焦点丢失，未通过。旧全局兼容位读取类8→6，下一步AppOpsPolicy等剩余服务；通知栏完整视觉验收、客体Keystore等仍缺。未改loader/Zygote JNI/宿主APK，手机仅自家/data、不用su。以下为历史记录。

**2027-01-01 最新：公开 LockSettingsService 全族 28 类已替换并真机通过。** [实现与验证](../docs/2027-01-01-m5-public-locksettings.md)。314 方法中304原样，10处接明确的无凭据 user0 配置；不提供客体 GateKeeper/Keystore。9项普通应用越权调用与9项系统侧无后端操作均被拒绝，凭据类型和SP handle保持空值。45秒、68帧/2747命令、118路径及原有全部检查通过；可见HTTPS正文通过，SystemUI单次、21PID退出零残留。旧全局兼容位直接读取类9→8，下一步通知/Zen/AppOps等剩余服务。未改loader、Zygote JNI或宿主APK，手机仅自家/data、不用su。以下为历史记录。

**2026-12-31 最新：公开 UserController 全族 32 类已替换并真机通过。** [实现与验证](../docs/2026-12-31-m5-public-usercontroller.md)。257 方法中 256 原样，仅适配慢启动诊断；删除旧提前解锁/延迟广播状态机和临时 Manager 诊断接口。普通应用域 45 秒、59 帧/2476 命令、118 路径摘要；LOCKED_BOOT_COMPLETED、解锁状态、BOOT_COMPLETED 与独立 DE/CE 文件读写通过，原进程/socket及服务回归保留。可见 HTTPS 正文实看通过，SystemUI 单次、21 PID 退出零残留。下一步 LockSettings/密钥后端；全局兼容位仍被 9 个其他类读取，未提供客体加密、额外用户或 Linux UID 隔离。手机仅自家 /data，不用 su；以下为历史记录。

**2026-12-31 最新：公开 SystemServer 与 SystemServiceManager 共 15 类已替换。** [启动适配、边界与真机结果](../docs/2026-12-31-m5-public-systemserver.md)。SystemServer 47 个方法保留签名，43 个原样、4 个接自研启动策略；管理器 44 个公开方法原样保留，另加自研诊断适配。真机普通应用域 35 秒、57 帧/2574 命令、117 路径摘要，HOME/开机完成及既有业务检查通过；测试断言限定到 SystemServer 后复用同轮现场复判通过。独立 HTTPS 可见浏览通过，SystemUI 单次、21 PID 退出零残留。旧全局兼容位仍供未迁移服务使用，下一步主攻 AMS/ProcessList/ActiveServices；SystemUI/资源和部分 HAL 仍依赖样本。手机仅自家 /data，不用 su；以下为历史记录。

**2026-12-31 最新：Wi-Fi 私有服务 JAR 已整体替换。** [实现、公开来源与真机结果](../docs/2026-12-31-m5-wifi.md)。旧服务 3,087 类由 3 个自研入口替代，移除 15 个私有类，网络累计 67 类。公开 159+3 项 Binder ABI；无无线硬件，不触碰宿主开关/扫描；公开 Framework 维持无特性时返回空 WifiManager。framework-wifi.jar 原本已与公开 QPR3 相同，本轮固定公开来源。真机 35 秒、58 帧/2660 命令、116 路径摘要；7 项越权拒绝、4 种异步回执、重复/限额/释放与 HTTPS 通过，SystemUI 单次、21 PID 退出零残留。下一步迁公开 SystemServer 启动策略；其余未选择服务、SystemUI 和资源仍依赖样本。手机只写自家 /data，不用 su；以下为历史记录。

**2026-12-31 最新：tethering 服务与 Connectivity 初始化器已自研替换。** [实现、边界与真机检查](../docs/2026-12-31-m5-tethering.md)。删除旧共享类，网络部分累计删除 52 个样本专用类；公开 QPR3 AIDL 接自研能力服务，明确报告无热点后端。真机 35 秒、59 帧、113 路径摘要；10 项越权异步回调、空初始状态、重复注册/限额/释放及 HTTPS 通过，21 PID 退出零残留。下一步 Wi-Fi 与剩余 SystemServer 主类/启动策略。手机只写自家 /data，不用 su；以下为历史记录。

**2026-12-31 最新：默认网络状态与回调已切换自研。** [Connectivity 实现与真机检查](../docs/2026-12-31-m5-connectivity.md)。只读宿主 APK 实际默认网络，经独立快照格式接公开 AIDL；默认/LISTEN 回调、请求超时、权限拒绝、心跳过期 lost/恢复、桌面和 HTTPS 通过。删除旧 Connectivity/验证器 23 类，网络替换累计 46 类。统计、tethering、Wi-Fi、SystemServer 主类及其他启动裁剪仍未替换。手机只写自家 /data，不用 su。以下为历史记录。

**2026-12-31 最新：netpolicy 也已切换自研。** [网络策略接口、边界与真机检查](../docs/2026-12-31-m5-network-policy.md)。新 Binder 覆盖 26 个事务入口，公开基类接自研 9 方法内部适配；删除旧策略三类，连同网络管理/VPN/控制累计实际删除 23 类。桌面、SystemUI、应用状态查询、越权拒绝与 HTTPS 通过，20 PID 退出零残留；未提供 netd/配额/网络阻断后端，控制请求明确失败。SystemServer 主类及启动裁剪、Connectivity、统计和 Wi-Fi 仍来自样本。手机只写自家 `/data`；以下为历史记录。

**2026-12-31 最新：services.jar 的 68 个存储类已切换公开 QPR3 实现。** [自研目录后端、来源与真机回归](../docs/2026-12-31-m5-public-storage.md)。旧同名类实际删除，保留公开权限检查，5 个方法接容器适配；不提供 vold、挂载、加密或检查点。HOME/SystemUI、四类存储越权拒绝、HTTPS 和中文输入通过。其余服务类、定制网络、SystemUI 和资源仍依赖样本；下一主攻启动裁剪与网络适配。以下为历史记录。

**2026-12-31 最新：默认 framework.jar 已切换公开 QPR3 GSI 组件。** [来源、适配与真机检查](../docs/2026-12-31-m5-public-framework.md) · [AOSP InputReader 与自研 VirtualHub](../docs/2026-12-31-m5-inputreader.md) · [SDK 系统服务 JNI](../docs/2026-12-31-m5-platform-services.md)。标准 ViewRoot 所需 UI 音效查询由自研端点明确报告不可用，不提供音频播放。下一步处理 services.jar 启动、存储与网络适配；SystemUI、资源、其他 JAR 和部分 HAL 仍依赖样本。只写自家 `/data`，不改 loader，不编完整镜像。以下为历史记录。

**2026-12-31：默认桌面已换掉定制 Bionic、网络客户端、HWUI 和 Vulkan loader。** [Google API 33 组件来源、真机结果与复跑](../docs/2026-12-31-m5-sdk33-runtime.md)。真机 HOME、HTTPS、显式旧后端和回退后默认重启通过，12 个路径实测校验。旧 DNS 回退会恢复旧 Bionic。下一步处理 Android 13 QPR3 的 libandroid_runtime 与相机 JNI 版本差异；Framework、ART 和部分 HAL 仍来自兼容镜像。只写自家 /data，不改 loader，不编完整镜像。

**2026-12-31：默认系统包两份 Binder、两份 HIDL 均已替换。** [平台 Binder 单组件构建与真机验收](../docs/2026-12-31-m5-platform-binder.md)。平台权限代码来自 AOSP 13，传输走用户态 broker。普通应用域两轮 HOME、HTTPS 和显式回退通过；演示包仍保留旧库。下一步分离定制 Bionic 依赖，Framework/ART 和部分 HAL 仍来自兼容镜像。只写自家 /data，不改 loader，不编 AOSP 镜像。

**2026-12-31：系统 ZIP 已移除镜像 hwservicemanager。** [自研 HIDL 目录、验收和复跑](../docs/2026-12-31-m5-hwregistry.md)。默认和回退传输都使用新目录。真机通过发布者 PID 拒绝、继承查询、通知回调、HOME、HTTPS、错误页和回退。修复离屏 SystemUI 重启，以前仅凭开机广播不能证明它稳定。下一步核对上层 libhidlbase / libbinder 的公开替代与 ABI；定制 Bionic、Framework/ART 等仍依赖镜像。绝不自编 AOSP 镜像，手机只写自家 /data。

**2026-12-30：系统桌面默认已切换公开源码 Binder/HIDL 传输和自研 DNS。** 自研 Registry 启动 MIT broker，原 bcs/bis 和 twoyi_hal 监听在新模式关闭；nativeBinder / nativeDns 分别传 false 回退。最终包通过真机 HOME、BOOT_COMPLETED、权限、浏览器 HTTPS/失败域名及旧后端回退，三轮浏览器退出零残留。已修复 Toast 需要第25个窗口槽导致的 SystemUI 崩溃；之前级联故障中一次 Binder -14 未独立定位。普通应用域，仅自家 /data，无 su、宿主分区或 loader 修改。上层 libbinder/libhidlbase、定制 Bionic、Framework/ART 仍依赖兼容镜像。绝不自编 AOSP 镜像，逐项稳定后再选可追溯预制 lite 镜像。[本轮结果和复跑](../docs/2026-12-30-m5-public-binder.md) · [独立 DNS 首轮](../docs/2026-12-30-m5-independent-resolver.md) · [桌面检查点](../docs/2026-12-30-m5-full-desktop.md)。下方是历史状态。

**2026-12-30 当前主线：浏览器中文输入已通，下一轮补全系统桌面。** 手机现用中文键盘经自研InputConnection/标准客体IME进入原版WebMonkey/WebView109；最终19项检查、26条DOM事件通过，含组合输入、emoji删除、选区、旧焦点拒绝、4500字符和跨4096周边快照选区。HWC84帧/主codec50帧，19客体PID全回收。此前真实HTTP/HTTPS和基本HOME/应用启动返回已通。**下一步集中SystemServer HWUI、SystemUI、导航/通知/最近任务及启动稳定性；网络状态、下载与媒体仍缺。** 密码路径未专测、富文本等未覆盖。手机只写自家/data，不用su、不改loader/假根，无需Debian。Framework/ART/定制libc/socket Binder仍依赖兼容镜像，共享LinuxUID。见[输入实现、验收与复跑](../docs/2026-12-30-m5-browser-input.md)、[外网结果](../docs/2026-12-30-m5-browser-network.md)及[基本桌面](../docs/2026-12-29-m5-system-desktop.md)。以下默认静态探针和历史阶段各有自己的范围。

默认 APK 在手机普通应用域中，用自研 loader 启动静态 Bionic guest。它不含两仪镜像动态库，不需要私有图形服务、虚拟 Binder 或电脑中继。宿主在 fork 后分配 4 个 AHardwareBuffer，通过 SCM_RIGHTS 借给自研 gralloc。guest 提供两套着色器、顶点、uniform 和绘制命令，宿主 Adreno 直接画到 480×800 底层和 256×128 上层各自的双缓冲。启动时检查线性布局，逐帧渲染无需 CPU 填图或读回。

`glFlush` 结束一层的命令并导出 native fence。guest 用 `setLayerBuffer → validateDisplay → presentDisplay` 交给自研 HWC2，宿主验证原始 backing 和各层 acquire fence 后用同一笔 SurfaceControl 事务上屏。上层可以独立保持、更新或移除。测试只走不透明、原尺寸、无变换的全屏底层和可选上层，不调用 `setClientTarget`；其他布局仍可协商 CLIENT。

2026-12-26，marble / Android 13 / Adreno 725，默认静态 APK [真机输出](evidence/2026-12-26-marble-guest-fbo.txt)：宿主与 guest 均在 `untrusted_app`，180 帧 DEVICE、260 次 GLES 绘制、260 次原生 fence 提交，屏幕第 42、60、179 帧通过，guest 正常退出。静态版和可选的动态兼容版均通过电脑 Mesa 对 180 张底图、80 张上层的逐像素校验和双 fence 顺序检查。此前[仅上层 GLES 版](evidence/2026-12-26-marble-direct-gles.txt)已由双层版替代。

手机本地模式与下文的 SurfaceFlinger 兼容测试共用 `guest/render_driver.c` 的 GLES 编码和 `jni/render_executor.c` 的执行器。本地 guest 用 gralloc 句柄指定槽位并发回对应的 FD，自行创建纹理和 FBO。宿主先核对 FD 的设备号、inode 和缓冲布局，再把同一块 AHB 作为 EGLImage 导入纹理。绘制前和封存时都要检查实际 FBO、颜色附件和完整性。两条路径共用 AHB 导入和附件检查；默认静态版使用直接调用 HAL 的测试生产者。下方 `localsf` 兼容版在手机内运行真实 guest SurfaceFlinger。

此前矩形命令版的 `verify_display.py` 真机结果：

| APK | HWC2 全屏 DEVICE | 上层 GPU acquire | 屏幕校验帧号 | 底层 / 上层 release 等待 |
|---|---:|---:|---|---:|
| `./build.sh` 静态 | 180/180 | 80 | 45、64、179 | 178 / 78 |
| `./build.sh guest13` 动态加载两份 HAL | 180/180 | 80 | 44、64、179 | 178 / 78 |

两版均在第 160 帧移除上层，等待 180 个 present fence，guest 正常退出。
`direct` 统计 HWC2 选择 DEVICE 的帧数，不代表手机物理显示控制器的硬件叠加层分配。

[GPU 实测与限制](../docs/android-container/2026-12-26-m5-gpu-acquire.md) · [真机报告](evidence/2026-12-26-marble-gpu-acquire.txt) · [双层 CPU 基线](../docs/android-container/2026-12-26-m5-dual-layer.md)。

## 真机本地 Android 13 SurfaceFlinger（兼容镜像）

[浏览器当前里程碑](../docs/2026-12-30-m5-browser.md) · [真实系统桌面里程碑](../docs/2026-12-29-m5-system-desktop.md) · [此前标准 Activity 阶段](../docs/2026-12-26-m5-standard-activity.md)。手机主线只安装 `io.androidcontainer.localsf`。本页其他 APK 为历史验证工具。

**2026-12-30 图片阶段检查点（后续以顶部浏览器记录为准）**：原版 Material Files 1.7.5 已在真实系统/HWUI路径显示30张硬件缩略图；后续补通客体真实AppOps权限页、系统“打开方式”和原版图片查看器，显示1536×1024、4096×3072图片并返回/切页。4K真实AHB为48MiB，尺寸上限每边4096，64MiB登记预算保留，峰值58,490,880B。4K双击放大未确认。授权跨完整宿主更新和客体冷启保留，越权读写被拒绝；Zygote受限支持system:ui并固定原SystemServer PID+starttime作为fork请求者。最终HWC297帧、55输入全部accepted、15客体PID全部回收。前轮后台恢复、书签保留与Fossify/窗口/codec回归仍见历史结果；阶段550偶发未定位，MediaProvider仍缺失。详见[本轮结果、源码参考和待验边界](../docs/2026-12-30-m5-scene-persistence.md)。

普通系统会话保留 `files/b` 下的客体 data/storage，同字节 APK 复用 PMS 安装；自动回归与无界面仪器使用独立、每次清理的 `files/b-test`。硬件位图独立于窗口 AHB 槽，受格式、尺寸和 64MiB 登记 backing 预算约束；图形桥不依赖两仪私有图形服务，Framework/ART/socket Binder 仍来自兼容镜像。以下 12-29 记录保留当时统计，当前状态以本段及上述场景文档为准。

### Android 13 真实系统桌面与输入（2026-12-29）

**当前已通过：真实 PackageInstaller 安装原版 Fossify → HOME 打开 → 菜单与设置 → `7 + 8 = 15` → BACK 返回 HOME → 退出回收全部 14 个客体进程。** 原 APK 与安装后的 base.apk SHA256 一致，原应用 SQLite 保存 `7+8 → 15`。真实 PMS/AMS/Zygote/WMS 管理启动和返回栈，InputManager/InputDispatcher 处理触摸与 BACK；应用使用软件 Canvas，SF 经宿主 GPU 实际上屏，通用应用 HWUI 尚未完成。手机 SELinux Enforcing、普通 untrusted_app / Linux UID10227，应用无 su。见[Fossify 真机记录与边界](evidence/2026-12-29-marble-system-fossify.txt)、[此前自研计算器记录](evidence/2026-12-29-marble-system-desktop.txt)和[交互复跑脚本](tests/local_sf/system_ui.py)。

宿主私有 `files/apps/*.apk` 在每次系统启动时经真实 PackageInstaller 导入客体；系统 ZIP 存在时，宿主应用列表按钮也使用此系统路径并自动打开所选应用。没有改写目标 APK、manifest 或 framework/JAR。父 Zygote 在应用 specialization 前关闭 ThreadedRenderer，使子进程继承软件 Canvas。系统工作树仍每次重建，应用库保留，但系统模式下的应用数据尚不跨冷启动保留。原版 Fossify 回归：`python3 -u tests/local_sf/system_ui.py 192.168.31.124:5555 --staged --fossify`，需要本机 `out/local/fossify.apk`，固定 SHA 见证据文件。

**后续 HWUI 已打通同一原版 Fossify 场景**：公开 gfxstream GL2Encoder/client state/shared group 与自研 EGL/window/AHB 桥接后，真实 HWUI 主界面、菜单、设置、`7+8=15`、BACK 和退出回收通过。应用 codec 完成 188 帧 / 20,952 个 GLES 包，SF/HWC 呈现 282 帧，19 条输入全部 accepted，14 个客体 PID 全部回收。窗口方向正确，全屏像素仍逐一校验。见 [HWUI 里程碑](../docs/2026-12-29-m5-hwui.md)、[真机记录](evidence/2026-12-29-marble-hwui.txt)和 [codec 构建](codec/README.md)。

HWUI 可在首页勾选“硬件加速（试用）”，默认仍为软件 Canvas；开发参数 `--ez hwui true` 可覆盖选择。完整复跑为 `python3 tests/local_sf/system_ui.py 192.168.31.124:5555 --staged --fossify --hwui`，使用独立 `b-test`。应用侧当前开放 ES2 + 宿主确认的 RGB8/RGBA8，12-30 新增受限登记 RGBA/RGBX 位图 EGLImage 与同步 KHR fence；SystemServer HWUI、ES3 和异步 native fence 尚未支持，不依赖两仪私有图形服务。

这条入口沿用同一个宿主 APK。自研 Bootstrap 启动原镜像 SystemServer，自研 container-zygote 以真正的 ART Zygote 模式接入原版 ZygoteServer 命令循环；客体 SF、三个图形 HAL、两个服务管理器和独立 Binder 客户端同跑，共九个直接子进程，应用由客体 Zygote 继续派生。入口使用 `files/b` 和单独的 `local-system.zip`，12-30 起刷新 runtime 并保留客体 data/storage；原图形专用应用列表使用 `files/r`。投放系统 ZIP 后，从宿主首页点“启动 Android 桌面”；可见模式没有固定运行期限，通过“退出容器”结束。无界面仪器入口仍保留作有界观察，两种入口使用前均应先退出原会话。

输入桥等待客体启动完成并同步 WMS 输入窗口，宿主同时确认实际呈现后才移除启动遮罩。当前关闭客体任务快照与转场特效：Android 13 的边缘扩展转场调用 SystemServer 的 `lockHardwareCanvas`，尚缺独立 HWUI 通道。框架、JAR 和目标 APK 没有为此改写；基本启动、窗口、输入和返回继续经过真实系统服务。可见会话仅持有客体亮屏锁与宿主 Activity 亮屏标志，不修改手机设置。宿主对 READ_PIXELS 的拒绝保留，最终交互无需读回构图。

以下保留本日此前的系统服务和离屏 HOME 检查点，当前可见交互进展以上述最新记录为准。

**已证：客体 Zygote → PermissionController → 权限与角色持久化已打通。** marble / Android 13 真机 Linux UID 10227、untrusted_app 域内，最新一轮客体 Zygote PID 26894 真正 fork 出 PermissionController PID 27082，父子关系与 SELinux 域均在运行时核对，客体应用 UID 为 10007。原版 PermissionControllerServiceImpl 执行权限升级与用户敏感权限更新，阶段 550、600 分别在 4345ms、81ms 后返回。客体私有目录中的 runtime-permissions.xml 为版本 9，包含 PermissionController 的授权；roles.xml 已将 android.app.role.SYSTEM_SHELL 授予客体 com.android.shell。[真机记录、持久化摘要与失败边界](evidence/2026-12-29-marble-permissioncontroller.txt)。

同轮 PMS 扫描 12 个系统包，startBootstrapServices、startCoreServices、WMS 初始化及阶段 500、520 返回。独立客户端实际查询默认显示 0、android 包 UID 1000、虚拟电量 100 和 WMS 初始尺寸 480×800；sensorservice 与 activity 响应远端 ping。自研 IHealth 与空设备 Sensors 1.0 保留，AlarmManager 使用原框架的 Handler 降级。

**本日后续已证：LocationManager 空指针已解除，60 秒完整服务观察通过。** 切片启用镜像现有的 ro.twoyi.hal.gps 服务开关，并补入原版 FusedLocation.apk，按原顺序启动真实 LocationManager、CountryDetector、Twilight 与时区检测服务。这个开关控制服务启动，不代表实现 GNSS HAL。切片不提供 GNSS，因此只从生成的 VINTF 清单移除其声明，避免原生探测因虚报服务而无限等待；源镜像不改。独立 Binder 客户端实查 passive、fused 两个 provider，gps=0，用户 0 的定位设置 enabled=1；时区服务响应。阶段 550/600 分别在 4345ms、81ms 返回，PermissionController 的八项判定全部通过。60 秒内无致命异常或系统 ANR，脚本 exit 0，结束后本轮十个客体 PID 全部回收。[本轮真机记录](evidence/2026-12-29-marble-location-bootstrap.txt)。

**本日此前已证：真实系统启动自研 HOME，完成离屏绘制和启动完成广播。** 普通 untrusted_app 域内，客体 Zygote PID 6172 派生 HOME PID 6460、guest UID10005；真实 PMS/AMS/WMS 驱动其创建、恢复和 480×800 首次绘制。PMS 扫描 14 包，HOME 查询到一个可启动应用。60 秒内 SF 经宿主 GPU 完成 19 个离屏 present（哈希 df14525d252bda2a）；阶段 1000 在 57ms 后返回，框架报告 TotalBootTime=41251ms，HOME 收到真实 BOOT_COMPLETED。权限、角色、定位检查保留，无 FATAL/应用 ANR，本轮 13 个客体 PID 已全部回收。[真机记录与边界](evidence/2026-12-29-marble-system-home.txt)。

HOME 是自研 io.androidcontainer.home，使用标准 MAIN/HOME/DEFAULT 入口与真实客体 PMS 应用列表，不使用镜像的 TwoyiLauncher。系统切片含该 HOME 和自研计算器，两者显式软件绘制；SF RenderEngine 沿用宿主 GPU 合成。首次真机运行发现 SettingsProvider 被误判死亡：AMS 比较 ProcessRecord 的 guest UID1000 与 Process.getUidForPid 读到的 Linux UID10227，导致 HOME 创建窗口前超时崩溃。修复在客体 Process.readProcLines 调用原平台解析器后，仅对精确 /proc/PID/status 的 Uid: 查询应用现有 PID+starttime 身份表，且要求原值匹配宿主应用 Linux UID。其他值、进程状态、未知/失效 PID 及错误均保留；/proc 文件内容、内核身份和框架权限检查不变。Bootstrap 另断言自身 getUidForPid=1000。修复后第二轮通过，系统包 601 文件 / 152133915 字节。

**此前离屏 HOME 检查点的边界（已被上方 Fossify/HWUI 结果推进）：当时尚未验收原版第三方 APK。** 自研 HOME 与计算器显式软件绘制，SystemServer/应用端通用 HWUI、SystemUI、任务快照和转场特效未完成。KeyChain/contacts/downloads/libicing/keystore-authorization 未齐；com.android.shell 因当前 Zygote 的 uid>=10000 限制未启动。系统模式数据每次重建，暂未跨冷启动保留；旧图形专用模式的数据保留不变。下一主线是在相同真实系统路径运行原版第三方 APK。

libcontainer_server.so 只进入客体 SystemServer / Zygote ART，适配 Java 本地身份与真实 fork 后的应用身份；内核 UID 和宿主 JVM 不变。身份表以 PID 与 /proc/PID/stat 的启动时间绑定，避免复用 PID 继承身份。自研 registry 在私有 socket Binder 的接收端，先以 SO_PEERCRED 校验真实 PID/UID，再把已登记客体 UID 写入传输头，保留原框架权限检查。oneway 的 sender_pid=0 仍保持原语义，权限判断使用已认证的 sender_euid，不能把 PID 0 当作系统。图形专用模式没有身份表时保持原凭据。共享宿主 UID 的客体进程仍不构成独立 Linux 安全隔离。

Bootstrap 参照 AOSP 预建六个模块 ClassLoader，Zygote 复用原镜像的命令解析、ActivityThread 与 fork 后 ART 钩子；自研部分负责应用域可用的派生和凭据传递。原 framework/services JAR 与镜像 Binder 二进制均未修改，仍依赖兼容镜像，不宣称已替换其定制 socket Binder。

切片包含原镜像 `ModuleMetadata.apk` 及 `system/etc/permissions` 声明的 Java 共享库，避免 target-28 元数据包因缺少 `android.test.base` 被 PMS 拒绝。镜像最小模式省略 MediaSessionService，因此在**客体自己的** `data/system/users/0/settings_config.xml` 预置 `activity_manager/bg_media_session_monitor_enabled=false`，通过标准 DeviceConfig 关闭其可选后台监控；这解除阶段 550 的媒体会话空指针异常。没有修改宿主设置，也没有跳过权限初始化。

图形和目录服务由本项目实现；仍依赖兼容镜像的 Framework 和 socket Binder。私有 `IInstalld` 仅接受本轮 SystemServer 的调用，创建用户 0 的应用目录、缓存并返回真实 inode；没有独立 Linux 应用 UID、迁移、配额或 dexopt。`properties.c` 只更新切片内的共享属性区，不向宿主 init 转发控制命令。

在 `gfxprobe/` 按下节生成 `container.apk` 后：

```sh
python3 tests/local_sf/pack.py --system
# 可见桌面、真实输入、计算、BACK、退出与全部客体进程回收
python3 tests/local_sf/system_ui.py "$serial" --install
# 手机只做完整安装（--no-incremental -r）；已安装当前宿主时省略 --install
python3 tests/local_sf/system.py "$serial" --install --location --seconds 60
# HOME/离屏帧/阶段1000/真实 BOOT_COMPLETED 检查，使用本轮重新构建的宿主
python3 tests/local_sf/system.py "$serial" --install --home --seconds 60
# 离屏真实 WebView：本地 JS/中文、HTTPS DOM、启动期 RELRO 与真实 HOME DNS 送达
python3 tests/local_sf/system.py "$serial" --webview --window --seconds 60
# 凭据边界的本机回归（无需手机）
c++ -std=c++17 -Wall -Wextra -Werror tests/local_sf/binder_identity_test.cpp -o out/binder-identity-test
out/binder-identity-test
```

手机脚本用 run-as 传入切片并读取日志；--staged 可复用已传入的切片。system_ui.py 通过可见 Activity 运行完整交互；以下 system.py 通过 am instrument 进入普通应用域，执行有界无界面观察。--window 要求 WMS 初始化返回、空 Sensors 调用与实际显示尺寸查询。--permission 另核对 PermissionController 的真实父进程和应用域、AMS 启动记录、550/600 返回，以及两份 XML 的真实权限/角色结果，并在完整观察检查之前单独输出里程碑。--location 包含上述权限链检查，另要求 LocationManager 初始化、真实 passive/fused provider 查询和时区服务响应。--home 还要求真实 HOME 派生、创建/恢复/绘制、SF 输出、阶段1000与真实启动完成广播；PermissionController 的 guest UID 从本轮请求读取，避免系统包增加后误判。最新 60 秒真机检查已通过；收紧后的阶段1000/广播判据已用同轮原始日志回放，并验证删除任一标记会被拒绝，未为日志解析另跑手机。完整存活窗口和无致命异常的要求没有降低。

--webview 隐含 --home（及 location/permission），至少观察60秒。仅测试标记触发，等待真实解锁与BOOT_COMPLETED后单次创建WebView；要求本地及HTTPS DOM、公开RELRO creator/preload顺序、实际HOME PID收到DNS回复，拒绝HOME重复派生。长测保持客体窗口唤醒，不改宿主设置；通过不代表空闲熄屏或启动并发已稳定，详见最新记录。

--seconds 接受 30..180，默认 60；仪器只在这次有界测试持有带超时的 PARTIAL_WAKE_LOCK，结束后释放且不点亮屏幕。观察窗口按 CLOCK_BOOTTIME 计算以包含休眠，结束前核验子进程仍在，并验证记录的实际期限参数；只看到 deadline reached 不算通过。

### 默认系统的完整构建

在 `gfxprobe/` 运行，不需要两仪样本目录，也不需要 Debian：

```sh
python3 -B tests/local_sf/build_system.py
# 已构建原生组件、宿主和客体应用，只需更新系统内容时：
python3 -B tests/local_sf/build_system.py --pack-only
```

默认串行执行原生组件、宿主/客体应用、系统打包，输出到独立的
`out/system-build/`：`container.apk`、`system.zip` 和记录摘要/阶段耗时的
`build.json`。系统保留已验收的公开核心 boot image；不编译完整 AOSP 镜像。
命令只构建本机文件，不连接、上传或安装手机，不覆盖已记录的真机好包。
首次仍需准备 NDK/SDK、Java/smali、公开来源缓存与 codec 源码等依赖，
并非无需工具链的空环境一键构建。

五组 Java 服务与 Bootstrap 按源码、实际输入 JAR、Java/smali/D8 工具内容和
输出摘要复用；内容改变、输出损坏或缺失时重建。强制重建用
`--rebuild-java`，直接调用 `pack.py` 时可用 `AC_JAVA_REBUILD=1`。
`--pack-only` 复用已有的原生组件和客体 APK；修改这些源码后应运行完整命令。
原生构建和最终 ZIP 压缩仍会执行，不宣称整条流水线已完全增量。

### 默认系统的公开原生构建

在 `gfxprobe/` 运行，不需要两仪样本目录：

```sh
bash tests/build_hidl.sh
bash tests/build_public_hals.sh
# 单独重编其中一个组件（先准备好 NDK、VNDK 头和 Binder 传输）：
python3 binder/build_platform.py
python3 tests/local_sf/build_reader.py
```

固定公开链接输入及摘要位于 `out/public-native/inputs.json`。首次缺缓存时会下载
已固定摘要的公开归档，不编译完整 AOSP 镜像。平台与 VNDK Binder 分开选择，
旧 root 参数仅为命令兼容保留且明确忽略。[本轮构建与逐字节验证](../docs/2027-01-02-m5-public-native-build.md)。
下方非 system 演示仍使用旧样本模式，不是默认系统的构建前提。

### 手机主入口：一个 APK 与应用列表

在 `gfxprobe/` 执行下列命令。`--bundle` 将本机已有的兼容切片、启动器和示例 APK 放进 `out/local/container.apk`。只供本机开发验证，镜像和 APK 不入 Git。

```sh
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh
python3 tests/local_sf/pack.py "$root" --activity
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/activity.py "$serial" --bundled --verify
```

打开「安卓容器 · 本机合成」，首次点「计算器 · 导入并打开示例」，或点「导入 APK」从系统文件选择器选取可信单 APK（最大 512 MiB），再点击应用列表中的包名。导入文件存放在宿主私有 `files/apps`，不向手机安装目标。导入时检查包信息、签名和 Activity，同包异签不覆盖；能否解析启动页、运行依赖仍取决于客体。应用和宿主共用 UID，目录分开不构成安全隔离。真机验证了示例从首页导入、启动和返回列表；原版 [Fossify Calculator 1.4.0](evidence/2026-12-26-marble-fossify.txt) 在开发模式通过启动页、[弹出菜单和设置页](evidence/2026-12-28-marble-fossify-settings.webp)、返回原实例、[计算](evidence/2026-12-26-marble-fossify.png)和退出。系统选择器读取外部 APK 尚未验收。

客体 `ApplicationInfo.dataDir` 指向 `/data/user/0/<签名摘要>/<包名>`。重建客体运行文件时保留整个 `data/user`。卸载宿主或清除宿主数据会移除它。`--bundled --verify` 还会强制冷启动，检查零触摸恢复 `7 + 8 = 15` 的稳定画面。[真机记录](evidence/2026-12-26-marble-container-restart.txt)。

### 开发模式：分开部署运行包与目标 APK

[真机记录](evidence/2026-12-26-marble-local-activity.txt) · [客体启动器](tests/local_sf/activity/Launcher.java) · [标准计算器 APK](tests/local_sf/calculator/CalculatorActivity.java)。在 `gfxprobe/` 运行：

```sh
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh
python3 tests/local_sf/pack.py "$root" --activity
python3 tests/local_sf/activity.py "$serial" --verify
# 之后从桌面打开「安卓容器 · 本机合成」，或替换为自己的可信单 APK：
python3 tests/local_sf/activity.py "$serial" --reuse-runtime --apk ./example.apk
# 更新本地启动器，换回默认计算器并启动：
python3 tests/local_sf/activity.py "$serial" --reuse-runtime
```

`--verify` 输入 `7 +`，点「计算器」标题进入 B，叠加五层不透明全屏 Dialog，每层点击变色，逐层 BACK 后再开关三次，返回同一个 A 后输入 `8 =`。检查切页前后的画面、最终结果、空闲停帧、返回销毁和子进程回收。哈希绑定此样本、资源与字体。运行包和两个独立签名 APK 留在宿主应用私有目录，桌面启动无需电脑。开发模式下 `--reuse-runtime` 保留宿主和镜像，每次仍更新启动器和目标 APK。打包模式下它保留已安装的完整 APK。原版 Fossify 回归可用 `--reuse-runtime --verify-fossify --apk ./fossify.apk`。`apksigner verify` 只验证签名完整性；目标与宿主共享 UID，限可信程序。冷启动保留按签名和包名划分的应用数据。

客体 `app_process64` 的 CLASSPATH 只含 `/data/runner.apk`。`PackageParser` 从 `/data/target.apk` 找到导出的 MAIN/LAUNCHER，`LoadedApk`、`Application`、`ActivityThread.performLaunchActivity`、`handleStartActivity` 和 `performResumeActivity` 运行在客体 ART。窗口通过 `WindowlessWindowManager`、`ViewRootImpl` 和 `Looper` 自行布局并软件绘制，客体 SF 经自研图形桥在 Adreno 上合成。输入线程独立接收单指事件，主线程分发到 `Activity.dispatchTouchEvent`，无须每次触摸恰好对应一帧。客体在同一窗口内切换全屏 Activity，保留停止页面的视图与实例。客体关闭最后一个页面或宿主明确结束会话时，宿主收到销毁确认后回收客体。

**会话与显示分离（2026-12-28）**：[GuestSession](tests/local_sf/GuestSession.java) 持有单个运行会话，Activity 提供可替换的显示与触摸入口。借鉴 Oronix `11a2339` 的窗口归属与代次思路，仍用自研 HWC/GLES 通道。切到 Home 后清除旧输入、取消未结束手势；渲染线程串行移除旧图层并等待释放，继续处理客体请求。离屏帧只记 `offscreen ... latch=0`，不计作上屏。重接时校验最新完整 AHB，在新 SurfaceControl 上恢复，客体帧号不变。配置变化通过 Android 的非配置实例保留会话；宿主被系统回收后仍需冷启动。没有常驻服务或多实例支持。

`--verify` 与 `--verify-fossify` 的 HOME 检查需要电脑安装 Pillow。脚本切后台至少 5.5 秒，再通过 `am start --activity-single-top` 恢复原 MainActivity，比对 8 个 PID 和实际客体区域 RGB。marble 普通应用域：打包版五层 Dialog 静态恢复通过；另一次长按安排延迟变色，断开时已有 354 帧，离屏帧 354 的哈希为 `3d3f2ced7a67c34d`，接回后和前台变色的截图逐像素一致。合计 462 帧、52 个输入，返回、回收和冷启动恢复通过。原版 Fossify 字体框在 122 帧时断开、重接，继续操作至 285 帧、33 个输入后退出。另从桌面入口恢复任务的测试遇熄屏，未验收该入口和锁屏恢复。

2026-12-28，marble / Android 13，`--verify-fossify` 在 `untrusted_app` 域验证：三点菜单 → BACK 仅关闭菜单 → 重开 → Settings → BACK 恢复原 MainActivity → `7 + 8 = 15` → 根 BACK。该次运行 135 帧、17 个输入事件，销毁确认后 7 个客体进程退出。回归检查了菜单、设置页、恢复页和计算结果的实际输出哈希；依赖该版本默认主题、语言和设置。更新图形库后先重新打包并更新开发模式切片，再用 `--reuse-runtime`。打包版内置双页示例另测通过了冷启动恢复。

[客体子窗口](tests/local_sf/activity/LocalWindows.java) 使用 Android 13 WindowLayout 和独立 BLAST 图层。ViewRoot 使用软件 Canvas，客体 SurfaceFlinger 通过宿主 GLES 合成。普通 Dialog 校验前台 Activity token，按窗口归属分发输入。首次绘制时同时提交对话框和 `FLAG_DIM_BEHIND` 遮罩。剪贴板限当前客体进程，输入法跟踪关闭。应用端 HWUI 尚未覆盖。

全屏软件窗口支持 RGBA 和不透明 RGBX。宿主最多同时借出 8 块输入 AHB，独立于两个输出槽。[窗口句柄](guest/window_handle.h)的第二个 FD 是管道写端；HIDL、BLAST 和 EGL 均保留它。下次分配时，[宿主](tests/local_sf/launch.c)只回收所有写端已关闭且本帧不再使用的槽，给新缓冲重新登记 dma-buf 身份。这个寿命管理思路参考了本地 `wayondroid-99f64b19` 的 `rootless/gralloc_gpu.c`，不需要它的图形服务或库。槽满时额外的全屏软件缓冲和非整屏弹窗一样使用封住尺寸的 memfd，经一次复制上传临时 AHB。协议变更后宿主和客体图形库必须一起更新。

单个直采窗口逐帧比对像素，RGBX 的 X 字节按不透明处理。多层合成或共享内存帧校验采样来源和实际输出，允许全屏窗口完全遮住下层。客体 SF 复用旧合成结果时，[显示端](tests/phone/direct.c)要求该输出槽已成功呈现、未重新绑定、当前不可见且像素哈希未变。所有路径均检查目标身份、栅栏和上屏时序。`--verify` 对照每层初始、点击和返回画面，检查只采样全屏共享缓冲的帧、运行中回收和重新借出。

`--verify-fossify` 还会进入 Settings → Customize appearance → App font，检查[选择框与放弃修改确认框](evidence/2026-12-28-marble-fossify-dialogs.webp)的合成画面。依次用 BACK、窗外触摸关闭选择框，再选当前字体、返回并点 Discard，逐级恢复原 Settings 和 MainActivity，算出 15 后退出。2026-12-28 全屏窗口改动后真机回归 292 帧、33 个输入事件，7 个子进程全部回收。只在自动验证期间请求宿主窗口保持亮屏。

已验证标准 Java/XML 双页计算器和原版 Fossify Calculator。此图形专用启动器使用 Android 13 内部接口和进程内服务适配，不启用上节独立开发入口的 Zygote、SystemServer 或完整 AMS/PMS/WMS，也未启用 InputFlinger。当前返回栈只支持同一 APK 内的显式启动；分包、JNI 应用库安装、输入法和后台服务尚未支持；未实现的服务请求会报错。客体仍依赖兼容镜像的 Binder 和框架，未证明任意 APK 兼容。

### 对照：客体 ART 画板

[真机记录](evidence/2026-12-26-marble-local-sketch.txt) · [客体 Java 源码](tests/local_sf/sketch/Sketch.java)。`app_process64` 在第 5 号子进程从 `CLASSPATH=/data/sketch.apk` 执行 `Sketch.main()`。宿主 APK 不含该 DEX。画板在客体内用 Android `SurfaceControl` 建窗口，`Bitmap` 保存笔迹，`Surface.lockCanvas()` 绘制，`unlockCanvasAndPost()` 交给同一客体 SurfaceFlinger。宿主只负责输入转发、缓冲与渲染桥接、呈现和校验。当前是独立签名 APK 的 Java 入口，未走包管理安装、ActivityThread 或 WMS。

```sh
# 在 gfxprobe/ 下。先构建两个 APK，再打入客体所需文件。
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh
python3 tests/local_sf/pack.py "$root" --sketch
python3 tests/local_sf/run.py "$serial" --sketch --touch
```

跑完从手机桌面打开「安卓容器 · 本机合成」即可离线画图。顶栏四色切换画笔，右上角 × 清空。交互版首帧后仅随触控提交，失去 Surface 后回收，重开是空白画板。实测系统 `input swipe` 在手机屏幕留下笔迹，`input tap` 清除；空闲停刷、返回回收通过。该输入经过宿主 Android 的 View 和私有事件通道，没有客体 InputFlinger。未测试物理手指。

自动模式独立运行 180 帧，进度条标识序号。每帧比对被采样窗口与合成输出的有效 RGBA 哈希，并验证笔迹起点、中点、终点及最后一帧留存。`files/r/data/presents.log` 保留角色 PID、帧号、输出槽、latch 时间和哈希，避免 logcat 丢行。已有对应 APK 和私有压缩包时可加 `--staged`。原生模式重新投放的压缩包不含 ART，桌面入口相应恢复为原生窗口。

打包器按 Android 13 镜像的 `bootclasspath.pb` 片段选出 31 个 JAR，补齐 ART、ICU、框架 JNI 和公开预加载库。此路径关闭 JIT，不带预编译 boot image，ART 回退到直接加载 DEX。JNI 启动线程 fork 后，仅客体 ART 子进程使用其继承的主线程栈副本，以满足 ART 主栈边界检查。仍依赖下列兼容镜像组件。

### 原生窗口对照

2026-12-26，marble 普通应用域已从[移动静态图层](evidence/2026-12-26-marble-local-sf.txt)推进到[原生窗口持续提交](evidence/2026-12-26-marble-local-window.txt)。guest `ANativeWindow` 每帧重写 480×800 RGBA 内容。实测 3 块输入缓冲（stride 768 像素），180 次导入、7,976 条渲染指令、180 帧输出逐一匹配，两个输出槽交替呈现，首末 latch 相隔 7.64 秒。7 个 guest 子进程与 APK 同属 `untrusted_app`，结束时由父进程全部回收。ADB 只安装、投放私有文件、启动和读结果，不转发图形指令。手机不需要 root，测试只写 `/data`。

[触控回传实测](evidence/2026-12-26-marble-local-touch.txt)：手机 `SurfaceView` 等比显示窗口，把单指 `MotionEvent` 映射到 480×800 坐标。每个已呈现帧最多放行一条事件，连续移动合并，只跟踪第一个手指。guest 通过私有场景通道接收动作和坐标，自行绘制触点。对照无输入的同帧输出，按下、拖动和左上角按下的图像发生变化，抬起和取消后恢复一致。该轮由应用内视图派发测试事件，未接 guest InputFlinger、WindowManager 或普通 APK 的输入队列。

在 `gfxprobe/` 下，使用下节构建环境、Android SDK 35 / build-tools 35.0.1 和已解锁的 ARM64 测试手机：

```sh
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
python3 tests/local_sf/pack.py "$root"
bash tests/local_sf/build.sh
python3 tests/local_sf/run.py "$serial" --touch
```

`--touch` 自动验证五条视图事件；去掉它可在 180 帧运行期间手动按住或拖动，窗口内会出现跟随的黄色圆点。

`pack.py` 从只读镜像和自研产物生成 `out/local-sf.zip`，不入库。`run.py` 安装独立调试包 `io.androidcontainer.localsf`，用 `run-as` 投放到 `files/`，每次启动只重建该包的 `files/r/`，完成后停止该包。角色 0–6 的 stderr 和 guest 日志在 `files/r/data/{0..6}.log`、`guest.log`。只用于这组可信的测试程序，路径翻译不是安全隔离边界。

- 启动器接收两个管理器的 ready 消息后，给后续进程换上已就绪的属性快照。`SHIM_PRIVATE_DEV` 只用于该构建：guest 的设备树、属性、日志套接字和挂载信息落在私有目录，vendor 服务按真实 guest 可执行路径选库。只有已核对设备号、inode、属主和只读模式的属性文件在 guest 内显示为 init 所有。宿主 UID、SELinux 和属性不变。
- `system/bin/servicemanager` 是自研 `sf-registry`，仅接受启动器指定的 SF 发布 `SurfaceFlinger` 和 `SurfaceFlingerAIDL`。私有 `permission` 服务只对 SF 查询本次场景 PID 的 `ACCESS_SURFACE_FLINGER` 返回允许；`INTERNAL_SYSTEM_WINDOW` 实测拒绝。仍使用镜像 `libbinder` 的 `virtual_binder_driver_main`、虚拟硬件 Binder、hwservicemanager、Allocator、Composer、ConfigStore、Mapper 与原生 SF。
- `sf-scene` 用 `SurfaceComposerClient` 创建 BufferQueue 窗口，`ANativeWindow_lock` 按行距写入带帧标记的画面，再 `unlockAndPost`。自研 gralloc 按需向宿主借用最多四块线性 AHB；仅在逐行验证唯一 dma-buf 与 NDK 视图一致后才交付 FD。guest CPU 映射读写使用 DMA_BUF 同步。SF 的 GLES RenderEngine 经自研驱动发送句柄与 FD，宿主核对设备号、inode 和布局，在 Adreno 上从同一 AHB 采样，窗口像素不经过指令通道。
- 输出槽的 memfd 仅用于标识，实际合成写入另两块 AHB。只有独立 HWC 提交通过序号、布局和 inode 检查，宿主才将已封存的同槽 AHB 交给 SurfaceControl。逐帧读回有效像素计算校验值，并等待 present 和可用的 release fence，匹配后放行下一帧。验证含 CPU 写入、读回和同步等待，不等同于整屏截图或性能基准。

两种窗口仍受下文 GLES2 子集和同步封存限制。此独立 SF 测试不启动 Zygote、SystemServer、桌面或普通 Activity。

## Android 13 图形服务联调（电脑）

在 x86_64 Linux 上使用静态 qemu-aarch64、bubblewrap、dash、Python 3.12+、curl、cc、NDK r28c。首次构建校验并缓存 VNDK 33 头和 VNDK 30 的 Composer 2.1 头；离线可用 `VNDK_ARCHIVES` 指向含 `ac-v33.tar.gz`、`ac-v30.tar.gz` 的目录。

```sh
root=~/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
python3 tests/run_hidl.py "$root" --remote
```

只读挂载兼容镜像，使用其中的虚拟 Binder、服务管理器、Allocator 2.0、Mapper 2.0 和 Composer 2.1；隔离目录只加载自研 gralloc 和 HWC。`--remote` 把 `IGraphicBufferProducer` 通过 Binder 交给独立绘制进程。该进程在 `ANativeWindow` 写入 180 帧，另一进程从 `AImageReader` 取出 BufferQueue 图像，经 FMQ 仅提交全屏 DEVICE 层，不传 client target。宿主检查两个原始文件、整帧像素、行尾填充，回传 eventfd。`--window` 在同进程生产和取帧；无参数时直接用 Mapper 写入，均走 CLIENT 回退并跑四帧。仅支持一次借出两块 480×800 RGBA 缓冲，后续重复使用缓存槽。`gralloc.offline.so` 只用 memfd，`gralloc.container.so` 要求 dma-buf 同步。此项不运行 SurfaceFlinger，不使用手机或 GPU。

### 真实 guest SurfaceFlinger 连续合成（电脑）

需要宿主 EGL、GLESv2 开发库和 Mesa llvmpipe。构建脚本还会校验并缓存 VNDK 缺少的 Android 13 FTL 头。

```sh
python3 tests/run_hidl.py "$root" --surfaceflinger --render --frames 180
```

`sf-scene` 通过 Binder 给镜像原生 SurfaceFlinger 同时提交红色背景和位于 (100,200) 的 64×64 绿色 GraphicBuffer。必须有实际缓冲被 latch，Android 13 才会从 BOOTLOADER 进入 BOOTANIMATION 并开始合成。该客户端不持有渲染、分配或 HWC 通道。自研 `libGLES_container.so` 通过私有 socket 把 GLES RenderEngine 的着色器、顶点、纹理和绘制指令交给宿主 EGL/GLES；在宿主使用 EGLImage 采样外部纹理，完成绘制后同步读回到 guest gralloc。经 FramebufferSurface、Composer 2.1 和自研 HWC2 收到每一帧，按实际出队槽校验 inode、480×800 全部像素和 stride=512 的填充。`--frames` 默认 1，最多 180。只在上一帧通过 HWC 校验后才通知客户端移动绿图，避免事务合并。两块槽的首次出队顺序不固定，电脑 Mesa 已通过 180 帧双槽校验。自研 gralloc 的离线构建另为 1×1 占位和小图层分配不参与显示池的 memfd。

这是单上下文、单输出 FBO、受限 GLES2 子集和同步 KHR fence；只支持当前场景的 RGBA 输入（至多 64×64），不提供通用 Android EGL 驱动、零拷贝或桌面。此模式无须镜像 ANGLE 或私有 gfxstream 服务。

### 真机 Adreno 执行 guest RenderEngine 命令（跨机联调）

```sh
bash tests/phone/build.sh
adb -s "$serial" install --no-incremental -r out/phone/render.apk
python3 tests/run_hidl.py "$root" --surfaceflinger --render --phone "$serial" --direct --frames 24
```

在亮屏、已解锁手机上运行。独立测试包 `io.androidcontainer.render` 无网络权限，连接本次临时 `adb reverse` 的本地套接字，退出时脚本移除映射并停止该包。

`--direct` 在手机把两块 AHB 绑定到 RenderEngine 输出纹理。GL 通道只能绘制、封存；独立 HWC 通道核对提交的 backing 后才允许同槽 AHB 经 SurfaceControl 显示，等待 present 及可用的上一帧 release fence。2026-12-26，marble 普通应用域完成 24 次双槽交替提交，1407 条命令，`lines=0 posted=1 gl=0`。逐帧对比手机 AHB 有效像素校验值和电脑端预期，并检查电脑输出 memfd 保持全零。跨机只对应槽号，不共享物理内存；输入纹理仍需传输，验证时 CPU 读 AHB，但最终画面无需传回电脑。驱动支持本场景的 `glTexImage2D` 上传（128×1 ALPHA 和 1×1 RGB，按默认四字节行对齐）。

去掉 `--direct --frames 24` 可运行首帧读回对照：marble 普通应用域 Adreno 725 实时执行 186 条命令，输入经 AHB/EGLImage 采样，800 行读回并提交 SurfaceView，GL 错误为 0，电脑端 HWC 收到的红底、绿图、填充及 backing 全通过。未预热无关 shader。手机仅执行图形命令，SurfaceFlinger、服务管理器及镜像的虚拟 Binder 仍在电脑；不需要两仪私有图形服务。

### ANGLE / Vulkan 对照入口（电脑，默认镜像失败）

在前面的 `tests/build_hidl.sh` 后执行：

```sh
python3 tests/run_hidl.py "$root" --surfaceflinger
# 替换为外部 Android ARM64 Vulkan HAL，不修改镜像：
python3 tests/run_hidl.py "$root" --surfaceflinger --vulkan-hal /path/to/vulkan.driver.so
```

该入口启动 ConfigStore 和镜像的 `/system/bin/surfaceflinger`，不挂载测试客户端。
仅当自研 HWC 发来第一笔有效的底层 `PRESENT`、原始 backing 匹配、可选 acquire
已就绪并回发完成消息后，测试才成功退出。不校验首帧内容，不启动桌面。
默认对照镜像的 `ro.hardware.egl=angle`、`debug.renderengine.backend=gles` 和
`vulkan.twoyi.so`。实测 GLES RenderEngine 已加载 ANGLE，但 Vulkan HAL 连接
`/gfxstream-vulkan` 失败，ANGLE 报缺 `VK_KHR_android_surface` 和 `VK_KHR_surface`，
`eglInitialize` 失败，测试返回非零。`--vulkan-hal` 只读挂载替换驱动到隔离目录，
需要带 Android HAL 接口的 ARM64 库；桌面 Linux ICD 不能直接使用。

## 构建与屏幕验收

在 `gfxprobe/` 下执行。默认需要 `build.sh` 中的 SDK/NDK、JDK 和 zip，不需要两仪镜像。首次构建用 curl 缓存五个固定版本、校验 SHA-256 的 Android 平台头；离线可设 `HWC_INCLUDE` 指向同版本 include 目录。
两种构建都输出 `out/hwcomposer.container.so`。默认 APK 静态链接同一实现，动态版从 APK 解出的 guest 目录加载 `gralloc.container.so` 和 `hwcomposer.container.so`。
可选 `./build.sh guest13` 使用 `../path-trap/android-probe/assets/guest13-flat` 内的镜像动态运行库做兼容测试。
应用包名 `io.androidcontainer.gfxprobe`，
保留原 Java/JNI 类名，可以和以前的 `com.twoyi.gfxprobe` 并存。

```sh
./build.sh
adb -s SERIAL install -r out/gfxprobe.apk
python3 verify_display.py -s SERIAL --crops /tmp/guest-crops
```

只在 Linux 电脑跑 APK 内的 ARM64 生产者时，先构建所需版本，再执行：

```sh
cc -O2 -std=c11 -Wall -Wextra -Werror -Iguest tests/composer_peer.c guest/frame_protocol.c jni/render_executor.c -lEGL -lGLESv2 -o out/composer-peer
timeout 25 out/composer-peer "$PWD/out/stage/assets/guest13"
```

需要 `qemu-aarch64`、Mesa llvmpipe 和 EGL/GLESv2 开发库。对端用 memfd/eventfd 检查图层更新、双 fence 顺序和 FD 生命周期，另用 Mesa 校验 180 张底图和 80 张上层的全部像素，不测手机 GPU、物理显示或 guest SurfaceFlinger。

真机命令中替换 `SERIAL`。手机亮屏、解锁，保持测试区域无遮挡。脚本需要 Python 3 + Pillow，
按 marble 的 `dumpsys SurfaceFlinger` 输出解析图层位置；只保存通过图案校验的裁剪图。
脚本启动应用，检查两进程域、两张运行中画面的双层帧号和裁剪、结束帧上层移除，然后停止该应用。
只手动看效果时，直接打开“安卓容器 · 显示”，或执行：

```sh
adb -s SERIAL shell am start -n io.androidcontainer.gfxprobe/com.twoyi.gfxprobe.MainActivity
adb -s SERIAL logcat -d -s GUESTFRAME:I
```

报告写入应用私有 `files/guest_frame_report.txt`。仅使用 APK 与 `/data`，无需 root。
`guest/frame_guest.c` 是测试生产者，`guest/client_target.c` 处理提交和回执，
`guest/frame_protocol.c` 收发 FD，`jni/linear_buffer.c` 验证布局，`jni/overlay_gpu.c` 将四个 AHB 绑定为 GPU 目标并导出 fence，`jni/guest_display.c` 提交宿主图层。`jni/gfx_probe.c` 保留早期宿主 Vulkan/EGL
能力探测，当前 Activity 不运行这套探测。以下为历次实验记录，所列旧包名和 APK 哈希仅对应当时版本。

## marble（Redmi, Android 13 / API 33）实测结论（2026-12-15）

原始日志：`evidence/2026-12-15-marble-gfx-report.txt`（268 行，logcat `GFXPROBE` 一并保留）。

- **API 层**：SDK 33，fingerprint `Redmi/marble/marble:13/TKQ1.221114.001/
  V14.0.27.0.TMRCNXM:user/release-keys`，HWC=`adreno`，`/dev/dma_heap/system` 存在，
  其余 dma-heap/ gralloc decl 名不存在。
- **Vulkan 实例（13 个）**：`VK_KHR_surface`、`VK_KHR_android_surface`、
  `VK_EXT_debug_utils`、以及 external memory/fence/semaphore 能力齐全；
  `VK_KHR_display` 缺失。
- **设备 Adreno (TM) 725**（integrated，API 1.1.128，vendor 0x5143 device 0x7030002，
  9 memory types / 2 heaps，89 设备扩展）：`VK_KHR_swapchain`、
  `VK_ANDROID_external_memory_android_hardware_buffer`、
  `VK_KHR_external_memory_fd`、`VK_KHR_external_fence_fd`/`semaphore_fd`、
  `VK_EXT_queue_family_foreign`、`VK_KHR_bind_memory2`、`VK_KHR_dedicated_allocation`
  全在；仅 `VK_EXT_external_memory_dma_buf` 缺失。队列族报告 2 个
  （idx0 flags=0x1b count=3，idx1 flags=0x8 count=1，tsbits=48）。
- **真实分配/绑定**：`vkAllocateMemory`/`vkBindBufferMemory` 成功，buffer 可 map 写读
  回（`b13dcafe`）；64x64 RGBA8 image 创建/分配/绑定成功。memory type 0 命中。
- **AHardwareBuffer**：`AHardwareBuffer_isSupported` 符号存在且工作（文档标注 API34 引入，
  本机 API33 上仍返回）。RGBA8888/RGBX8888/BGRA8888/RGBA_F16 在 GPU_SAMPLED|GPU_FB、
  GPU_SAMPLED、GPU_FB、CPU_READ_OFTEN、GPU+CPU_RW 组合上 `isSupported=1`；
  `GPU_DATA_BUFFER|CPU_WRITE` 组合四格式全 0；R8 全 0。分配后 `AHardwareBuffer_lock`
  (CPU_WRITE) 可写、可解锁回读（`47bef13d`)，stride=0（未提供）。
- **AHB→Vulkan 导入**：`vkGetAndroidHardwareBufferPropertiesANDROID` 给出的
  `allocationSize=16384, memoryTypeBits=0x4`（type index 2），可用该类型成功分配
  并 `vkBindImageMemory`/buffer 绑定 `VK_SUCCESS`。
- **负结果**：
  - `ahb_data_buffer_alloc` FAIL `allocate rc=1 errno=2`（数据缓冲用法组合被拒）；
  - mapper HAL 六个名字（`libui.so`、mapper@3/4、libgralloctypes、libdmabufheap、
    common-V3-ndk）普通 dlopen 全 `not found`——app 进程无该命名空间（已知）
    mapper 需要 vendor 服务侧协议，不是 app 内直接可用；
  - EGL 扩展 `EGL_ANDROID_native_fence_sync`/`EGL_KHR_fence_sync`/
    `EGL_ANDROID_image_native_buffer`/`EGL_KHR_image`/`EGL_ANDROID_get_native_client_buffer`
    在，但创建 native fence 同步对象在当前流程返回 `err=0x3009 (EGL_BAD_MATCH)`；
  - `VK_EXT_external_memory_dma_buf` 缺失（无 dma-buf 导入路径）。

## 过程中发现的工具链/驱动怪癖（写进坑清单）

1. **队列族查询的第二次调用不可信**：`vkGetPhysicalDeviceQueueFamilyProperties`
   第一次（NULL 属性）返回正确的 2；第二次写入后 `*pCount` 在本驱动上曾出现
   200k+ 的垃圾值，并且本机还曾把后续数组项写成 ASCII 片段
   （例如 flags 出现 `0x646e6962`="bind"，字符串表泄漏进队列数组）。
   本探测器因此只信第一次查询的计数，并只取前 2 个元素。
2. **`vkCreateDevice`/`vkGetDeviceQueue` 的 dlsym 容易漏加载**：
   函数指针若没赋值就是 NULL，调用即 SIGSEGV；排查时 `MARK_DIAG createFn=0x0`
   一眼可见。与"LD()"宏漏加的纯属同类错误。
3. **Instance-level 分发拿 PD/设备函数的风险**：应直接 `dlsym(libvulkan.so)`
   取 loader 导出的主干符号（trampoline 自带正确分发），不要依赖
   `vkGetInstanceProcAddr(NULL, ...)`.

## 真机 Surface swap 与 native fence（2026-12-21）

在 marble / Android 13 / API 33 / Adreno 725 上，SurfaceView 提供的 Android `Surface` 被 native EGL 转成 window surface。探针分配 64×64 AHardwareBuffer（CPU_WRITE + GPU_SAMPLED），CPU 写入两色图案，通过 `eglGetNativeClientBufferANDROID` / `eglCreateImageKHR` 导入 EGLImage，再作为 external texture 绘制到 Surface；`eglSwapBuffers` 返回成功（窗口 1080×2108）。在同一窗口 EGL 上下文中创建 native fence、复制 fence FD 并等待，结果为 `signaled`。这修正了此前仅在无窗口上下文创建 fence 得到 `EGL_BAD_MATCH` 的结论：AHB → EGLImage → Surface 与真实窗口 fence 路径在该设备上可用。

结果记录：[2026-12-21 Surface 报告](evidence/2026-12-21-marble-surface-report.txt)。本次 APK 只安装在 `/data/app`，报告位于应用私有 `/data/data/com.twoyi.gfxprobe/files/`；没有修改系统分区。已证明 app 分配的 AHardwareBuffer 内容可经 EGLImage/GLES 提交到 Android Surface 并获得完成 fence。

## Vulkan 写 AHB 后提交到 Surface（2026-12-22）

基础试跑报告：[2026-12-22 Vulkan→AHB→Surface 报告](evidence/2026-12-22-marble-vulkan-ahb-surface-report.txt)；加入 FOREIGN 所有权转移和采样像素读回后的报告：[像素验证报告](evidence/2026-12-22-marble-vulkan-ahb-surface-pixel-report.txt)；启用 Vulkan fence sync-fd 导出并由 EGL 导入等待后的报告：[sync-fd 报告](evidence/2026-12-22-marble-vulkan-egl-syncfd-report.txt)。最终 APK SHA-256：`0e1a4af096ef1e2c57c4553d8f25ccc86162e2aecf9cbc5e13a211cbbe88a44c`。

marble / Android 13 / Adreno 725 实测：分配 GPU sampled/color-output AHardwareBuffer，Vulkan 导入专用 image 并绑定成功（`allocationSize=16384`，`memoryTypeBits=0x4`）；barrier 显式 acquire/release `VK_QUEUE_FAMILY_FOREIGN_EXT`，`vkCmdClearColorImage` 写入预期蓝色。Vulkan fence 以 `VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT` 导出，EGL 通过 `EGL_SYNC_NATIVE_FENCE_FD_ANDROID` 导入并 wait satisfied；同一 AHB 再包装为 EGLImage，由 GLES external texture 采样。离屏 framebuffer 中心像素读回 `20,51,224,255`，与 Vulkan clear 值吻合；随后 `eglSwapBuffers` 成功（1080×2108），Surface native fence FD wait 返回 signaled。最终连续两次运行全项通过；最初一次 fence 交接运行的读回为全零，重跑两次均得到正确像素，仍需后续观察重复运行稳定性。

这闭合了 Vulkan GPU 写入 AHB、通过 native fence FD 交给 EGL 采样并提交 Android Surface 的真机路径，也确认 EGL 实际采样到了 Vulkan 写入的颜色。SurfaceFlinger 最终合成后的屏幕像素尚未验证。下一项图形主线验证应把这条实测同步机制接进 guest buffer 生命周期，并确认多 buffer/重复提交时的 fence 与 AHB 回收规则。

## 同一 AHB 三帧复用（2026-12-22）

报告：[三帧复用真机报告](evidence/2026-12-22-marble-ahb-reuse-3frame-report.txt)；后续重复运行报告：[重复运行报告](evidence/2026-12-22-marble-ahb-reuse-repeat-report.txt)。当前 APK SHA-256：`e8c97824db1415616c05a76200e030cd923c4b6ad6bcb02d664885135928b680`。

在同一个 64×64 AHardwareBuffer/Vulkan image 上连续写蓝、绿、红三帧；每帧做 FOREIGN→Vulkan acquire、GPU clear、Vulkan→FOREIGN release，等待该帧 Vulkan fence，再把 sync-fd 导入 EGL，读回像素并 swap Surface。每帧像素都与预期吻合，Surface fence wait 均 signaled；完整应用重跑两次通过。最后一帧完成后释放 AHB、VkImage 和 VkDeviceMemory。

复用测试也暴露了同步限制：只导出 sync-fd 并让 EGL wait，在早期试跑中曾读到前一帧的像素；最终稳定版本在每帧 EGL 导入前还用 `vkWaitForFences` 等待对应 Vulkan fence。初始分配后的准备阶段也有一次 `vkQueueWaitIdle`。之后又连续两轮重跑，三帧像素都正确。因此当前证明了有 CPU fence wait 的单 AHB 多帧复用和资源回收，尚未证明仅靠 EGL sync-fd 的非阻塞交接足够，也未实现多个 AHB 同时在途的环形队列。

## 紧凑 Surface 三帧复测（2026-12-22）

报告：[128×128 Surface 真机报告](evidence/2026-12-22-marble-compact-surface-report.txt)。SurfaceView 显示区域设为居中 128dp，native 侧调用 `ANativeWindow_setBuffersGeometry(128, 128, WINDOW_FORMAT_RGBA_8888)`，返回 0；EGL 查询到的窗口 buffer 为 128×128。三帧 Vulkan 写入 AHB 的像素依次匹配蓝、绿、红预期值，每帧 `eglSwapBuffers` 成功，native fence 均 signaled。探针正常写出 `GFXPROBE_DONE` 后已停止并回到 launcher。该改动把闪动限制在小 Surface 区域；当前三帧实现仍逐帧重建 EGL 对象，尚待改为稳定的单 Surface 生命周期和双 AHB 轮换。

## 双 AHB 槽位轮换（2026-12-22）

报告：[双槽真机报告](evidence/2026-12-22-marble-ahb-two-slot-report.txt)。探针创建两个独立的 Vulkan-imported AHardwareBuffer/VkImage/VkDeviceMemory 槽位，在 128×128 Surface 上按 0→1→0 轮换。每帧先把当前槽从 FOREIGN 交给 Vulkan 写入，再交回 FOREIGN，由 EGLImage/GLES 采样；蓝、绿、红像素均匹配，三次 Surface swap 和 native fence 均成功，报告正常到达 `GFXPROBE_DONE`。本轮是串行槽位轮换，每次写入仍 CPU 等待 Vulkan fence，EGL 资源仍逐帧重建；它证明了两个 backing 可安全轮换，不代表两个 GPU 帧同时在途或无阻塞同步。

## Bionic guest 多帧输出到 Surface（2026-12-22）

报告：[三帧 Surface 报告](evidence/2026-12-22-marble-bionic-guest-3frame-report.txt)；
[loader/TRAP 记录](evidence/2026-12-22-marble-bionic-guest-loader-report.txt)。当前 APK
SHA-256：`e3ea6c1c469a08a3b7181bac48b6bd68c08da9dec2b3a826821964e055bfe7c9`。

在 marble / Android 13 / API 33 / Adreno 725 普通 app 域中，APK 从 app 私有目录准备
Android 13 linker、Bionic 依赖和 linkerconfig，fork 子进程后由 `shim_run_root` 启动
动态 guest ELF。guest 连续写出三张不同颜色的 64×64 RGBA 帧；宿主依次复制到
AHardwareBuffer，EGL 离屏采样读回每帧预期像素，随后各自成功提交到同一个 128×128
Surface，三个 native fence 都返回 signaled。完整链路连续三轮通过。

帧由 guest CPU 程序生成，宿主负责 AHardwareBuffer 写入和 EGL 提交；没有验证 guest
Vulkan、gfxstream 命令流、Twoyi 私有 buffer/fence 协议或 SurfaceFlinger 最终屏幕
像素。一次早期复跑发现 guest 卡住会让父进程永久等 pipe；当前增加了分段超时、失败
回收和 shim 诊断日志，避免挂起且能定位 guest linker/TRAP 阶段。

对照两仪公开源码，`Renderer.init(Surface, ...)` 经 `ANativeWindow_fromSurface` 把
Surface 交给 native `startOpenGLRenderer`；当前探针复用了这个宿主 Surface 入口，仍未
实现持续 renderer。上游 checkout 与固定版本见 `docs/upstream-sources.md`；Android 13
依赖边界和 gfxstream/Twoyi buffer 证据见
`docs/2026-12-11-Android13 guest依赖分级与替换边界.md` 与
`docs/2026-12-13-image-provenance-and-13-entry.md`。后续按这些接口和行为自研 guest
图形请求、宿主执行与同步路径，不把本次最小帧链路当成 gfxstream 已接通。

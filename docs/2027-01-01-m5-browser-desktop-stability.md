# 浏览器与完整桌面连续切换

最新补充见末节：[Binder等待分段与直接接收](#binder-等待分段与直接接收)。普通调用每次少一次ppoll，保留信号中断重试和原处理器取消路径；本地故障检查与真实浏览器/桌面/手机HOME联测通过。首次DOM报告6.476秒，尚未测得稳定冷启动提速。诊断版本已撤掉，当前系统ZIP为out/binder-wait/fixed/system.zip，宿主仍为ColorFade候选。此前资源预加载保留，38类候选仍撤回。

前轮在已安装的 ColorFade 候选上完成四轮真实浏览器连续使用，保留桌面壁纸、SystemUI 三键、任务快照和转场。该轮没有更新宿主 APK 或系统 ZIP，没有修改运行层；新增可复跑的浏览器/桌面集成检查。

## 场景与结果

每轮：点网页计数按钮 → 两次真实滑动 → 打开第二页 → BACK 恢复首页 → 客体 HOME → 打开原版 Fossify → 最近任务恢复原浏览器。HTML 使用32个 Canvas 区块产生实际滚动绘制；只观察 DOM，不从测试脚本调用网页或客体 View 完成操作。

| 检查 | 本轮结果 |
| --- | --- |
| 浏览器/系统 | 原版 WebMonkey v04.13.02 / 客体 WebView109 / Android13 |
| 任务恢复 | 四次恢复同一 task=6；每次从后台恢复的 document instance 与进入后台前相同 |
| 页面状态 | 计数依次1、2、3、4；恢复后 scrollY 约529、1054、1587、2118 CSS px |
| 实屏 | 最后一轮实际显示渲染区块10/11与计数4；计算器实屏正常；截图已人工查看 |
| 输入与图形 | 281个输入事件序号连续、全部 accepted；HWC993帧 |
| 窗口预算 | 峰值21/32槽，该峰值日志 retained=36,710,656B；未扩大64MiB预算，未报池耗尽 |
| 客体退出 | 自家退出按钮，reason=host；22个登记客体PID均已退出；所有codec关闭记录ok=1 |
| 错误检查 | 无FATAL EXCEPTION、ANR、codec拒绝或系统角色重启 |

整轮115.8秒，包括启动、测试操作、截图和退出，**不是冷启动耗时**。运行时投放统计为785条复用、2条写入共131,430B，stage209ms、prepare260ms；不含客体运行及隔离安装产生的写入，没有重新展开整棵运行时。上述准备耗时同样不能代表完整启动。

沿用 [ColorFade候选](2027-01-01-m5-colorfade-window-image.md) 的宿主与ZIP，宿主APK安装次数0、ZIP上传字节0。测试只使用files/b-test；该隔离回归会重置客体测试data，由PMS重新安装导入应用，与保留正常用户数据的持久启动不同。正常files/b的packages.xml前后SHA仍为bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24；不将单文件核对扩大为整棵data校验。所有登记进程均处于宿主普通untrusted_app / UID10227；未使用su，不触碰宿主system/vendor、其他应用或系统设置。

## 复跑

已安装匹配宿主/系统ZIP，并在本包files/apps中保留原版WebMonkey与Fossify；先退出当前容器。在仓库根目录执行：

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555

默认四轮，可用--rounds调整。脚本校验两份原APK哈希，自动管理自己的本地HTTP服务器与adb reverse；始终复用已安装宿主和已投放ZIP，不带安装/投放入口。当前触摸布局针对marble纵屏与客体480×800、density200、三键导航，布局不符直接停止。

初次开发夹具错误地使用pageshow时尚未完成SystemUI inset变化的DOM高度，触摸前即停止，现场为out/local/browser-ui-20270101-204823/，不算成功轮次。增加真实resize观察后，out/local/browser-ui-20270101-204927/完成上述四轮、退出0。随后对同一份DOM只读核对四次相同document恢复及codec关闭状态，并将该严格断言和结束后停止空闲宿主写入脚本；未为这两项夹具收尾再次启动手机。最后已停止空闲宿主、撤销本轮reverse，UID10227零进程。Python/JavaScript语法检查通过。

原始DOM、截图、进程域及日志保留在上述忽略目录，不入库。前轮只证明约两分钟的四轮连续使用，没有重跑HTTPS、输入法、熄屏恢复或全部系统服务检查，也不证明长时间无泄漏。WebView provider与未替换系统组件仍来自兼容样本；KeyChain/下载等旧缺口与独立Linux身份隔离仍未解决。

## 持久启动、桌面刷新与手机 HOME 恢复

为运行正常启动路径且保护原用户数据，先停止本包，在同一个私有 files 目录内将原 b 改名保留，把已有 b-test 改名为临时 b。启动时 verify=false，不清测试 data/storage，也不复制整棵 rootfs。结束先停止本包，再恢复两目录；原正常 packages.xml 的 SHA256、inode、mtime 均相同。这不是直接启动原用户 b 的历史数据迁移验收。

### 实际故障与修复

原 HOME 是 directBootAware，首次查询发生在解锁前，日志 launchable=0；只在创建和 PACKAGE_ADDED/REMOVED 时刷新。隔离测试重新安装应用会触发广播，正常持久启动的同字节 APK 全部 retained，没有安装广播，返回 HOME 仍是空列表。失败现场 out/local/browser-ui-20270101-213325/ 已完成网页点击/滚动/翻页，但 HOME 无计算器入口，不能计为整轮通过。

自研 home/HomeActivity.java 现在监听动态 ACTION_USER_UNLOCKED，确认当前用户已解锁后刷新，并在 onResume 重新查询。解锁广播使用独立、不带 package: scheme 的过滤器。页面只创建一次，刷新仅替换应用列表，保留现有页面和可选的 WebView 检查。最终日志为同一 HOME PID：launchable=0 → refresh=user-unlocked → launchable=4，四项包含内置示例和三个导入应用；返回 HOME 再次列出四项。

### 测量与联测

| 场景 | 输入就绪 | 首次真实 JS 点击确认 | 手机 HOME 后同页点击确认 |
| --- | --- | --- | --- |
| 修复前持久冷启第1次 | 7.576秒 | 11.671秒 | 1.742秒，20个PID不变 |
| 同一数据第2次冷启 | 6.998秒 | 10.523秒 | 未重复 |
| 修复后持久启动与完整任务切换联测 | 6.898秒 | 12.036秒 | 0.390秒，21个PID不变 |

均为这台手机的单次主机观察，不是性能基准。冷启从调用 am start 前计时；首次点击有意等待 DOM resize 稳定、截图和脚本检查，不能把10–12秒当作最早可交互时刻。恢复从 am start 前到收到真实点击事件计时，同样含工具/传输开销，不能声称固定0.39秒恢复。手机 HOME 后先等待 display detached、后台超过6秒，再验证真实 latch、相同 document instance、同一组PID和未变的 runtime-prepare.log；未重启客体。返回入口是现有 MainActivity 的 single-top Intent，不等同于进程被系统回收后恢复。

前两次原始现场 out/session-resume/20270101-212816/，运行复用785项，仅重建131072B属性区，prepare294/233ms、stage205/162ms；三个导入APK均 retained。早期未等待布局稳定时点击无JS回执（out/session-resume/20270101-211253/），不计通过。集成脚本初次迁移遗漏主机时间戳，触摸前退出（out/local/browser-ui-20270101-213230/），已补齐；各次均恢复原目录。

最终联测 out/local/browser-ui-20270101-214105/，脚本退出0：网页计数/双滑动/第二页/BACK → 客体HOME → Fossify → 最近任务恢复同一task12/document → 手机HOME → 返回并把计数加到2。实屏截图已查看，区块3/4与计数2正常。315帧、77个连续输入全部接受、窗口峰值19/32槽，峰值日志 retained=31,795,456B；未扩预算，无FATAL/ANR/codec拒绝，关闭全部ok=1，21个登记客体PID退出。运行文件复用784项、写2项237995B（新HOME APK106923B与属性区131072B），prepare265ms、stage189ms。三个客体APK均 retained；最终framework TotalBootTime=3404ms是内部阶段口径，不等于上述6.898秒。

宿主APK安装次数0，两次系统ZIP尾部更新合计227489B，不重传整包。当前系统候选 out/session-resume/home-final/system.zip，SHA256=423c84350377883bed1dcccdb83957fdc67efb1a3d7586c3dea95f5c204ea6d3；仅自研ContainerHome.apk变化，其SHA256=2024d1968e1d410383c457b65d732bfaf9de1e764fb2094c9d0a788e79c4a13d，同证书。宿主仍为out/colorfade/host/container.apk。既有system.py/system_ui.py复跑用--staged，或显式选择新候选，避免旧包覆盖。所有手机写入仅在本包/data，未用su；结束UID10227零进程、reverse已撤、无临时备份/锁残留。

### 复跑与中断恢复

同一个 browser_ui.py 新增 --persistent、--host-resume，前置要求上一轮 b-test 已有三个导入APK；它不会为满足条件先重装。每次调用一次冷启动，重复调用可观察再次启动。

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 1

--persistent 临时保留原目录为 files/b-browser-saved，并创建 files/browser-persistent.lock；正常结束、Python异常、Ctrl-C和SIGTERM均进入恢复。新运行拒绝覆盖残留备份。断线或SIGKILL不能保证自动收尾：先确认脚本结束、停止本包并确认该UID无进程，再检查目录；将临时b移回不存在的b-test后，才把b-browser-saved恢复成b，核对原packages.xml，最后删除空锁目录。不得删除备份或覆盖已有目录。

正常持久准备已在约0.3秒内，后续启动优化应先分段定位剩余ART/服务/首绘耗时。保持-Xint、JIT关闭与核心镜像显式选择；本轮未复测离屏WebView专用夹具、HTTPS或全部服务，不扩张为长期稳定或任意旧数据兼容结论。

## 冷启动分段与输入动画等待

启动器增加单调时钟分段，记录服务等待、配置、boot-completed、应用导入、IME、launch和input-synced；Bootstrap记录Java入口uptime。每个retained应用另记归档解析和摘要比较耗时。browser_ui.py在summary.json增加input_startup与first_page_seconds，后者是浏览器首次pageshow的HTTP观察时间，**不是屏幕首帧或最早可交互时间**。原布局稳定、截图和点击顺序不变。

仅带计时的基线发现：三个APK完整解析/比较共104ms，IME56ms，launch33ms；末尾syncInputTransactions(true)却等待1955ms。查阅[AOSP android-13.0.0_r75 WindowManagerService](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r75/services/core/java/com/android/server/wm/WindowManagerService.java)：true先waitForAnimationsToComplete，随后才刷新布局、输入窗口并提交syncInputWindows事务；false保留后半段。外部公开文档未覆盖该隐藏方法，采用固定版本源码核对；它不能代替当前兼容WMS的真机结果。

InputBridge在启动与DOWN/BACK前改为syncInputTransactions(false)，保持真实输入窗口同步和WAIT_FOR_FINISH事件注入，不再把所有转场动画结束作为触摸前置条件。桌面provisioning和桥接IME设置先读值，只在需要变更时调用putString；减少重复设置请求，没有测量物理闪存写入量。APK仍完整解析/比较SHA256，不增加缓存或跳过内容核对。

| 同一持久测试data、每个候选各一次 | 仅计时基线 | 去掉动画等待 |
| --- | ---: | ---: |
| 输入桥接线程至boot-completed | 3536ms | 3599ms |
| 三个retained APK检查 | 104ms | 117ms |
| IME准备 | 56ms | 12ms |
| launch调用 | 33ms | 21ms |
| 启动输入窗口同步 | 1955ms | 12ms |
| 主机观察输入通道就绪 | 6.824秒 | 5.156秒 |
| 主机收到首次DOM pageshow | 6.524秒 | 6.656秒 |
| 首次真实JS点击确认，包含夹具等待与截图 | 12.614秒 | 12.220秒 |

内部同步少等1943ms；主机观察输入通道提前1.668秒，包含轮询/ADB开销与运行波动。**页面出现没有测得改善，不能宣称浏览器冷启动缩短两秒或已经秒开。** 新候选framework TotalBootTime=3401ms、SystemUI StartServices=1840ms、浏览器Displayed=1453ms；它们分属不同范围并有重叠，不能相加为总耗时。真正页面冷启动仍需优化ART/系统服务/SystemUI/WebView路径。

两轮均执行：

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 1

原始现场分别为out/local/browser-ui-20270101-215102/和out/local/browser-ui-20270101-215457/，外层输出在out/startup-profile/{baseline,fixed}/phone.log，均退出0。新候选完整通过网页计数/双滑动/第二页/BACK→客体HOME→Fossify→最近任务恢复原浏览器→手机HOME后台6秒→同一网页计数到2。301帧、79个连续输入全部accepted；峰值19/32槽、该峰值retained=31,795,456B，64MiB预算不变，无FATAL/ANR/codec拒绝，关闭全部ok=1。21个登记客体PID均退出。手机HOME返回确认0.365秒，同一21PID/document且runtime-prepare.log未变；实屏已查看，区块3/4和计数2正常。均为单次观察，不作统计性能结论，也未专门测量每一触点是否发生在转场中。

运行文件复用784项，只更新bootstrap.jar和131072B属性区，共182379B，stage207ms、prepare288ms；三个客体APK全部retained。原正常b改名保护后已恢复，packages.xml的SHA256/inode/mtime保持；结束UID10227零进程、端口reverse已撤，无临时备份/锁残留。沿用宿主APK，安装0次；两次ZIP尾部上传合计244580B，没有整包重传。

当前系统候选out/startup-profile/fixed/system.zip，277238270B，SHA256：

    b326248beb898107a7ad727ba7526ac3e92662969140e47aa437b5e4084760f5

相对上节HOME候选只替换data/bootstrap.jar，51307B，SHA256=4c62cb13baa2ce49dd121d4893372fa35bdd0c15ac81f6f839bb5cee0d166b1f。标准out/local/server/bootstrap.jar已对齐，旧参考保存在out/startup-profile/pre-profile-bootstrap.jar。候选生成和限定base SHA的尾部部署脚本在out/startup-profile/{baseline,fixed}/；不可对新base原样重复部署。宿主仍out/colorfade/host/container.apk，既有runner用--staged或显式新候选，避免旧ZIP覆盖。Java/D8编译、Python语法和git diff --check通过，Java heap≤384MiB，无完整AOSP构建。

设备仍为marble/Android13、宿主普通untrusted_app/UID10227；全部设备写入限本包/data，无su、宿主system/vendor或其他应用改动。保留-Xint、JIT关闭及核心镜像显式选择。未复跑HTTPS、输入法文字输入、熄屏或全部系统服务检查；WebView provider等兼容依赖、Keystore/下载和独立Linux身份等缺口未由此解决。


## Zygote 共享资源预加载

自研GuestZygote此前只有RuntimeInit.preForkInit和WebView地址空间准备，未调用framework的共享资源预加载。对照[AOSP android-13.0.0_r75 ZygoteInit](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r75/core/java/com/android/internal/os/ZygoteInit.java)，现在在fork子进程前调用公开QPR3 framework内既有的preloadResources：使用系统Resources准备共享drawable/color-state缓存，再准备WebView。没有修改framework DEX，也未调用涉及身份切换、HAL/图形驱动等初始化的完整preload。

两次成功日志均有64个drawable、41个color-state资源完成记录，没有Failure preloading resources；整个调用耗时109/99ms。该平台方法会捕获RuntimeException，因此不能只凭反射返回即认为成功。资源共享的内存收益未测量。

| 同一持久测试data | 上轮移除动画等待 | 资源预加载第一次 | 撤回类候选后的资源预加载 |
| --- | ---: | ---: | ---: |
| 主机观察输入通道就绪 | 5.156秒 | 4.895秒 | 5.191秒 |
| 主机收到首次DOM pageshow | 6.656秒 | 6.328秒 | 6.364秒 |
| 首次真实JS点击确认，含夹具等待/截图 | 12.220秒 | 12.023秒 | 12.217秒 |
| framework TotalBootTime | 3401ms | 3312ms | 3288ms |
| SystemUI StartServices | 1840ms | 1845ms | 1834ms |
| 浏览器Displayed | 1453ms | 1317ms | 1358ms |

这些是相邻几次单机观察，包含运行波动、工具及网络开销；DOM报告不等于屏幕首帧，首次点击含有意等待。当前数据不足以证明稳定提速，输入就绪也没有一致改善。下一轮仍应定位真实首屏路径，尤其SystemUI CentralSurfaces约1.3–1.4秒及浏览器/WebView初始化，不继续无依据扩大预加载。

### 未接受的类预加载候选

曾试验38个常用framework UI类的Class.forName(name, true, null)初始化；全部属于[AOSP同版本preloaded-classes](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r75/config/preloaded-classes)，取得清单SHA256=92214bb655cd9c70ef2807e363cbcec5b0b9b31300e64dc138d34cad196439de。类初始化131ms，但两次均在滑动后点击第二页时没有DOM导航回执，不能视为运行通过。根因尚未定位，也不能仅凭时序断言一定由预加载造成。

夹具原来只等待滚动位移超过50px就继续导航，现复用首次布局检查，在导航触摸前观察真实DOM滚动/resize事件静默0.8秒；不注入JS动作、不重试点击、不放宽第二页/BACK断言。加强条件后类候选仍失败，故撤回全部38类改动和对应设备ZIP；仅保留资源预加载。恢复版本用同一加强夹具完整通过。候选源码及失败现场留在ignored out中：out/zygote-resources/ui-classes/，out/local/browser-ui-20270101-221259/与221640/。本次没有把候选的部分启动数字记为已接受优化。

### 最终验收与部署

资源版本的两个成功现场为out/local/browser-ui-20270101-220611/与222222/；外层输出位于out/zygote-resources/candidate/phone{,-restored}.log，均退出0。命令仍为：

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 1

最终一轮完成网页计数/双滑动/第二页/BACK→客体HOME→Fossify→最近任务恢复同一task22/document→手机HOME后台6秒→返回同页计数到2。312帧、78个连续输入全部accepted，无FATAL/ANR或codec关闭失败；21个登记客体PID全部退出。手机HOME返回确认0.417秒，同一21PID/document且runtime-prepare.log未变。实屏已查看，渲染区块3/4及计数2正常。窗口峰值19/32槽，该峰值retained=31,795,456B，64MiB预算不变。

最终prepare296ms、stage217ms，复用784项，只更新bootstrap.jar及131072B属性区，共182458B；三个原APK全部retained。各次均保护并恢复原正常b，packages.xml的SHA256/inode/mtime不变。最终独立核对UID10227零进程、无目录备份/锁残留、reverse已撤。仍只测试保留测试data的正常启动路径，没有直接验收原用户历史data迁移。

宿主APK安装0次，没有整包ZIP上传。资源候选尾部121572B、类候选124570B、撤回类候选72420B，合计318562B。当前设备与本地系统均为out/zygote-resources/candidate/system.zip，277289700B，SHA256：

    1a54e16bfe25e1ad03654112c7d83f696e0eb2c4063a417dde8a973424e621c1

唯一保留的ZIP内容变化为data/bootstrap.jar，51386B，SHA256=93c725aaa3f01b573299e6b2fdec4a9782648793ee27ec4d3b24fbb06ee2fc98。撤回后的源码重新Java/D8编译，产物与该JAR逐字节摘要一致；out/local/server/bootstrap.jar已对齐，旧参考保存在out/zygote-resources/pre-resource-bootstrap.jar。生成/限定base SHA部署与撤回脚本均在本轮out目录，不可对当前base重复执行已用部署脚本。宿主仍out/colorfade/host/container.apk，既有runner用--staged或显式选择当前系统ZIP。

Java heap≤384MiB，未编完整AOSP、未用Debian构建服务；保留-Xint、JIT关闭与核心镜像显式选择。设备仅本包/data写入，无su、宿主system/vendor或其他应用改动。未复测HTTPS、输入法文字、熄屏及全部系统服务；WebView provider、SystemUI等兼容依赖及Keystore、独立Linux身份等缺口保持原状。


## Binder 等待分段与直接接收

本轮先完成上一轮遗留的5秒ART方法采样分析，再做一次原生分段。两份v3轨迹均为clock=dual、14字节记录、未溢出。旧AOSP dmtracedump只读取记录中的线程CPU时间；本地分析副本按main线程筛选，并把wall字段放入工具读取的时间字段，原轨迹不改。SystemUI主线程采样中transactNative累计约1.128秒，浏览器约0.376秒；采样周期5ms，窗口包括启动后的活动，数值含服务处理、调度和采样扰动，不是纯传输耗时，方法条目也不是实际事务次数。

为避免误改复制逻辑，临时原生库分别计时BINDER_WRITE_READ、round_trip和内核检查的复制。SystemUI主线程前512次读写合计420610µs，其中往返412062µs、复制6302µs；浏览器前256次合计213614µs，往返206576µs、复制3441µs。两组取样窗口不同，不能相加或当作冷启动预算；这里只支持这些窗口内复制占比较小，余下往返仍含broker/目标服务工作与调度，不能全算成可优化传输。

Java采样现场out/local/browser-ui-20270101-223614/，原生诊断现场out/local/browser-ui-20270101-224615/，各一次完整联测通过。两类诊断源码/轨迹/原生库只在ignored out/startup-methods/，未并入生产源码。各自诊断ZIP均已撤回；设备测试data中的两份ART轨迹已删除。另有一次未带诊断的资源版本完整联测out/local/browser-ui-20270101-224452/，作为紧邻参考；不将带采样轮次作性能比较。

### 实际改动与本地检查

固定MIT上游客户端每次请求先ppoll，再recvmsg。当前普通ABI调用没有陷阱ucontext，因此直接由阻塞recvmsg等待BW_DONE；收到普通信号而返回EINTR时重试。传入非空ucontext的处理器路径仍走原signalfd/BW_CANCEL等待，本轮没有独立重测这条非主线入口。身份认证、FD传递/校验、FDA生命周期和每次回复校验保持。

build.py只改固定上游的输出副本，不改上游缓存。新增真实seccomp负例：禁止ppoll后，旧库在BINDER_SET_MAX_THREADS失败ENOSYS，新库完成整个事务序列。客户端还接收一次不带SA_RESTART的SIGUSR1并拿到正确回复；完整测试保留同步事务、对象句柄、普通FD、96次FDA释放/独立clone、oneway、死亡及坏地址检查。普通Binder/HIDL两上下文分别跑正常复制、ENOSYS复制回退、EPERM复制回退、禁止ppoll四种条件，正常构建与ASan/UBSan全部通过。故障复制和FDA独立检查也通过。原始日志在out/binder-wait/{red,host,hidl,asan,asan-hidl}.log。

### 最终真机结果

| 相邻各一次、同一持久测试data | 资源版参考 | 直接接收 |
| --- | ---: | ---: |
| 主机观察输入就绪 | 4.969秒 | 5.105秒 |
| 首次DOM pageshow | 6.510秒 | 6.476秒 |
| 首次真实JS点击，含等待/截图 | 14.192秒 | 12.292秒 |
| framework TotalBootTime | 3326ms | 3314ms |
| SystemUI StartServices | 1970ms | 1841ms |
| 浏览器Displayed | 1345ms | 1330ms |

这些数值属于不同阶段，不能相加。输入就绪未提前，首次DOM只差34ms，不能声称稳定提速；首次点击还含刻意等待与截图。确定减少的是每次普通往返的一次ppoll，不是已省下一秒或实现秒开。

最终out/local/browser-ui-20270101-225025/，外层out/binder-wait/fixed/phone.log，退出0。完整通过网页计数/双滑动/第二页/BACK→客体HOME→Fossify→最近任务恢复同一task30/document→手机HOME后台6秒→返回同页计数到2。297帧、78个连续输入全部accepted、21个登记客体PID退出，全部codec关闭ok=1，无FATAL/ANR/codec拒绝。手机HOME恢复确认0.380秒，同一PID/document，runtime-prepare.log未变。计算器与最终浏览器实屏已查看正常；仍为单轮约一分钟使用范围。

prepare296ms、stage218ms，复用783项，只写系统/厂商两份库与131072B属性区，共254624B，三个导入APK均retained。窗口峰值19/32槽，该峰值retained=31,795,456B，64MiB预算不变。原正常b已恢复，packages.xml的SHA256/inode/mtime不变；结束独立核对本UID零进程、无备份/锁、reverse已撤。

宿主APK安装0次，最终修复只上传134852B尾部。连同本轮撤回遗留Java诊断、原生诊断部署及撤回，本轮尾部合计416246B，没有整包ZIP上传。当前系统out/binder-wait/fixed/system.zip，277352132B，SHA256：

    3cdf88129246d515ef64f33214f5ee37b1d722f914d03830eea3f26615e6e3ad

相对资源版只替换system/lib64/libcontainer_binder.so与vendor/lib64/libcontainer_binder.so；各61776B，SHA256=2eeec11cd27f37d27637335e8c40f46b00db5e270fefbe7b92f2d21e3829ebb3。bootstrap仍为93c725aa…ee2fc98，与生产源码和标准参考一致。宿主仍out/colorfade/host/container.apk；候选生成/限定base部署/回滚数据在out/binder-wait/fixed/，既有runner用--staged，勿让旧包覆盖。

手机只在本包/data写入，无su，无宿主system/vendor或其他应用改动。保留-Xint、关闭JIT及核心boot image显式选择。本轮未复跑HTTPS、输入文字、熄屏及全部系统服务。下一步继续定位SystemUI具体同步事务/服务初始化；当前取样不足以把开销归给某个服务，也不支持删掉壁纸/SystemUI生命周期等待。

## Binder具体事务与Zygote缓存预热

本轮补齐独立Zygote遗漏的原生缓存预热步骤，真实浏览器/桌面三轮连续使用通过。**冷启动尚未证明提速：相邻参考首次DOM为6.341秒，最终候选6.442秒。** 不把某个子阶段下降写成整机启动改善。

### 具体事务结果

只在临时生成的broker副本中标记同步事务建立、交付服务线程、收到匹配回复的单调时钟，记录主线程调用的接口描述符/事务编号，不记录方法参数。按A13 Parcel的SYST头和String16长度验证描述符，仅接受有限长度的标识符字符。12秒有界窗口共2426条记录，未触达4096条上限；固定QPR3 framework的Stub字段用于解码编号。原始数据和临时构建/部署脚本在ignored out/binder-transactions/。

SystemUI主线程PID6467完成604次同步调用，事务建立至交付累计14511µs，交付至broker处理匹配回复累计1029684µs。后者含服务解码/执行、嵌套调用、唤醒和调度，也含部分broker处理，不是纯服务CPU。前者未覆盖请求进入broker之前、建立事务之前的认证/查找和最终回到客户端的时间，**不能据此断言全部传输只花15ms**。该进程记录发生在broker取样起点后2.951～7.085秒，不能和上轮另一窗口的512次BWR直接相减。

| SystemUI接口/编号 | 实际次数 | 两段合计 |
| --- | ---: | ---: |
| IContentProvider.call，21 | 151 | 143604µs |
| IWindowSession.addToDisplayAsUser，2 | 5 | 143412µs |
| IContentService.registerContentObserver，2 | 66 | 97682µs |
| IWindowSession.getInTouchMode，12 | 5 | 63849µs |
| IWindowSession.remove，4 | 1 | 47783µs |
| IWindowSession.relayout，5 | 7 | 44311µs |
| IWindowManager.getWindowInsets，110 | 31 | 32308µs |

这是含启动后活动的取样窗口，不是可直接扣掉的启动预算。浏览器主线程PID6608完成155次同步调用，交付前3010µs、交付后241099µs。结果支持继续查设置/观察者、窗口服务与UI初始化，暂不增加复制或传输微优化，也不绕过其权限与状态检查。带诊断的现场out/local/browser-ui-20270101-230456/在第二页跳转超时，整轮失败，不能作为通过或性能参考。诊断库随后恢复为上轮生产库，并逐份核对摘要；最终系统没有事务日志代码。

### 原生共享缓存步骤

对照[AOSP r75 ZygoteInit](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r75/core/java/com/android/internal/os/ZygoteInit.java)的beginPreload/endPreload，并只读反汇编核对当前固定SDK33 r02 core-libart.jar内的dalvik.system.ZygoteHooks：onBeginPreload调用i18n缓存准备、ICU.initializeCacheInZygote、DecimalFormatData.initializeCacheInZygote和SimpleDateFormatData.initializeCacheInZygote；onEndPreload恢复缓存策略并为标准描述符执行cloneForFork。已确认包内core-libart与核对副本逐字节一致，SHA256=77f6189f5b86d6325def87dd3c236a27759c930645a844eca05a31ba34430ed1。

GuestZygote现在用这两个现有平台方法包住原来的资源/WebView准备，finally保证正常退出预热策略；不添加类名单，不调用完整Zygote preload或HAL/GPU初始化，不改framework/ART、loader和JNI。最终共享预热共302ms，其中原资源预加载101ms。此前ART采样中的ICU/date-format工作是选择此步骤的依据；实际共享内存/全会话CPU收益未测，不能仅凭调用成功宣称节省200ms。

### 导航失败与夹具边界

旧“HTTP最后一条事件之后静默0.8秒”也可能意味着页面主线程忙，不能证明滑动/布局稳定。页面现通过连续requestAnimationFrame观察scroll/viewport/按钮几何，稳定800ms才报告settled，帧间隔超过200ms重新计时；runner在第二次滑动后要求更新的settled序号。另加被动touchstart/end/cancel与真实链接click的观测回执。仍只用物理输入通道点击/滑动，不注入JS动作，不重试点击，不放宽第二页/BACK与原task/document断言。

加强稳定判据后，生产参考out/local/browser-ui-20270101-231516/完整通过。但首次缓存候选out/local/browser-ui-20270101-231701/仍在第二页超时，不能断言稳定判据已根治问题，也不能断言是缓存钩子造成；相同现象在未加钩子的事务诊断轮已出现。补充触摸观测后，同一候选三轮通过，成功轮有13组touchstart/end、3次navigate、4次真实计数；此前失败缺这组观测，无法倒推出原因。**偶发滑动后点击无导航的根因仍待定位**，不能以最终通过覆盖失败记录。

### 最终验证与部署

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 3

最终现场out/local/browser-ui-20270101-231903/，外层out/zygote-hooks/candidate/phone-input-observed.log，退出0。106.3秒、三轮网页计数/双滑动/第二页/BACK→客体HOME→Fossify→最近任务恢复浏览器，最后手机HOME后台6秒→原页面计数到4；658帧、223条输入全部accepted，21个登记客体PID退出，全部codec关闭ok=1，无FATAL/ANR。窗口峰值21/32槽，该峰值retained=36,710,656B，64MiB预算未变。手机HOME恢复确认0.379秒，同21PID/document、无runtime重新prepare。最终浏览器和计算器实屏已查看。

| 相邻各一次 | 生产参考 | 缓存钩子最终 |
| --- | ---: | ---: |
| 输入通道就绪 | 4.790秒 | 4.973秒 |
| 首次DOM pageshow | 6.341秒 | 6.442秒 |
| 首次真实JS点击，含夹具等待/截图 | 11.709秒 | 12.094秒 |
| framework TotalBootTime | 3251ms | 3472ms |
| SystemUI DependencyInjection | 432ms | 383ms |
| SystemUI StartServices | 1758ms | 1780ms |
| 浏览器Displayed | 1348ms | 1251ms |

两轮持续使用长度/页面观测不同，各阶段范围重叠，不能相加，单次差异不能视为稳定收益。最终prepare249ms/stage178ms、复用785项，仅写131072B属性区；三份客体APK均retained。原正常b恢复，packages.xml SHA/inode/mtime不变。独立核对本UID零进程、无备份/锁/临时delta，reverse已撤，记录out/zygote-hooks/candidate/final-checks.json。

本轮宿主安装0次，事务诊断133306B/撤回69316B/最终bootstrap120900B，尾部上传合计323522B，无整包ZIP传输。当前系统out/zygote-hooks/candidate/system.zip，277403716B，SHA256：

    cdcc726f9b4b8879b3d83aa21eeb66fccae32e34a963da858650520b26a91427

相对上轮生产包仅替换data/bootstrap.jar：51540B，SHA256=8152ec2ee8f44f3f021916ef1fd9c46a09e238933b2db807f5c8628d4a511a84。标准out/local/server/bootstrap.jar已对齐。两份Binder库仍61776B/2eeec11c…829ebb3；宿主仍out/colorfade/host/container.apk。候选生成/限定base部署/回滚在out/zygote-hooks/candidate/；既有runner用--staged或明确指定该ZIP，避免旧包覆盖。Java/D8与Python语法、git diff --check通过，Java heap≤384MiB，未编完整AOSP或使用Debian构建服务。

本轮手机仅本包/data写入，无su，不碰宿主system/vendor或其他应用；-Xint/JIT关闭/显式核心镜像保持。下一步优先拿真实touch回执定位偶发导航，再查SystemUI/服务侧CPU与窗口重复布局；不要继续把完整Binder往返等同于可消除等待。HTTPS、文字输入、熄屏和全部系统服务本轮未复测；原有兼容组件和Keystore/Linux身份隔离等缺口不变。

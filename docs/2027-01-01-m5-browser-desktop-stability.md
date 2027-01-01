# 浏览器与完整桌面连续切换

最新补充见末节：输入同步不再等待全部动画结束，真机同步阶段1955→12ms；输入通道就绪6.824→5.156秒，浏览器首次DOM报告仍约6.6秒，尚未证明页面启动提速。持久启动、客体任务切换和手机HOME恢复继续通过。宿主仍为ColorFade候选，最新系统ZIP为out/startup-profile/fixed/system.zip。此前HOME解锁刷新修复保留。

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

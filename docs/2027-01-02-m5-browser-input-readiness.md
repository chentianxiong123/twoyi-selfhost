# 浏览器输入就绪与帧稳定判定

本轮修正浏览器回归夹具的两处时序问题。修改涉及 continuity.html 和 browser_ui.py，运行层、Binder、GLES 与 WebView 二进制沿用 d6be31e 的生产版本。**此前“滑动后第二页偶发无响应”尚不能宣布根治**；本轮捕获的返回后计数失效与它不是同一次事件。

## 轨迹与公开源码对照

### 帧间隔不能直接当成回调延迟

旧页面要求几何连续稳定800ms，并在相邻 requestAnimationFrame 间隔超过200ms时重新计时。两次诊断现场 out/local/browser-ui-20270102-{000348,002327}/ 中，页面仍可执行、几何未变，回调却约233ms一次，因此一直无法报告 settled。

对照固定 Chromium 109.0.5414.123 的 [SynchronousCompositorHost::SendBeginFrame](https://github.com/chromium/chromium/blob/109.0.5414.123/content/browser/android/synchronous_compositor_host.cc)：未发生相应绘制而失效通知累积时，会跳过部分 BeginFrame。轨迹明确包含 SendBeginFrame_skipped；宿主提供的 OnBeginFrame 仍继续。不能据此说宿主 vsync 已停，也不能把低帧率直接解释成 JavaScript 执行耗时。

临时窗口和 WebView provider 委托进一步记录到 WebView 硬件加速开启、可见、layerType=0，滑动时 View 树绘制计数持续增加。八轮诊断中的稳定观测覆盖最长1333.333ms的帧间隔，回调实际延迟最大17.796ms；两者确实不同。

### pageshow 不等于输入已可处理

out/local/browser-ui-20270102-003130/：定向诊断前七轮导航成功，第八轮返回第一页后计数点击失败。此次已把同一输入关联到：

- InputBridge seq443/444 均 accepted，DOWN/UP间隔5ms；
- WebView provider onTouchEvent 收到 x123/y534 的完整DOWN/UP，均返回true；
- Chromium browser转发，renderer WidgetInputHandlerImpl::DispatchEvent 收到，随后TouchStart/TouchEnd/GestureTap返回NOT_CONSUMED；
- 当前文档没有对应DOM touch/click回执。

该页 pageshow 轨迹时间为190909232514µs，点击DOWN平台时间为190909457ms，相距约224ms；renderer入口为190909459705µs。后续根层状态更新和首批重绘通知出现在点击之后，最终仍能生成稳定帧回执。

固定上游 [WidgetInputHandlerManager::DispatchEvent](https://github.com/chromium/chromium/blob/109.0.5414.123/third_party/blink/renderer/platform/widget/input/widget_input_handler_manager.cc)在渲染阶段推迟、首绘等待等抑制状态下，会直接回NOT_CONSUMED。现场形态与此相符，**未直接读取 suppressing_input_events_state_，不把具体抑制位写成已证**。这些证据足以否定“pageshow出现即可立即执行下一次输入”的夹具假设；不需要更改输入桥或关闭浏览器输入保护。

旧现场 out/local/browser-ui-20270101-235152/ 是另一次第二页失败，仅确认Window.Callback收到点击，不能用本轮计数失败的renderer证据替它补全调用链。

## 修改

continuity.html 保留真实触摸回执，增加 event.timeStamp 和 performance.now()，供区分输入发生与JS观察时刻。稳定窗口改用实际观察时间，检查 rAF 回调年龄而非相邻帧间隔；超过200ms的迟到回调不计入，几何变化重新计时，必须至少三个真实帧观测且持续800ms。报告同时保存样本数、最大帧间隔和最大回调延迟。

browser_ui.py 在每轮操作前、手机HOME返回后等待页面的真实稳定帧。原第二页/BACK、历史滚动位置、同一task/document、进程域与退出断言保留。没有点击重试、JS驱动输入、固定新增睡眠或浏览器保护开关。

## 检查与边界

电脑直接执行从页面提取的观察函数，覆盖60Hz、4Hz、仅两帧、迟到回调、迟到后的完整稳定窗口、几何变化和隐藏页面。八项检查通过；原函数在相同4Hz准时回调下无法产生 settled，负例成立。Python语法与 git diff --check 通过。

诊断阶段先有六轮导航通过；随后十二轮尝试在上述第八轮计数失败，不能记为十二轮通过。加入返回后帧等待，out/local/browser-ui-20270102-003540/ 八轮定向导航通过，98.4秒、706帧、502条输入、20个登记客体PID退出。该定向runner省略桌面切换及严格历史位置检查，**它不能替代正式全场景回归**。原始轨迹、临时委托代码和构建脚本仅在ignored out/input-navigation/，不进入产品。

Chromium瓦片预算警告在成功轮和失败轮都存在，本轮未证明它与点击失效同因，未扩大32槽/64MiB窗口池。原有HTTPS、文字输入、熄屏及全部服务本轮没有重复验收。

## 生产版本复核及现场恢复

撤回临时bootstrap后执行正式脚本：

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 3

out/local/browser-ui-20270102-003815/ 的三轮网页计数/双滑动/第二页/BACK、严格历史位置、客体HOME→Fossify→最近任务恢复同一task/document均通过。最后手机HOME恢复段失败：日志额外出现夹具未发送的BACK（seq230）及多组非夹具坐标触摸，浏览器moveTaskToBack、客体HOME恢复；随后计数点击无回执。不能记为整轮成功，额外输入的来源没有确定。

因此只补一轮恢复检查，没有重复全部三轮：

    python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --persistent --host-resume --rounds 1

最终 out/local/browser-ui-20270102-004353/，退出0，52.8秒、305帧、80条连续输入全部accepted、21个登记客体PID退出；单轮完整桌面切换和手机HOME后台6秒返回通过。恢复回执0.448秒，同21PID/document，runtime-prepare不变；这不是冷启动耗时。峰值19/32槽、该峰值31,795,456B，64MiB预算不变，全部codec退出ok=1，无FATAL/ANR。prepare240ms/stage162ms、复用785项，仅写131072B属性区；三份导入APK retained。上述两次正式运行须分别计数，不能拼成一次“三轮加恢复全部成功”。

本次会话宿主APK安装0次、完整ZIP上传0次。撤上轮诊断71,748B、新诊断126,345B、最终撤回71,748B，尾部上传合计269,841B。系统恢复 out/zygote-hooks/candidate/system.zip：

- ZIP 277,403,716B，SHA256 cdcc726f9b4b8879b3d83aa21eeb66fccae32e34a963da858650520b26a91427；
- b-test/data/bootstrap.jar 51,540B，SHA256 8152ec2ee8f44f3f021916ef1fd9c46a09e238933b2db807f5c8628d4a511a84；
- system/vendor 两份Binder SHA256仍为2eeec11cd27f37d27637335e8c40f46b00db5e270fefbe7b92f2d21e3829ebb3。

独立复核 out/input-navigation/final-checks-20270102.json：正常b已恢复，packages.xml SHA/inode/mtime与运行前一致；UID10227零进程，无备份目录、锁、观察标记或临时delta；本轮forward18766、reverse18765均无残留。正常b的旧runtime保留，不拿b-test载荷覆盖其数据。

所有手机操作仅本包/data，无su，不触碰宿主system/vendor。保留-Xint、关闭JIT与显式核心boot image。下一步若再次出现滑动后第二页无响应，优先抓该次输入的renderer抑制/首绘状态，不把本轮返回后计数失败当作同因证明，也不继续盲调Binder传输。

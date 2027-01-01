# 浏览器与完整桌面连续切换

在已安装的 ColorFade 候选上完成四轮真实浏览器连续使用，保留桌面壁纸、SystemUI 三键、任务快照和转场。没有更新宿主 APK 或系统 ZIP，没有修改运行层；本轮新增可复跑的浏览器/桌面集成检查。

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

原始DOM、截图、进程域及日志保留在上述忽略目录，不入库。本轮只证明约两分钟的四轮连续使用，没有重跑HTTPS、输入法、熄屏恢复或全部系统服务检查，也不证明长时间无泄漏。WebView provider与未替换系统组件仍来自兼容样本；KeyChain/下载等旧缺口与独立Linux身份隔离仍未解决。下一步围绕普通持久会话的首次启动/再次启动与后台恢复定位剩余体验问题，避免重复安装和反复全量写入。

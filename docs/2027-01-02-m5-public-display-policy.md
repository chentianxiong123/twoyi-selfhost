# 公开显示、电源与锁屏策略

承接[公开窗口管理](2027-01-02-m5-public-window-management.md)，将以下完整类族
原样切换到固定公开 QPR3 services.jar，共124类、1255方法，移除旧124类：

- LocalDisplayAdapter：14类，删除两仪cutout/corner_radius属性解析，使用公开资源策略。
- PhoneWindowManager：41类。
- PowerManagerService：39类。
- DreamManagerService：20类。
- policy.keyguard完整包：10类，与公开PhoneWindowManager构造函数配套。

后三组服务不再读取ro.twoyi.host_managed_display。display33.py接入services33.py，
ProcessDex增加完整类集合、私有依赖和被移除成员的外部引用检查，生成classes14.dex。
公开源仍由framework33.py固定摘要；无需编译AOSP镜像。自研SF/HWC、输入和电源JNI
边界继续承接，客体请求不控制宿主休眠。

仅一次32.6秒普通untrusted_app真机短测通过：桌面→原版Fossify计算器→HOME→
最近任务列出task6→恢复同一任务→BACK→宿主退出，222帧、9条输入，18个客体PID
全部回收；SystemUI仅启动一次，无FATAL/ANR或codec拒绝。截图已检查，未重跑浏览器
和熄屏长测。日志与复现脚本在忽略目录gfxprobe/out/public-display/。

边界：当前样本SystemUI未声明com.android.systemui.keyguard.KeyguardService，
公开代理bind失败后走平台的无服务回退。本轮替换的是服务侧代码，不代表锁屏认证
已实现。SystemUI仍有BringupCoreUi/WallpaperBootGate等定制和minimal属性依赖，
下一步主攻公开SystemUI及匹配资源/服务能力，不能直接删除兼容属性。

0次APK安装、0次完整ZIP上传；仅尾部上传7,719,296B，正常files/b的packages.xml
摘要与inode/mtime保持原值。手机仅操作本包/data，无su。首次部署前发现宿主缓存
进程，未写ZIP，停止本包后才执行增量更新。

当前系统gfxprobe/out/public-display/system.zip，313,686,400B，SHA256：
e9621a0138e310b6f5c2e96300a618bc187ff6665dca7e59497030bee0d06ae3。
services.jar：94b19ce86a70fa283971e3727b8d2e78a9f9d221003df5dcd438112319154d3d。
来源清单：bd1b82ba762da0531fedf79260ccf7ec42ffa1c3a7d097c729364c4fea2e7f20。
宿主仍gfxprobe/out/merged-post/host/container.apk；旧默认ZIP未覆盖，runner继续
使用--staged。部署脚本有固定基线和回滚，不可跨版本盲目复用。

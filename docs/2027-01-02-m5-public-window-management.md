# 公开窗口与任务管理整包替换

`com.android.server.wm` 整包切到固定公开 QPR3 services.jar：原样使用
1265 类、10982 方法，实际移除旧 1268 类。删除 HostMessenger、其合成类和
TwoyiBootCompletionPolicy，ActivityRecord 不再向 TWOYI_SOCK 发送开机通知；
开机完成仍由已有公开 AMS/UserController 广播链处理。窗口、任务、焦点、
系统栏边距与转场均使用该公开版本，不保留混用旧 WindowState/DisplayPolicy。

`window33.py` 接入 services33.py；ProcessDex 校验完整类集合、移除成员的外部
引用和私有依赖。公开来源仍由 framework33.py 固定摘要，无需编译 AOSP 镜像。
本轮没有修改 loader、Binder、图形桥或宿主 APK。

真机普通 untrusted_app/UID10227：桌面、状态栏、三键导航、原版 Fossify 菜单、
设置页和返回正常，7+8=15 已写入真实应用数据库。旧 system_ui 检查随后因只认
旧 FINISH 命令而退出1；已有日志确认实际使用合并 POST，已修正断言兼容两者，
并新增 --desktop 参数。不是应用崩溃，也不把该脚本整轮记作通过。

补充任务检查最终35.1秒通过：HOME → 最近任务列出 task=6 → 恢复同一任务
→ BACK → 宿主退出，232帧、9条输入，18个客体PID全部回收，无FATAL/ANR。
补测首次启动因未清旧presents日志而过早检查宿主焦点中断，修正准备流程后通过；
没有重跑浏览器或完整服务回归。原始记录在忽略目录 out/public-window。

0次宿主APK安装，0次完整ZIP上传；尾部更新7,698,169B，只变services.jar和来源
清单。当前系统 out/public-window/system.zip，SHA256
03593a18d3f50e56d63b83c1745b6be37a32843a6b6b310997b31831dd3bc656。
services.jar SHA256 c657a3174acf3cb370a05560c2b4f25371c73ed9e6848128af6d5380e99112e7。
宿主仍 out/merged-post/host/container.apk；旧默认ZIP尚未覆盖，runner继续用--staged。
正常files/b的packages.xml摘要、inode、mtime保持原值；手机只写本包/data，无su。

剩余显示相关样本定制仍包括LocalDisplayAdapter、PhoneWindowManager/Keyguard、
PowerManagerService和DreamManagerService；SystemUI与资源也未切成公开组合。
因此本轮消除的是私有窗口管理/宿主通知链，不代表整个镜像已经独立。

# Android 13 桌面检查点（2026-12-30）

当前普通应用域真机已显示原版 SystemUI、硬件绘制壁纸、状态栏和三键导航。
SystemServer 使用独立 GLES codec context 绘制任务转场；ImageReader 全零
crop 按完整缓冲处理，窗口 AHB 池按实际 stride 计入 64MiB 预算。

自研 HOME 按标准 NEW_TASK/RESET_TASK_IF_NEEDED 启动应用。真实 SystemUI
最近任务键连接自研 Recents，列出 Fossify task=6 和计算器 task=9；恢复
Fossify 后仍显示 7+8=15；关闭 task=9 后列表从两条变为一条。原始现场保存在
忽略目录 gfxprobe/out/local/desktop-20261230/。

已完成构建与上机；尚未完成最终整轮自动验收。通知面板仅确认展开 header，
不宣称通知内容与全部快捷设置可用；最近任务无预览卡片，分屏/手势/助手未实现。
旧 system_ui.py 的坐标和图像假设尚需适配，不能声称本轮完整旧回归通过。

## 后续替换方向

用户明确约束：**本项目自己绝不编译 AOSP 镜像**。先在当前可用底座逐项
替换两仪专用接口，每项保留可回退对照，稳定以后才尝试有对应公开源码和
可追溯构建的现成 Android lite 镜像；当前未选定或验证任何替代镜像。

优先尝试自研客体 DNS 库和独立通信端点，接替 libc 的两仪 DNS 通道。
这只替换解析路径，不等于替换整个 libc。Binder/HIDL socket 引擎和镜像
Framework/ART 仍为实际依赖；最难的后续替换是 Binder 对象/FD/死亡通知/
调用身份等完整语义。图形桥继续自研并复用公开 gfxstream。

手机写入只在宿主应用私有 /data，绝不触碰宿主 system/vendor，不用 su，
不改其他应用或宿主设置；loader/假根线保持独立。

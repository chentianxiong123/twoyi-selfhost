# 公开系统应用与容器设备配置

默认系统的两仪样本负载 **47 → 6**。8 个系统 APK 全部取自同一固定公开 Android 13 QPR3 GSI，原包与公开包的 APK 签名证书一致，两个 APEX 内的应用保留原安装路径。另替换 18 个 vendor 接口及辅助库、2 个 i18n APEX 依赖和 `libmedia_helper.so`。Platform 版 `libmedia_helper.so` 缺 3 个符号；本轮选用公开 VNDK 副本，其 SONAME、依赖和原版相同，原版导出都能找到，未增加动态未定义符号。

设备 VINTF 由本项目声明已提供的 allocator、composer、mapper、configstore 和 sensors；移除 8 个旧 vendor 分片。`task_profiles.json` 切到内容相同的公开平台配置，vendor 重复签名规则及空的 system_ext 规则已去掉。默认生成不再遍历样本的应用、证书、权限、sysconfig、compatconfig 或 VINTF 目录；只为剩余输入解析样本路径。影像的原生库静态筛选不能证明所有服务或 HAL 场景都已运行验证。

唯一一轮真机桌面/浏览器/计算器/最近任务通过：48.4 秒，324 帧、71 条接受输入、23 个客体 PID 回收。展开校验 711 项，新设备清单存在且 10 个旧配置均已删除。只上传 13,259,876 B ZIP 尾部，无 APK 重装；正常 `files/b` 包数据库摘要、inode、mtime 不变，宿主应用 UID 无余留进程，未碰手机 system/vendor，只写本应用 `/data`。证据目录 `gfxprobe/out/local/browser-ui-20270102-155928/`。

当前系统 `gfxprobe/out/public-profile/system.zip`，SHA256 `20435743fd6c0c2348ce30fdf2f2e523d2776d126867e883487e508c17204ea9`。宿主仍为 `gfxprobe/out/public-equivalent/host/container.apk`。回退基线在 `gfxprobe/out/public-platform/system.zip`。

剩余两类输入列在 [reference-inputs.sha256](../gfxprobe/tests/local_sf/reference-inputs.sha256)：4 个图形 HIDL 入口及实现文件（allocator 2.0 服务和实现、composer 2.1 服务、mapper 2.1 实现），以及 APEX 清单和 linker 命名空间配置。自研 gralloc、HWC 和图形协议保持原路径。Android 13 的公开 allocator 2.0 与 composer 2.1 构建描述已有相同的直接依赖组，值得以固定公开源尝试单组件替换；SDK 模拟器预编译件使用更新的 HIDL 版本，不能直接代换。整套构建也仍要核对以样本作为链接目录的编译脚本，尚未达到无样本构建。

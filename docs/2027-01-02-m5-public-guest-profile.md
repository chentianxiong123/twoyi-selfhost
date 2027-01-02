# 公开系统应用与容器设备配置

默认系统的两仪样本负载 **47 → 6**。8 个系统 APK 全部取自同一固定公开 Android 13 QPR3 GSI，原包与公开包的 APK 签名证书一致，两个 APEX 内的应用保留原安装路径。另替换 18 个 vendor 接口及辅助库、2 个 i18n APEX 依赖和 `libmedia_helper.so`。Platform 版 `libmedia_helper.so` 缺 3 个符号；本轮选用公开 VNDK 副本，其 SONAME、依赖和原版相同，原版导出都能找到，未增加动态未定义符号。

设备 VINTF 由本项目声明已提供的 allocator、composer、mapper、configstore 和 sensors；移除 8 个旧 vendor 分片。`task_profiles.json` 切到内容相同的公开平台配置，vendor 重复签名规则及空的 system_ext 规则已去掉。默认生成不再遍历样本的应用、证书、权限、sysconfig、compatconfig 或 VINTF 目录；只为剩余输入解析样本路径。影像的原生库静态筛选不能证明所有服务或 HAL 场景都已运行验证。

唯一一轮真机桌面/浏览器/计算器/最近任务通过：48.4 秒，324 帧、71 条接受输入、23 个客体 PID 回收。展开校验 711 项，新设备清单存在且 10 个旧配置均已删除。只上传 13,259,876 B ZIP 尾部，无 APK 重装；正常 `files/b` 包数据库摘要、inode、mtime 不变，宿主应用 UID 无余留进程，未碰手机 system/vendor，只写本应用 `/data`。证据目录 `gfxprobe/out/local/browser-ui-20270102-155928/`。

当前回退基线仍为 `gfxprobe/out/public-profile/system.zip`，SHA256
`20435743fd6c0c2348ce30fdf2f2e523d2776d126867e883487e508c17204ea9`。本轮另外生成
`gfxprobe/out/public-profile/public-hals-system.zip`，SHA256
`3840aef74ba5e5480f6c494f7879b362b120df2ae17fb2cda9a42b279bfb2a63`，仅把四个图形
HIDL 入口替换为固定公开源码构建物。宿主仍为 `gfxprobe/out/public-equivalent/host/container.apk`。
回退基线在 `gfxprobe/out/public-platform/system.zip`。

## 公开 HIDL 替换里程碑

`tests/build_public_hals.sh` 固定 LineageOS Android 13 hardware/interfaces 提交
`91fa300c9e17925cd9e6a422f2590eb475d695a0`，使用本机 NDK 28.2 与已缓存的 VNDK
33/30 头文件独立编译：allocator 2.0 service/impl、composer 2.1 service、mapper
2.0 impl-2.1。四个输出合计约 240 KiB；composer 外壳依赖 Android 公开资源库，
运行时继续加载本项目的 `gralloc.default.so` 和 `hwcomposer.default.so`，没有引入
两仪图形后端。

验证结果：Debian CPU/QEMU 的 `run_hidl.py --window --public-hals` 通过 4 帧、原始
inode、BufferQueue、Composer FMQ；随后手机 `192.168.31.124:5555` 只更新应用私有
`files/local-system.zip`，未安装 APK、未写 system/vendor。`browser_ui.py --rounds 1`
通过浏览器点击/滚动/计算器/最近任务：50.2 秒、337 帧、71 条输入、23 个客体 PID
回收，`normal_packages_unchanged=true`，无残留宿主 UID 进程。证据目录为
`gfxprobe/out/local/browser-ui-20270102-194827/`。手机当前保留该候选 ZIP，基线 ZIP
仍在本机可直接回退。

剩余两类输入列在 [reference-inputs.sha256](../gfxprobe/tests/local_sf/reference-inputs.sha256)：
当前只剩 `apex-info-list.xml` 与 `linkerconfig/ld.config.txt` 两个配置路径。四个图形
HIDL 入口已由上述公开源码构建物替换；自研 gralloc、HWC 和图形协议保持原路径。
整套构建仍需把这两个配置改为公开生成/明确自建来源，并继续核对以样本作为链接目录
的脚本，之后才可称为无样本根目录构建。

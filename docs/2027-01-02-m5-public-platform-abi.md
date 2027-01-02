# 公开 Android 13 原生库与构建属性

固定的 Android 13 QPR3 GSI 取代 123 个样本动态库和 framework 兼容配置。生成属性改用同一公开包的 `build.prop`，输入法特征改用仓库配置，移除只涉及未打包应用的旧 boot receiver 名单。保留 `ro.hardware=twoyi` 供尚未替换的兼容 HAL 使用。

默认产物的 781 项负载输入由 687 项公开输入、47 项本地产物、47 项样本输入组成。样本路径 **173 → 47**：23 个库、2 个 HAL 服务、8 个 APK、14 个配置。没有样本 JAR 或 `build.prop` 输入，目录发现仍使用样本元数据。原生筛选比较 SONAME、`DT_NEEDED` 和现有 ELF 动态符号引用，不等于所有 ABI 或动态查找场景得到验证。`libmedia_helper.so` 仍留在清单内，公开版本少了 3 个可能被用到的符号。

真机在普通应用域仅跑一轮桌面、浏览器、计算器和最近任务，49.8 秒通过，339 帧、70 条接受输入、23 个客体 PID 回收。展开路径验签 681 项，旧接收器配置已删除。正常 `files/b` 的包数据库摘要、inode 和 mtime 不变，宿主应用 UID 无余留进程。未重装 APK，只传输 9,421,424 B ZIP 尾部；全程只写应用自己的 `/data`。

系统包 `gfxprobe/out/public-platform/system.zip`，SHA256 `879712e66c3ca47546981730215b34401086d790495914b91e129f7e0d4bea5d`。宿主仍为 `gfxprobe/out/public-equivalent/host/container.apk`。验证目录 `gfxprobe/out/local/browser-ui-20270102-154414/`。上一已验证系统包在 `gfxprobe/out/public-java/system.zip`。

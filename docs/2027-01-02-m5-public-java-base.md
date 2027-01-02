# 五个混合 JAR 切换到公开底包

默认系统不再从两仪镜像读取 JAR。三个网络 framework JAR 直接使用固定 Google QPR3 GSI 中的原件；`services.jar` 和 `service-connectivity.jar` 从完整公开底包生成，保留已有容器适配。Wi-Fi 生成器也移除了只用于历史比对的两次样本 JAR 读取。

- `services.jar` 保留现有存储、SystemServer、进程、媒体等适配，未选中的类同样来自公开底包。
- `service-connectivity.jar` 用自研初始化器和 Binder 适配发布 connectivity、netstats、tethering。样本里的两个 TwoyiValidation 类不再打包；不新增宿主网络控制或流量计量功能。
- 三个网络 framework JAR 与公开原件摘要一致。两个生成服务 JAR 分别有 11,770 和 1,789 个定义类，检查未发现重复定义或两仪类引用。

剩余样本负载 **173 项**（146 个动态库、2 个服务程序、8 个 APK、17 个配置），混合 JAR **5 → 0**。构建仍读取样本 build.prop，并依赖若干旧目录元数据。173 是输入路径数，不是私有实现数。

完整重建包：`gfxprobe/out/public-java/rebuilt.zip`，312,981,668 B，SHA256 `bb967de4dee55b81513a052df531fccf5c73bebb61699660ac3d057182364132`。部署包 `gfxprobe/out/public-java/system.zip` 保留原属性区及初始设置，只更新 5 个 JAR 和 5 份来源记录，SHA256 `747dce8c6ce49188279baac37764e5f22c93b48d53eadf62c16825e60692d4ed`。宿主仍为 public-equivalent 版。

真机只上传 **9,018,410 B** ZIP 尾部，无 APK 重装。普通 untrusted_app / UID10227 下运行一次 `browser_ui.py --rounds 1`：53.2 秒内完成实际浏览器 JS、滚动、翻页、返回、HOME、计算器及最近任务恢复；347 帧、78 条输入全部接受、23 个客体 PID 全部回收。核对 557 项展开文件摘要，无 fatal/ANR 或 codec 拒绝。正常 `files/b` 的 packages.xml 摘要、inode、mtime 不变，结束时宿主 UID 零进程。只写本包 /data，无 su。验证目录 `gfxprobe/out/local/browser-ui-20270102-152255/`。

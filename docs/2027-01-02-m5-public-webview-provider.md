# WebView provider 与平台绘制支持库公开替换

承接[公开 SystemUI 与媒体服务](2027-01-02-m5-public-systemui-media.md)，
默认打包现在从固定 Google QPR3 GSI 取得完整 WebView APK、RELRO 加载器和
平台绘制支持库，不再从两仪参考目录取得这三项。真机一次定点浏览器/桌面检查通过。

## 替换范围

沿用 framework33.py 已固定的公开 QPR3 GSI，归档 SHA256
`66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905`。
不挂载镜像，不编译 AOSP，不改 APK 或签名。

| 打包路径 | 公开文件 SHA256 | 与原样本的关系 |
|---|---|---|
| product/app/webview/webview.apk | `24c965d3cd72b81bbd0211ca549ca3c5e555e4dbf6fa7b1c3459ddf3d5bc0961` | 完整公开 APK，181,611,176B |
| system/lib64/libwebviewchromium_loader.so | `4aa7fe6b39eb3e243a160a0af062c8d321e342ca7a0a7f3291cdb5018d211fe8` | 原本字节相同，本轮固定公开来源 |
| system/lib64/libwebviewchromium_plat_support.so | `fca2914eb18f72682c4cf8d42b556865c0dd6b0ef8cbc36974af51a212125ebb` | 内容不同，实际替换 |

逐项比较两个 APK 的解压内容：原包 2073 项，公开包 2077 项；差别只有新增
4 个 armeabi-v7a 原生库及 META-INF 签名清单。Java、资源、4 个 arm64 库均相同。
两者都是 com.android.webview 109.0.5414.123 / versionCode 541412303，签名验证通过，
证书摘要同为 `a40da80a59d170caa950cf15c18c454d47a39b26989d8b640ecd745ba71bf5dc`。
因此不能把这一步描述为重写或升级 Chromium，也不能把原内核说成两仪私有实现。

保留公开包内的 32 位载荷以保持原始字节与签名；客体仍只声明 arm64，打包器仅提取
4 个 arm64 库。本轮未新增 32 位运行时。原生依赖闭包沿用现有公开 HWUI/JNI 与
客体图形桥；主机 WebView 不参与。pack.py 现在要求 provider 已由 framework33
提供，禁止悄悄回退参考 APK；system runner 的摘要检查自动覆盖新增三项。

## 一次真机定点检查

使用原宿主 APK、现有图形桥，marble / Android 13 普通 untrusted_app，UID10227。
执行 browser_ui.py 一轮：真实 JS 点击、两次滚动、第二页、BACK 恢复滚动位置、
客体 HOME、原版 Fossify 计算器、最近任务恢复同一浏览器 task6 与原 document、
宿主退出。51.3 秒退出 0，348 帧、67 条输入全部接受，23 个登记客体 PID 全回收。
窗口峰值 19/32，峰值日志对应 retained=31,795,456B，64MiB 预算未改。
无 FATAL/ANR 或 codec 拒绝/失败，已查看恢复后的中文页面截图。

这是整轮时长，不是启动时间。单次首次 DOM 13.063 秒包含隔离测试准备与应用导入，
不与旧持久启动数字比较，也不声称性能提升。仍有既有 UsageStats、音频等未支持
能力日志；本轮没有重跑 HTTPS、中文输入、手机 HOME 恢复或长时稳定性。

只上传一次 90,911,706B ZIP 尾部，无宿主 APK 安装或全 ZIP 上传。解压准备复用
784 项，写 4 项共 181,762,736B，stage1086ms/prepare1135ms；包含完整 APK、
平台支持库、属性区等，未重写那四个相同的 arm64 库。正常 files/b 的 packages.xml
SHA256 `bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24`
及 inode/mtime `2839526:1798624222` 不变。结束 UID10227 零进程，无临时锁或端口残留。
所有手机写入仅本包 /data，无 su，无 system/vendor 分区改动。

## 当前现场与复现

- 手机 ZIP 与 gfxprobe/out/public-webview/system.zip 相同，452,547,546B，
  SHA256 `a73436840359c44ac47d11835afb0620317f909fe7822036f9653e28109259d1`。
- 宿主仍为 gfxprobe/out/merged-post/host/container.apk；services.jar/bootstrap.jar
  未改。手机提取目录中的 APK、两加载库及四个 arm64 库已逐项核对摘要。
- 一次运行的日志、DOM、域与截图：gfxprobe/out/local/browser-ui-20270102-134141/。
  构建、差异与回退脚本：gfxprobe/out/public-webview/。二进制及原始日志不入库。
- 复现公开提取：`python3 gfxprobe/tests/local_sf/framework33.py`。
- 复现定点交互：`python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --rounds 1`。
  此命令使用现有载荷，不安装宿主；system runner 继续用 --staged。

默认完整打包也已通过：

```sh
JAVA_TOOL_OPTIONS=-Xmx384m python3 gfxprobe/tests/local_sf/pack.py \
  /home/a1/android-container-reference/guest13/erofs_out \
  --system --core-boot-image --output gfxprobe/out/public-webview/rebuilt/system.zip
```

重建结果 782 个输入文件、312,682,607B，与已部署 ZIP 路径和全部运行代码相同；
仅属性区布局及初始 Settings XML 编码/行 ID 不同，已核对属性和设置值一致。
另通过 Python 语法及差异检查；未为这次电脑重建再次启动或上传手机。

整个 Android 系统仍未独立：其他启动类路径 JAR、未选服务和部分原生组件/HAL
仍来自参考样本；音频后端、Keystore/KeyChain/downloads 和独立 Linux UID 仍缺。
后续继续按完整组件替换，不重复已通过的长浏览器回归。

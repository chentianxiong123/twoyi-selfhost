# 两仪公开页面的版本代际与启动速度声明

检索日期：2026-12-11。本文记录公开页面的产品声明，不把它们当作本项目独立实测或源码证明。

## 官方产品页 `https://twoyi.app/zh/`

- 页面宣称 iOS 版在 iPad mini (A17 Pro) 的 6 次测量为 1.68–1.74 秒；同时称 Android 首次准备系统约 1 分钟，后续约 1 秒到桌面。页面没有公开完整测量步骤、Android 测试设备、冷/热缓存状态或进程是否驻留。
- 页面将 iOS 执行路径描述为：系统代码构建时 AOT 翻译成 ARM64 指令，其余代码由解释器执行；运行时直接提供 Android 所需的 Linux 内核接口。
- 页面将 Android 路径单独描述为“系统进程直接运行在手机 CPU 上、没有整机模拟”，没有明确声称 Android 版也使用 iOS 那套 AOT 翻译器。
- 页面把浏览器版称作同一运行时编译成 WebAssembly，首次访问下载系统、之后使用缓存；刷新后数据不保留。

## 官方浏览器演示页 `https://run.twoyi.app/`

- 页面写明目标系统为 AOSP 13 arm64，ARM64 指令在 WebAssembly 中执行，每个 guest 线程使用一个 Web Worker，OpenGL ES 经 WebGL2 提交到 GPU。
- 页面称每次运行都会从 ROM seed 启动一个 fresh runtime；首次启动需下载约 500 MB。
- 页面称“同一引擎”用于 iPhone/iPad，Android 13 启动约 3 秒。该页面谈的是浏览器与 iOS 的关系，不能据此推出 Android App 版、旧版 Android 8.1 的内部 loader 相同。

## 作者账号镜像线索（未从 X 原站复核）

`https://nitter.gq/weishu1024/status/2127235958743703555` 显示账号 `@weishu1024` 于 2026-11-30 称浏览器 Android 首次启动曾约 30 秒，后来做到约 1 秒；回复提到首开仍慢、原本目标是 iOS AOT 后改为 WASM，并称没有使用 Linux kernel、另写 custom guest kernel。原始 X URL `https://x.com/weishu1024/status/2127235958743703555` 本次抓取不可用。故这一段是账号镜像的二手呈现，作为线索，不作为已核验原始作者发言。

## 官方下载版本入口（只查元数据，没有下载 APK）

- `https://twoyi.app/android/` 的 HTML 用 meta refresh 指向 `https://twoyi.ai/download`；对后者发 HEAD 得到 HTTP 302，`Location` 为 `https://dl.twoyi.ai/twoyi_0.7.5-11131322.apk`。APK URL 返回 HTTP 200、`Content-Length: 221241766`、`Last-Modified: Fri, 13 Nov 2026 05:30:53 GMT`。
- 【已证，Range 读取+本机 aapt2】只从 ZIP 读取了 6,929,846 bytes（约 6.93 MB）的中央目录和目标压缩成员，没有把整个 APK 下载到磁盘。`AndroidManifest.xml` 显示 `package=io.twoyi`、`versionName=0.7.5-11131322`、`versionCode=10375`、`minSdk=27`、`targetSdk=36`。
- 【已证，核心成员逐字节摘要一致】当前官方 APK 中 `classes.dex`、`lib/arm64-v8a/libloader.so`、`lib/arm64-v8a/libtwoyi.so` 的 SHA-256 分别为 `05fde6b0abe42b5841cacecb6dccd01bf9496c82a7198a34bc4246b941757b3d`、`666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106`、`5169a972d6741ace5a9445bde5b3fb4c2f8c06cc4fb1c0cada9f46371c349c72`，都与旧样本记录相同。复跑脚本：[range-verify-official-apk.py](range-verify-official-apk.py)。
- 【未验证】只比对了三个核心成员，没有对全部 221 MB APK 做整包哈希，因此不能说容器文件、签名或所有资源与旧样本字节级相同；也没有验证官网首页列出的 guest Android 13/17 可否在该 APK 实际启动。现有证据足以确认其 manifest 仍报 0.7.5 且核心 dex/loader/宿主库与已分析样本一致，但不能把版本号推成整包完全相同。
- 同日读取官方 `https://twoyi.app/ios/source.json` 显示 iOS 当前项 `1.5.1`、build `977`、日期 `2026-12-07`，下载 URL 为 `.ipa`。这是独立 iOS 版本线，不可拿来替代 Android APK 版本。

## 对自研路线的限制性结论

【已证，发布者声明】当前公开材料至少涉及三种平台描述：旧 Android App/guest 并行启动优化、iOS 的构建期 AOT 与解释器、浏览器的 WASM 与 Web Worker。

【推断】在 Android arm64 宿主上，若 guest 原生 ARM64 代码直接运行，AOT 不是消除整机模拟开销的必要条件；启动工作应先测量 ROM 准备与解包、进程 spawn、init/system service、默认显示器、zygote、system_server、Launcher 首帧和 Agent ready。iOS 上避免 JIT 的 AOT 技术可以借鉴其构建流水线思路，但不能作为 Android 版约 1 秒启动的已证原因。

【未验证】公开页面没有说明当前 Android 版实现的具体 guest loader、图形桥、系统服务省略/并行策略，也没有提供可独立复现的启动 trace。旧版 2022 年的三秒说法来自作者文章转载，称对 system_server、SystemUI、Launcher 做定制和并行化；不能用它解释 2026 年各平台实现。

> **仓库说明（2026-12-25）**
>
> 本仓库原名 `HomeSense`（智能家居 Agent 系统，2026-04 开发，216 文件 / 9 提交）。
> 2026-12-25 起内容切换为**安卓容器**项目，原代码完整归档在 `archive/v0-2026-04` 分支。
> 仓库已更名为 `twoyi-selfhost`。
>
> ---

# twoyi-selfhost

**2027-01-02 当前：** [SystemUI独立预编译与冷启动](docs/2027-01-02-m5-systemui-dexpreopt.md)。SystemUI公开ART独立预编译已在手机普通应用域加载（执行映射已确认），两轮网页/桌面通过。第二轮framework 3.879秒、首次DOM 6.434秒；前版参考4.562/7.115秒，首轮含迁移为4.526/7.439秒，有限对照不宣称稳定收益。构建显式加 --precompile-systemui，2线程/384MiB堆，首次约65秒、支持缓存，不编整套AOSP、不在手机编译。当前系统 out/dexpreopt/deployed.zip（dd0de083…f3e6bd），宿主仍 startup-system/final/container.apk；无重装，仅传约14MB尾部，正常b已恢复，仅本包/data、无su。下一步集中framework/SystemServer执行开销。

**2027-01-02 当前：** [公开 SurfaceFlinger、libgui、libui 真机接通](docs/2027-01-02-m5-public-surfaceflinger.md)。图形三项实际替换为公开QPR3，另150个库切公开来源（91字节相同、59仅build-id不同）。一次66.6秒网页/桌面定点运行通过，361帧/70输入/23PID回收；完整打包和315路径摘要检查通过。仅6.7MB尾部更新，零APK安装、正常数据保留。手机系统out/public-native/system.zip（83f83414…d2026）、宿主仍merged-post；未选服务和部分native/HAL仍依赖样本。

**2027-01-02 前轮：** [启动与共享 Java 库统一公开来源](docs/2027-01-02-m5-public-classpath.md)。35个JAR和29份classpath片段改从固定公开QPR3提取，禁止JAR静默回退参考目录。一次完整打包通过，788个解压条目与上一轮重建完全相同，手机零上传/安装/运行。services.jar未选类和部分native/HAL仍依赖样本；下一步转原生组件。手机仍public-webview系统包、merged-post宿主。

**2027-01-02 前轮：** [公开 WebView provider 与平台绘制支持库](docs/2027-01-02-m5-public-webview-provider.md)。默认打包切到固定 Google QPR3 完整 APK、RELRO 加载器及平台绘制支持库；内核仍为109，原包的Java/arm64内核本来就是相同公开实现。一轮51.3秒真机网页点击/滚动/翻页/BACK、HOME、计算器及原任务恢复通过，348帧、67输入、23PID回收。零宿主APK安装，正常数据保留。当前系统out/public-webview/system.zip（a7343684…9259d1），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开SystemUI与媒体服务](docs/2027-01-02-m5-public-systemui-media.md)。公开SystemUI原包与媒体服务已接通：完整媒体包194类换为公开QPR3；真实媒体会话/回调/释放通过。最终43.9秒真机桌面/计算器/HOME/最近任务恢复/退出通过，273帧、19PID回收。新数据默认无锁屏，声音输出仍缺。去掉5项ro.twoyi.*属性，0次APK安装，正常数据保留。当前系统out/public-media/final/system.zip（1a031ddf…e16df），宿主仍merged-post版；仅本包/data，无su。

**2027-01-02 前轮：** [公开框架资源与SystemUI启动缺口](docs/2027-01-02-m5-public-framework-resources.md)。公开framework-res.apk已默认替换，12,336个资源ID一致；去掉两仪默认浏览器配置。一次33.3秒真机桌面/计算器/HOME/最近任务恢复/退出通过，242帧，19PID回收，无APK重装、正常数据保留。当前系统out/public-res/system.zip（2e9911f9…fccb3），宿主仍merged-post版。公开SystemUI整包试跑被缺失media_router服务阻断，失败候选已撤回；下一步补真实媒体服务依赖，SystemUI尚未替换。手机仅本包/data，无su。

**2027-01-02 前轮：** [公开显示、电源与锁屏策略](docs/2027-01-02-m5-public-display-policy.md)。公开显示、电源与锁屏策略124类/1255方法已原样切到固定公开QPR3；删除显示几何属性解析和host_managed_display分支。一次32.6秒真机短测通过桌面/计算器/HOME/最近任务恢复/退出，222帧，18PID回收。未重装APK，仅上传7,719,296B，正常数据保留，手机仅本包/data、无su。当前系统out/public-display/system.zip（e9621a01…d06ae3），宿主仍merged-post版。SystemUI未声明KeyguardService，本轮未实现锁屏认证；下一主攻公开SystemUI与匹配资源，整体镜像尚未独立。

**2027-01-02 前轮：** [公开待机、电池与同步服务](docs/2027-01-02-m5-public-power-sync.md)。待机/电池/同步三组完整类族共199类、1244公开方法原样替换，services.jar旧降级开关读取3→0；兼容SystemUI仍读取，属性暂保留。仅一次47.9秒离屏实测通过三服务查询和真实联网任务，70帧、无APK安装；正常数据保留，仅本包/data，无su。当前系统out/public-power/system.zip（12e279ff…ad420），宿主仍merged-post版。下一主攻窗口管理/系统界面剩余定制，公开镜像独立与通用应用兼容尚未完成。

**2027-01-02 前轮：** [公开任务调度网络约束替换](docs/2027-01-02-m5-public-job-network.md)。任务调度网络控制整组10类/87方法切到公开QPR3，移除两仪无网络降级分支；旧兼容位直接读取类4→3。仅一次47.6秒定向真机运行通过：联网任务实际执行、不可用网络任务保持pending。无APK安装，尾部更新7,698,006B，正常数据保留。当前系统out/public-jobs/system.zip（ea19e3b6…bbd1a），宿主保持merged-post版；手机仅本包/data，无su，后续按改动短测。

**2027-01-02 前轮：** [窗口提交合并与浏览器连续使用](docs/2027-01-02-m5-window-post.md)。硬件绘制版本连续12轮网页/桌面及手机HOME恢复通过，未复现旧点击失效。新增按能力协商的APP_GPU_POST，提交/解绑往返4→2，GPU完成与身份/lease校验保留；改后仅一次58秒定向验证通过，实际264次POST。当前宿主out/merged-post/host/container.apk、系统out/merged-post/system.zip（50929dfb…09e3）；正常数据保留，仅本包/data，无su。后续按改动短测，无新故障不重复长回归。

前轮：[WebView真实硬件绘制](docs/2027-01-02-m5-webview-texture-images.md)。真实纹理 EGLImage 已打通 WebView 硬件绘制：201次OnDrawHardware、220次DrawAndSwap，196个瓦片样本硬预算25MiB。图像支持跨context与源资源删除后的保活，PID/start及lease检查保留。修复首轮8条GPU连接耗尽，上限有界调整为16，窗口仍32槽/64MiB。带观察三轮及撤观察后的生产三轮网页/桌面/手机HOME分别通过；最终736帧/221输入/21PID回收，正常数据保留。原偶发点击问题仍未宣称根治。当前宿主out/texture-image/host/container.apk，系统out/texture-image/final/system.zip（4c70b4fc…c311e98）；仅本包/data，无su。

前轮：[浏览器返回跳位与硬件绘制入口](docs/2027-01-02-m5-browser-scroll-anchor.md)。测试页文字增加 inline span，修正 Chromium 文字锚点返回时 -28px 跳位，严格位置断言保留。六轮带观察的完整联测通过；撤诊断后生产三轮网页/桌面切换及手机 HOME 恢复全部 exit0（732帧/226输入/21PID）。引擎未改，原偶发点击失效尚未确认根治。查到 WebView 硬件绘制要求 EGL_KHR_gl_texture_2D_image，当前仅支持原生缓冲图像源；下一步补真实纹理 EGLImage，不能只加扩展名。零APK安装/全ZIP上传，正常数据与生产载荷恢复，仅本包/data。

前轮：[Binder具体事务与Zygote缓存预热](docs/2027-01-01-m5-browser-desktop-stability.md#binder具体事务与zygote缓存预热)。补齐原生Zygote ICU/数字/日期缓存钩子，三轮真实浏览器/桌面/手机HOME回归通过：106秒、658帧、223输入、21PID退出。首次DOM6.442秒，参考6.341秒，未证明冷启动提速。具体Binder事务已分段，下一步转服务/UI初始化及偶发滑动后点击无导航；后者尚未根治。夹具增加页面帧稳定与真实touch观测，不重试输入。宿主零安装，本轮仅尾部上传323522B，原正常数据恢复、无进程/锁/reverse残留。当前系统out/zygote-hooks/candidate/system.zip（cdcc726f…6a91427），bootstrap8152ec2e…511a84；两份Binder库不变，诊断库已撤。宿主仍out/colorfade/host/container.apk，runner用--staged。仅本包/data，无su，绝不碰宿主system/vendor；-Xint/JIT关闭/显式核心镜像保留。

自研移动端运行层（Agent 原生 OS 方向）的工作仓库。参考 Twoyi 的启动机制，自研 loader、启动适配、图形与输入桥接。当前 Android 13 兼容样本来自两仪 iOS 1.5.1；本机只读副本为 `~/android-container-reference/guest13/erofs_out/`，日常手机开发不依赖 Debian 在线。

此前：[公开 WebView 更新服务13类已整体替换](docs/2027-01-01-m5-public-webview.md)，103方法原样；移除延迟RELRO定制，旧兼容位读取类5→4。DNS客户端已修复3秒过早放弃响应的问题。后续已公开替换WebView provider及加载库、SystemUI/资源；其他未选服务/HAL仍依赖兼容样本，客体Keystore等仍缺。

- **文档总导航：** [docs/README.md](docs/README.md)，包含从目标决策到 M5 的阅读顺序和证据目录。
- **手机唯一主入口：** `io.androidcontainer.localsf`（安卓容器 · 本机合成）。[真实系统桌面里程碑](docs/2026-12-29-m5-system-desktop.md) · [构建与复现](gfxprobe/README.md#android-13-真实系统桌面与输入2026-12-29) · [原图形专用模式的应用列表](gfxprobe/README.md#手机主入口一个-apk-与应用列表)。
- **当前阶段：M5，逐项替换兼容镜像私有组件。** [真实系统桌面](docs/2026-12-30-m5-full-desktop.md)、第三方应用、HWUI、浏览器 HTTPS 和中文输入已在手机普通应用域运行。默认系统包的[两份 Binder 与两份 HIDL](docs/2026-12-31-m5-platform-binder.md)已切换到公开实现。[Bionic、网络和 HWUI](docs/2026-12-31-m5-sdk33-runtime.md)、[ART、平台 JNI、图形配置](docs/2026-12-31-m5-art-framework.md)、[输入栈](docs/2026-12-31-m5-inputreader.md)和[系统服务 JNI](docs/2026-12-31-m5-platform-services.md)已切换。最新 [framework.jar 使用公开 QPR3 GSI 组件](docs/2026-12-31-m5-public-framework.md)。[公开SystemUI及资源](docs/2027-01-02-m5-public-systemui-media.md)已替换；[WebView provider 与加载库](docs/2027-01-02-m5-public-webview-provider.md)已固定公开来源；[其余启动与共享 JAR 已固定公开来源](docs/2027-01-02-m5-public-classpath.md)；[SurfaceFlinger/libgui/libui 及150个库已切公开来源](docs/2027-01-02-m5-public-surfaceflinger.md)；services.jar 未选类和剩余原生组件/HAL仍依赖兼容样本，客体进程共享宿主 Linux UID。
- 项目目标与硬约束：[交接书](docs/01-交接书-Agent原生OS.md)。资产位置：[资产索引](docs/00-资产位置索引.md)。

> 目录说明：本仓库是唯一聚合目录。原桌面路径
> `~/桌面/两仪Twoyi项目参考与分析` 现已是指向 `docs/` 的软链，旧文档里的绝对路径仍可用。
>
> 上游**整树与单文件源码摘录都不入库**：完整 checkout 与 AOSP/反编译/参考实现源码分别在
> `/mnt/shared/ref-project/twoyi/source-evidence/` 与 `/mnt/shared/ref-project/twoyi/docs-excerpts/`。
> 仓库内只保留指针 `docs/upstream-sources.md` 与逐文件校验 `docs/upstream-provenance/`；
> 旧的 `source-evidence/<dir>/...`、`web-evidence/.../<上游文件>` 路径按该说明映射到外部目录。
> 仅未入库的是 Python `__pycache__` 缓存与代码构建中间产物（见 `.gitignore`）。

## 开源与复现

本项目的原创安卓容器源代码与构建脚本采用 [Apache-2.0](LICENSE)。该许可不覆盖第三方代码、镜像、应用、字体、测试截图或历史 HomeSense 项目。引用的上游组件保留各自的许可与声明：[Binder](gfxprobe/binder/README.md)、[gfxstream 与依赖](gfxprobe/codec/README.md)、[Android SDK 组件与校验](docs/2026-12-31-m5-art-framework.md)。

仓库提供构建和适配源码，不分发 Android 系统镜像。当前完整桌面还要在本地提供匹配版本的 Android 13 兼容样本；仅克隆仓库不能生成独立的完整系统包。构建输出中的第三方材料不因本项目开源而获得再分发许可。

## 仓库结构

| 路径 | 内容 |
|---|---|
| `docs/` | 项目文档与证据；按主题的完整入口见 [文档总导航](docs/README.md) |
| `p0/` | 自有 runner、guest_root 路径解析器、初始 ELF/PT_INTERP 交接与测试 |
| `broker/` | 自有 Unix request/reply 原型（**不是 Binder**） |
| `path-trap/` | Android 探针（JNI/APK 构建）、guest 清单、loader shim 与主机侧诊断工具 |
| `binder13/` | 独立 Binder UAPI 诊断探针 |
| `gfxprobe/` | Android 13 / Adreno 图形能力探针与真机报告 |

## 早期验证（2026-12-12/13）

| 项 | 等级 | 证据 |
|---|---|---|
| `p0` 路径 resolver + runner 主机测试 | 已证（主机） | `cd p0 && make clean && make check`；`guest_root_test` 输出 `GUEST_ROOT_PASS`（含 64 次深路径 fd 计数回归） |
| Android13/QEMU 用户态切片（真实 linker64，true/false 退出 0/1） | 已证（QEMU，非产品路径层） | `docs/web-evidence/2026-12-11/independent-runtime/` |
| 普通 App（API33/arm64/UID10450）路径 TRAP fixture `trapped=8` | 已证（设备） | `docs/device-evidence/2026-12-12-probe-diagnostic-stage.png` |
| 单次绝对文件 openat → USER_NOTIF → guest_root → ADDFD → 读回 | 已证（设备） | `docs/device-evidence/2026-12-12-usernotif-openat-addfd.png` |
| 目录/文件三种 flags 的 ADDFD 对照；O_PATH 源 fd 的 EBADF 根因与修复；3 用例 ×3 次 PASS | 已证（设备 + 内核源码） | `docs/device-evidence/2026-12-12-usernotif-addfd-ebadf-report.md`、`...report-after-run{1,2,3}.txt` |
| broker/接口只读审查（分级结论与残留风险） | 已证（代码/内核源码 + 最小实验） | `docs/device-evidence/2026-12-12-usernotif-addfd-broker-audit.md` |

根因一句话：内核 `seccomp_notify_addfd()` 用 `fget(srcfd)`，而 `fget()` 以 `FMODE_PATH` 为掩码，O_PATH fd 被视为不存在 → `EBADF`（android12-5.10 至 6.12 一致）。修复：注入前去掉 `O_PATH`（目录保留 `O_DIRECTORY`），代价是注入可读 fd 而非 O_PATH。

## 未验证（不要写成已证）

任意 APK 兼容、通用 HWUI、完整 SystemUI/系统服务、标准内核 Binder 替代、独立 Linux UID 隔离、任意旧用户数据的跨版本迁移兼容、Android 12 设备及性能验收尚未完成。当前已验证的冷启、桌面交互与 SELinux Enforcing 仅适用于上述 marble / Android 13 场景；持久启动使用保留的测试data，不代表原用户历史数据迁移验收。其他历史实验的边界见各专题文档。

## 硬约束（不可动摇）

1. 不编译 AOSP。
2. 必须可发行、能上架；不给 su、不做深度 hook；对外口径是合规的中性沙箱/环境。
3. 共享宿主内核；不以 namespace/chroot/proot 为主路线。
4. 窄目标：现代 Android 13 guest + agent 原生入口 + 可发行；不追上游全部产品形态。
5. 手机只有临时 root，所有设备操作限于 `/data`。禁止试写系统分区、remount、修改 SELinux 或系统配置。

## 证据纪律

- 每条结论带等级（已证 / 推断 / 未验证）、命令、版本与哈希；不把推断写成事实。
- 不混版本：0.5.4 / 0.7.5 / iOS 1.5.1（13）互相不能套用；QEMU/host overlay 不等于手机产品证据。
- 截图可能黑屏；以设备上的报告文件与哈希为准。
- 一次 EBADF 不等于 USER_NOTIF 不可用。

## 怎么跑

```sh
# 主机 P0
cd p0 && make clean && make check

# broker 原型
cd broker && make clean check

# Android 探针（需要 NDK + build-tools；设备只写 /data）
cd path-trap/android-probe && ./build.sh
adb -s 192.168.31.124:5555 install -r build/guest-path-probe.apk
adb -s 192.168.31.124:5555 shell am force-stop com.twoyi.sandboxprobe
adb -s 192.168.31.124:5555 shell am start -W -n com.twoyi.sandboxprobe/.MainActivity
adb -s 192.168.31.124:5555 shell cat /data/data/com.twoyi.sandboxprobe/files/usernotif_addfd_report.txt
```

早期探针环境（2026-12-12）：Redmi marble / Android 13，SELinux Permissive / 探针 UID10450。最新系统桌面环境（2026-12-29）：同机 `192.168.31.124:5555`，SELinux Enforcing，宿主 Linux UID10227 / untrusted_app，应用未获 su。

## 不放进仓库的外部资产

| 位置 | 内容 | 说明 |
|---|---|---|
| Debian `ssh debian:~/twoyi-work/` | 三版原始包、解包 rootfs（4.6G）、a0/ghidra 工程、tools | 体积大，按需重建；命令见 `docs/00-资产位置索引.md` 第二节 |
| 本机 `/mnt/shared/ref-project/twoyi/` | `source-evidence/`（整树）与 `docs-excerpts/`（单文件源码摘录） | **按要求不入库**；来源与固定 commit 见 `docs/upstream-sources.md` |
| `~/文档/` 4 份历史归档 | 项目开始前的调研资料 | 只读归档，按项目约定不移动、不整理 |
| 测试设备 | 探针 APK、App 私有 fixture | 只写 `/data` |

## 历史 Debian/QEMU 图形诊断

[M5 Debian/QEMU](docs/2026-12-15-m5-system-server.md) 已推进到 gralloc backing 与 Vulkan image 的桥接诊断：原版 guest 创建了 1×1 和两个 480×800 backing；1×1 backing 的 Vulkan 导入、绑定及 color-buffer 注册成功，独立测试从另一进程读回 17×3 个 RGBA 像素全部一致。480×800 backing 已创建注册，后续 image 导入及 present 链路还需追踪。guest 还发出一个 4 EiB 的 `vkCreateBuffer` 请求并收到 OOM；采集超时会终止 QEMU，因此 EOF 不能归因于该错误。该请求的 ANGLE 调用点仍待定位，system_server provider 崩溃与它的关系也未确定。

这些是早期 Debian/QEMU/Lavapipe 诊断结果。当前手机主线已通过真实系统 HOME、计算器、返回与退出交互，进展以页首的最新里程碑为准。手机实验始终只允许写入 `/data`，绝不触碰 system 分区。

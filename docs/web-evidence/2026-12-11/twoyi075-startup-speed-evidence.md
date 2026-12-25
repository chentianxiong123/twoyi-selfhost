# 0.7.5 启动准备与 ART 预编译产物：静态证据

核对日期：2026-12-11。证据来自本地保存的 0.7.5 APK 解包/反编译产物和 A-0 ROM manifest；不代表 Android 13 真机运行结果。

## 可复查的本地输入

- APK SHA-256：86ed3afaa447104f131d906c42ed8a07e207959c7869fda54bd245f62db14f4e，记录于 a0-evidence/input-sha256.txt。
- classes.dex SHA-256：05fde6b0abe42b5841cacecb6dccd01bf9496c82a7198a34bc4246b941757b3d，同文件记录。
- RomManager 反编译文本：a0-evidence/RomManager.java。
- ROM manifest：a0-evidence/manifest.json；离线校验摘要在 a0-evidence/verify-original.json，记录 API 27、direct runtime、decoded content size 626,176,000 bytes 和 PASS。该证据针对 A-0 中的 Android 8.1 ROM 样本，不能移植成 Android 13 镜像结论。
- 本次复核时文件哈希：manifest.json c701b745084a6b47333c884c5ab9596521185273ef816274bc16ee612fbecba2；RomManager.java f19909090a0aa38734b9546cc268982215f437015d1f03802a1820508af6ca3a。

复核 artifact 数量的最小命令（在研究目录运行）：

~~~sh
python3 - <<'PY'
import collections, json
d = json.load(open('a0-evidence/manifest.json'))
a = d['rootfs']['artifacts']
print('all:', len(a))
print('suffixes:', collections.Counter(p.rsplit('.', 1)[-1] for p in a))
print('boot framework:', sum(p.startswith('system/framework/arm64/boot') for p in a))
print('services:', [p for p in a if p.endswith(('services.art', 'services.odex', 'services.vdex'))])
PY
~~~

## 0.7.5 RomManager 的可见启动准备顺序

【已证，静态反编译，RomManager.java:92-120】公开方法 bootTwoyi(Context) 的函数体按序调用 killOrphanProcess(context)、nativeRecoverRootfs(dataDir)、repairRomArtifacts(context)，随后检查/重置 rootfs 的 dev 状态、创建 input/socket/maps 等目录、建立 loader 符号链接并做其余准备。saved decompilation 没有保留这个方法的调用点，因此不能单凭这份文件证明它在每一种进程/Activity 路径上被调用几次，也没有测量这段准备耗时。

【已证，静态反编译，RomManager.java:384-450、866-878】killOrphanProcess 会枚举 /proc 中属于当前 App UID 的候选进程，用 cwd/exe/loader 路径限定 guest 范围，校验 PID/父 PID 身份与进程树后调用 Process.killProcess 清理 stale guest；最多重扫五轮，仍有无法停止的候选时抛异常。范围包括 rootfs 与事务备份目录及 loader 路径。它是旧 guest 的清理路径，不是保活、冻结恢复或 VM 快照。

【已证，静态反编译，RomManager.java:773-778、1027-1090】repairRomArtifacts 会走 nativeRepairRootfs 或带 repair 标记的内置 ROM 路径，输入包含 ROM 描述的 immutable artifact 列表；这与首次完整 extractRootfs 分支不同。修复函数内部每次会做哪些文件扫描、正常无缺失时的 I/O 成本、是否每次正常开机都被调用，当前没有调用点或运行 trace 可证明。

【推断】带范围校验的 stale guest 清理可以作为理解 0.7.5 Android 12 phantom-process 更新说明的候选线索；还没有从 release note、DEX 调用点到修复目的建立因果对应。静态实现直接证明的是识别并清理旧 guest，不是后台驻留保证。

## 0.7.5 Android 8.1 ROM manifest 中的编译产物

【已证，ROM manifest 路径清单计数】manifest 的 target 是 arm64-v8a / API 27，ROM fingerprint 为 Android 8.1；rootfs immutables 共 181 项：82 个 VDEX、67 个 ODEX、17 个 ART、15 个 OAT。45 项位于 system/framework/arm64/boot*；明确列有 system/framework/oat/arm64/services.art、services.odex、services.vdex，以及 Launcher3 与 SystemUI 的 ODEX/VDEX。

【已证，AOSP 官方机制】ART 文档把 dexpreopt 定义为 system image 构建期预编译；boot image 结合编译代码与预载类状态，system_server/boot classpath profile、Zygote preload classes 可优化系统代码路径。来源：[Configure ART](https://source.android.com/docs/core/runtime/configure)、[Boot image profiles](https://source.android.com/docs/core/runtime/boot-image-profiles)，页面摘录在 web-evidence/2026-12-11/official-art-boot-pages.json。

【推断】这个 Android 8.1 manifest 说明两仪分发的 ROM 样本本身就带有 boot image、system_server、SystemUI 和 Launcher 的 ART 产物；这可能减少首次 dexopt/代码加载的工作。它不能单独证明这些产物都被运行时接受、具体节省多少时间，也不能证明 0.7.5 所带 Android 13 镜像有相同产物。Android 13 镜像的目录/哈希/ART 兼容性要等 rootfs 可读后核对。

## 结论边界

- 【已证】新版 ROM manifest 有针对 Android 8.1/API 27 的大量 ART 编译产物；RomManager 启动准备入口含 guest stale-process 清理与编译产物修复路径。
- 【推断】两仪快启是多层合成：共享宿主内核跳过 guest kernel boot、镜像预置 ART 产物、精简/定制 guest 服务以及已有进程时的 UI 热返回，至少都是候选因素。现有证据不提供它们各自占比。
- 【未验证】Android 13 的相同产物、其 cold boot 分段耗时、RomManager 备份修复路径的命中/成本、0.7.5 当前 Activity 的完整调用时序，以及 phantom 变更的精确修复原因。

## 下轮可复现动作

1. Debian 恢复后核对 Android 13 rootfs 的 boot.art/oat/vdex、services.*、SystemUI/Launcher ODEX/VDEX，并把 manifest/hash 与 8.1 样本分开记录。
2. 恢复 APK/Dex 项目后用调用图确认 bootTwoyi 的调用点、repairRomArtifacts 是否每次进入运行、nativeRecoverRootfs 与 nativeRepairRootfs 的正常快速路径。
3. 有设备后在启动前后采样 CPU、文件访问与 PID，分开测 stale-process scan、ROM repair、init、default-display、system_server、Launcher/Agent ready；不把源码文件存在当作速度收益。

# 核心启动镜像真机接入与运行文件复用

> 后续：[FDA 生命周期修复](2027-01-01-m5-binder-fda-lifetime.md)已解除本页末尾的窗口池耗尽，完整前台HWUI交互与退出回收通过，仍保持32槽/64MiB限制。本页保留启动优化当轮的失败与测量记录。

接续[电脑候选](2027-01-01-m5-core-boot-image.md)和[文件复用](2027-01-01-m5-runtime-reuse.md)。本轮已在 marble / Android 13 普通应用域运行，宿主包名 io.androidcontainer.localsf，Linux UID 10227。只覆盖更新宿主 APK，未卸载或清应用数据；所有实验均使用 files/b-test，正式 files/b 未启动、未清理。没有使用 su、Debian、虚拟机或修改宿主系统分区、设置及其他应用。

## 真机阻点和修复

直接部署核心镜像时，SystemServer 和自研 Zygote 都报告 Failed to mmap at expected address，随后 fall back to imageless。桌面/HOME/WebView 检查仍可通过，因此单纯“启动成功”不能证明镜像生效。

原因是 JNI 启动器通过 fork 后进程内交接 ELF，继承了宿主 ART 的低地址 Java 堆、boot image 和 JIT 映射；电脑独立运行时没有这些继承映射。[inherited_art.c](../gfxprobe/tests/local_sf/inherited_art.c)在两个 Java 客体子进程交接前释放可识别的旧 ART 低4GiB映射：

- 只允许当前 PID 不等于传入父 PID、PPID 仍匹配，并检查执行代码和工作栈位于该地址范围外。
- 先完整读取并校验 maps，再执行清理；命名的 dalvik 匿名区、JIT memfd、平台 boot art/oat/vdex 可清理。匿名 .bss 必须被连续的 boot 文件映射包围才清理。未知原生映射、高地址、工作栈、shim 和客体文件映射不在清理集合。
- 调用点限于宿主 fork 后、即将进入新 VM 的子进程；随后不返回宿主 Java。没有修改假根线 loader_shim.c，也没有对宿主父进程使用 munmap 或 MADV_DONTFORK。
- 本机测试覆盖分类边界、未知/原生映射保留、父进程拒绝；真实 fork/memfd 测试确认只移除子进程副本，父进程两块内存仍可读。手机两个 VM 各释放132个继承映射，virtualBytes=1,311,215,616；这是虚拟地址空间，不是磁盘写入或 RSS 节省量。

修复后，两份活进程 maps 均找到本应用 files/b-test/system/framework/arm64 下全部5个实际 .art 文件，运行日志采用配置的 -Ximage，并且没有 image-space/imageless 回退。原宿主 /system 的映射名称不会计入客体镜像结果。

## 分段结果

以下均为同手机、隔离会话单次观察，不是统计性能基准，也不是点击到可交互的总时间。保留 -Xint、关闭 JIT/画像 JIT，不启用启动时 dex2oat，不引入 framework 镜像扩展。

| 场景 | 复用运行条目 | ZIP条目写入 | stageMs | prepareMs | Framework TotalBootTime |
|---|---:|---:|---:|---:|---:|
| 原无镜像包，无索引旧目录接管 | 769 | 131,430B / 2条 | 503 | 557 | 9,689ms |
| 核心镜像、子进程地址清理后、离屏 | 785 | 131,430B / 2条 | 221 | 274 | 8,467ms |
| 同一核心候选、首次前台 HWUI 回归 | 785 | 131,430B / 2条 | 341 | 399 | 6,162ms |

前两行是相同离屏 WebView 测试参数下的单次对照；变化同时包括核心镜像和继承映射清理，不能把差值单独归功于某一项。前台模式不同，第三行不与离屏行计算加速比例。prepareMs 在准备统计小文件写入前记录；所有字节数只计 ZIP 内容，不包含应用导入、日志、数据库、设置及运行中总写入。

直接部署但未修复地址冲突的一轮虽然 TotalBootTime=9,190ms，实际仍是无镜像回退，不计为镜像成功。冷安装、正常 files/b 的真机复用/数据兼容、多轮耗时分布、点击到首帧/可交互总时间仍未验收。

新宿主把同样的复用/准备计数保存在客体 data/runtime-prepare.log，不依赖宿主 logcat。再次前台检查确认系统 ZIP 和已存在 Fossify APK 都为0上传字节；首次候选替换只上传了一次274,012,217B系统 ZIP。该轮共覆盖更新宿主两次：先部署上一轮缓存候选，再部署本轮地址清理修复；没有卸载重装，也没有每次试验重装 APK。

离屏60秒检查已完整通过：普通应用域/父子关系、平台 Binder/HIDL、自研传输、公开服务检查、PermissionController、用户解锁和 BOOT_COMPLETED、HOME、SurfaceFlinger、WebView 本地 JS/中文与 HTTPS DOM。

前台第一轮已启动真实 Fossify HWUI 并展开菜单，随后旧测试要求整屏哈希完全恢复，恰逢 SystemUI 时钟从7:55变7:56，测试超时。system_ui.py现保留实际显示/输入/原始APK/SQLite结果等检查，恢复比较仅排除顶部24逻辑像素状态栏，精确比较其余画面；失败时先保存本应用画面再停止本包。

第二轮排除状态栏后，主界面→菜单→BACK恢复主界面通过，重复打开菜单时**发生真实崩溃，整轮前台回归失败**。日志链条明确：window pool full size=265x160 gpu=1 retained=57497856 slots=32 limit=32 → BufferQueueProducer分配失败 → Container EGL dequeue failed error=-38 → HWUI EGL_BAD_ALLOC abort → org.fossify.math死亡、返回HOME。宿主按测试finally停止自家包。不能把此轮写成计算7+8、Settings、返回/退出回收全通过；这些后续步骤未到达。

池当前有64MiB字节预算和32槽硬限制；这一轮先达到槽数，约54.8MiB并未达到字节预算。尚未证明是合法并存窗口需求超过32，还是旧窗口/lease引用未释放；不通过盲目扩大池或绕过lease核验掩盖。此项作为下一优先故障，需审计宿主retire_windows和客体BufferQueue/GraphicBuffer/codec引用生命周期。没有旧宿主/无镜像在同一新脚本下的完整前台对照，不能确定它与本轮启动改动的因果关系。第二轮运行记录 out/local/system-ui-20270101-155757/；prepareMs=323、stageMs=269，同样复用785条目、写131430B。

## 复现与产物

本轮新宿主：gfxprobe/out/art-startup/host/container.apk，SHA256：

    5f326661f2872c56815f2c754c27cdf4b2c34913032b9d4b1721bafb6a5ce567

系统候选仍为 gfxprobe/out/art-startup/local-system.zip，SHA256：

    2bf1186c358b71e7ba32bbb58b902a6c28307f6fe003f79bbcc88aa735e402f8

手机已安装本轮宿主并保留此系统候选；电脑原 out/local/container.apk 和 out/local-system.zip 保留。pack.py仍需显式 --system --core-boot-image --output，尚未修改默认打包行为。新宿主只替换前轮候选的 DEX 和 liblocalsf.so，其余资源、assets及 native 库保留；已做 NDK 编译、Android Java/D8、zipalign 和同证书签名验证，Java heap≤384MiB，无整套AOSP构建。

仓库根目录，使用已构建的新宿主：

    adb -s 192.168.31.124:5555 install --no-incremental -r gfxprobe/out/art-startup/host/container.apk
    python3 -B gfxprobe/tests/local_sf/system.py 192.168.31.124:5555 --archive gfxprobe/out/art-startup/local-system.zip --core-boot-image --webview --seconds 60
    python3 -B gfxprobe/tests/local_sf/system_ui.py 192.168.31.124:5555 --archive gfxprobe/out/art-startup/local-system.zip --fossify --hwui

system.py新增 --core-boot-image：同时检查两份活VM的实际客体文件映射与无回退日志。两个 runner 的 --archive 显式选择候选，避免覆盖电脑已验收默认 ZIP。--staged 可显式跳过上传；不传时仍比较 SHA256，相同不上传。前台 Fossify 库上传也按摘要跳过相同文件。

本机清理测试：

    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIE -pie gfxprobe/tests/local_sf/inherited_art.c gfxprobe/tests/local_sf/inherited_art_test.c -o /tmp/container-inherited-art-test
    /tmp/container-inherited-art-test

原始日志/进程映射保存在忽略目录 gfxprobe/out/art-startup/phone/：baseline、core-first（真实回退）、core-fixed（实际加载与完整离屏回归）、core-ui（旧全屏判据失败）、core-ui-fixed（窗口池耗尽崩溃）。两轮前台截图与日志另在 out/local/system-ui-20270101-{155529,155757}/。不提交二进制或原始日志。正式files/b/data/system/packages.xml在部署前后SHA256均为bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24；这只是该文件未变的检查，不替代整棵正式会话校验。

## 未解决的主线问题

前台32槽窗口池耗尽为下一优先故障。renderer Binder -14在本轮已通过页面检查的离屏日志末尾再次出现，尚未定位具体进程和根因；不能把本轮写成整个会话无Binder错误。闲置/熄屏ColorFade问题也未修复。Keystore、KeyChain、downloads、独立Linux UID、WebView provider及其余样本组件替换等缺口仍在。下一步优先窗口/lease回收，再处理Binder复制错误与闲置显示生命周期；暂不解除-Xint、不默认开启核心镜像，也不宣称秒开或完整Android兼容。

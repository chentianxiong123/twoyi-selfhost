# 两仪样本依赖全量盘点（2027-01-02）

> 本文是替换前 `842a685` 的盘点快照。后续已批量切换 242 个公开输入并移除宿主
> 内嵌旧演示，随后移除 5 个混合 JAR、样本属性读取及 126 项直接依赖。当前为
> **0 个默认系统样本负载输入**，已退出样本 APK、JAR、属性、默认目录遍历与两个生成配置。
> [负载替换与真机结果](2027-01-02-m5-generated-profile.md)；[原生构建链接目录也已迁移](2027-01-02-m5-public-native-build.md)。默认系统与本轮原生构建不再需要样本root，尚未做空缓存整链构建。

基准代码 `842a685`。本轮只盘点，不更换组件、不构建、不安装、不连接手机。

**当前默认系统仍有 420 个样本相关文件路径：415 个直接使用样本输入，5 个生成 JAR 保留部分样本内容。另外，生成属性区还读取样本 build.prop。宿主 APK 仍附带旧演示包，含 443 个与样本逐字节相同的路径；默认系统启动不使用它，但分发物并未清干净。**

这里统计的是文件来源。它不等于 420 项私有技术，也不等于 420 个运行时已加载组件。之前的“剩余 108 个”仅覆盖 `system/lib64`，不能再作为全项目的剩余总数。

## 当前状态（2027-01-02 晚间）

上面的数字是替换前快照，不是当前候选包的数量。公开 profile 已把默认负载从
47 项降到 6 项；本轮又用固定公开 AOSP/LineageOS HIDL 源替换了四个图形入口：
allocator 2.0 service/impl、composer 2.1 service、mapper 2.0 impl-2.1。当前仍
保留为样本输入的只剩两个配置路径：`apex/apex-info-list.xml` 和
`linkerconfig/ld.config.txt`。公开 HIDL 的四个入口仍在运行时加载本项目自研
`gralloc.default.so` / `hwcomposer.default.so`，因此这次替换的是协议外壳来源，
不是把图形后端换成别人的实现。

随后两个配置也改为根据公开 metadata 和已选负载生成，`pack.py --system` 不再
读取样本根目录；ART 与手机浏览器/桌面通过。当前系统
`out/public-profile/independent-system.zip`。详见[最新状态与边界](2027-01-02-m5-generated-profile.md)。
上段“只剩两个配置”及下文均为历史盘点；[本轮原生构建也已改用固定公开库](2027-01-02-m5-public-native-build.md)。

## 盘点对象与方法

- 默认系统：`gfxprobe/out/public-native/system.zip`，SHA-256 `83f83414fda9d0c7056258c91efcc9469dd82ef1271b03d0bb6fdef8a21d2026`。788 个逻辑 ZIP 条目，764 种 SHA-256 内容。文件大小包含历史增量留下的 ZIP 旧块，不以物理压缩包大小估算依赖。
- 宿主：`gfxprobe/out/merged-post/host/container.apk`；另盘点其 `assets/local-sf.zip`，不把旧演示包与默认系统混算。
- 样本：`/home/a1/android-container-reference/guest13/erofs_out`。
- 公开对照：已固定 SHA-256 的 Google QPR3 GSI `aosp_arm64-exp-TQ3A.230805.001.A3-10454027-66e107ed.zip`；沿用 framework33/runtime33 的公开输入与缓存。使用只读 debugfs 提取对照文件，不挂载镜像。APEX 内 APK 按包名对应到公开版 `.A3` 目录，避免把 `.S2` 目录名差异误报为没有公开对应物。
- 只执行 pack.py 的文件选择与 ELF 依赖发现部分；prepare 使用现成缓存产物，禁止构建、复制和写包操作，在写 ZIP 前截断。记录可执行文件注入前的来源，避免把样本 executable 的本地注入副本误计为自研。得到 782 项来源映射，并与实际 ZIP 逐项 SHA-256 核对；两项已知打包转换是 public.libraries.txt 与去掉 GNSS HAL 后的 VINTF XML。另 6 项由打包器生成。
- ELF 的“仅 build-id 不同”仅适用于 ELF64：清零 `.note.gnu.build-id` 节后，其余全部字节必须相等；不把普通文件的转换误叫作 build-id 差异。
- JAR/APK 检查 DEX 定义类名和字符串。关键字扫描只能证明发现的残留；没有关键字不证明完全没有定制。未进行所有类的方法级等价性证明。

完整机器可读清单：[2027-01-02-twoyi-dependency-inventory.tsv](2027-01-02-twoyi-dependency-inventory.tsv)。共 1,255 行：默认系统 788、宿主 APK 12、内嵌旧演示包 455。每行有 scope、来源类别、大小、实际 SHA-256、公开对照状态和输入位置。`PUBLIC-CACHE`、`REFERENCE`、`REPO` 是上面对应的本地目录缩写。

## 默认系统的精确数量

| 来源 | 文件路径数 |
|---|---:|
| 样本输入，包含注入/配置转换后的副本 | 415 |
| 生成后仍保留样本内容的 JAR | 5 |
| 其余公开输入、自研或公开源码构建产物、许可等 | 362 |
| 运行属性、有效 classpath、初始设置、boot manifest 等生成条目 | 6 |
| 合计 | 788 |

415 项按最终内容去重是 407 种；加上 5 个混合 JAR，420 项为 412 种内容。另有 build.prop 的构建期读取，不能因它没有作为文件入包而声称来源已脱离样本。第 6 类生成物中属性区含这些样本构建版本值，以及保留给剩余 HAL 的 `ro.hardware=twoyi`。

415 项进一步分为：

| 文件类别 | 数量 |
|---|---:|
| 动态库 | 224 |
| allocator/composer 服务程序 | 2 |
| 系统 APK | 11 |
| CA 证书 | 126 |
| XML/文本/JSON 配置 | 47 |
| 字体、ICU、时区数据 | 5 |
| 合计 | 415 |

224 个库路径按命名空间分为：system 108、VNDK 68、vendor 20、adbd 8、i18n 7、tethering 6、conscrypt 4、statsd 3。226 个原生文件去重为 218 种内容。

## 哪些已经能证明只是公开文件

对上述 415 项逐项与公开 QPR3 对照：

| 结果 | 数量 | 含义 |
|---|---:|---|
| 最终内容逐字节相同 | 182 | 仍从样本取输入，但内容已有公开同源物 |
| ELF 仅 build-id 不同 | 59 | 除构建标识节外全部字节相同 |
| 输入与公开版相同，再加本地内容 | 1 | public.libraries.txt 增加本项目 JNI 库声明 |
| 内容不同，定制性质尚未判定 | 135 | 差异可能是版本、编译、签名或修改，不能直接叫私有库 |
| 该 GSI 中没有对应文件 | 38 | 多为 vendor 文件、生成配置；不等于没有公开源码 |
| 合计 | 415 | |

因此，**242 项已有公开相同内容或明确的标识/本地配置差异证据；另外 173 项需要继续清分。不能把这 173 项全部称作两仪私有实现。**

182 个相同文件包括全部 126 份 CA、29 个 XML、19 个库、3 个 APK 和 5 个字体/数据文件。11 个样本 APK 中，3 个完整相同；另 5 个虽然 APK 不同，classes*.dex 完全相同；还有 3 个 APK 的 DEX 有差异。后者是 PermissionController、IntentResolver、SettingsProvider，尚未区分公开版本差异与定制。

## 确定还要收口的代码与配置

5 个混合 JAR：

1. `system/framework/services.jar`：已替换的服务族来自公开 QPR3，其余类仍以样本 JAR 为底。11,770 个定义类中未发现 Twoyi 名称/字符串；这不能替代未选中类的方法级检查。
2. `apex/com.android.tethering/javalib/framework-connectivity.jar`：406 类，只替换了选择的公开接口族，其他内容仍继承样本。
3. `apex/com.android.tethering/javalib/framework-connectivity-t.jar`：392 类，同上。
4. `apex/com.android.tethering/javalib/framework-tethering.jar`：81 类，同上。
5. `apex/com.android.tethering/javalib/service-connectivity.jar`：1,791 类，旧服务已多次替换，**仍有两个明确的残留定义 `com.android.server.TwoyiValidationProbe` 和 `com.android.server.TwoyiValidationResult`**。这里只证明它们入包，没有证明默认启动需要或实际执行过这两个类。

全系统共 54 个 JAR：47 个公开输入、上面 5 个混合文件、完全自研 Wi-Fi service 和 bootstrap 各 1 个。Wi-Fi 的样本 service 仍被构建脚本拿来做旧类清单校验，但它的代码没有进入新 service；不能将“构建时读了旧文件”和“运行时加载旧实现”混淆。

另外仍有：

- 两个样本 allocator/composer 服务程序及两个 graphics allocator/mapper impl 库，尚未统一更换公开来源。未证明其中含两仪专有协议，不能因来自样本就称其闭源定制。
- 样本 linkerconfig、APEX 列表、VINTF/权限/兼容配置及 build.prop 属性来源。7 个路径带 twoyi 名称：boot receiver 配置，以及 camera/GNSS/health/keymint/vibrator/codec2 VINTF 文件。其中 GNSS 文件入包时已去除 HAL 声明，仅剩空 manifest；不能把文件名当成仍在运行 GNSS 实现的证据。
- 普通 Android 原生库与系统 APK 的来源收口；详细路径与公开差异状态见 TSV。

## 宿主 APK 中仍附带的旧包

`assets/local-sf.zip` 有 455 个条目；使用 guest 路径解析正确处理绝对软链后，**443 项与样本逐字节相同，去重为 421 种内容**；其余 12 项是本地构建/生成或 NDK 内容。直接对宿主路径打开软链会漏数，曾得到的 421 个“路径”不是最终结果。

GuestSession 默认 `nativeBinder=true`、`nativeDns=true`，从独立 `files/local-system.zip` 启动默认系统；只有非系统演示入口或显式 false 的兼容选项读取这个旧包。因此它不是默认桌面的额外必需依赖，**但确实是当前 APK 仍分发的样本内容**。两种 scope 不能直接相加作为独立依赖数：按 guest 路径合并，420 与 443 合为 668 种路径；按实际样本相关负载 SHA-256 合并为 649 种内容。

宿主的三个原生库分别来自本地 loader/宿主实现、公开 gfxstream 与适配层、NDK libc++；没有把旧演示包中的库链接进默认宿主进程。

另一个需要说清楚的第三方来源是 `libcontainer_binder.so`：其事务客户端/broker 复用 [yoro1836/wayondroid 的 MIT tawcroot](https://github.com/yoro1836/wayondroid/tree/99f64b19a62500f03ee3b82175fe06ebcf54299c/tawcroot)，固定 5 个文件 SHA-256，自有代码承担适配与增补。它不是完全手写实现，也不是两仪镜像内的私有 vbinder。默认源码保存路径带 `twoyi/source-evidence`，不应仅据这个目录名误判上游。这与引入 Waydroid 的 Linux 容器运行路线是不同事情。

## 为什么数量一直显得很多，以及后续顺序

此前先按功能替换启动链上的核心模块，打包器却仍以样本根目录兜底发现 ELF 闭包，并在多个命名空间中收集库。Java 替换也在旧 JAR 上逐族覆盖，未替换类继续保留。证书、字体、标准库、旧演示回退长期未统一更换来源。历史 sources.json 中还有“尚未替换 SystemUI”等已过时文案，全文搜索这些文字会进一步放大假象。本次结论以实际负载和当前选择代码为准。

这是来源管理与退出旧底座没有及时收口，不能用“核心功能已换”代替“已经摆脱全部样本”。后续应按以下顺序处理，不再按任意文件个数安排回归：

1. 清除旧演示分发与兼容回退；明确不再保留它的产品入口。
2. 5 个混合 JAR 改以公开整包为底，再加明确的容器适配；先定位并去掉两个网络残留类。避免继续保留未盘点的旧类。
3. 成组切换 242 项已有公开对应证据的输入，去掉打包器的隐式样本兜底。
4. 收口其余 173 项、HAL wrapper 与配置，必要处只验证相应启动/显示/服务边界；未知差异继续如实标注。

这些是退出样本底座的工作量，不是新增 420 个容器机制。此次未改变默认运行代码和手机状态。

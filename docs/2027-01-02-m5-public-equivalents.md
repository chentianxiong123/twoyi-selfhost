# 批量切换 242 个公开输入，移除宿主旧演示包

承接 [依赖盘点](2027-01-02-twoyi-dependency-inventory.md)，默认系统的样本相关路径
从 **420 降至 178**：173 个明确保留的样本输入、5 个混合 JAR。另仍读取样本
build.prop 生成构建属性；没有宣称镜像已独立。

## 本轮实际变化

- [qpr3-equivalent.sha256](../gfxprobe/tests/local_sf/qpr3-equivalent.sha256)
  固定 242 个公开输入的 guest 路径、公开镜像内路径与 SHA256。仍使用固定 Google
  QPR3 GSI（整包 SHA256 `66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905`），
  包括其 APEX 内容，只读提取，不编译 AOSP。182 项内容完全相同、59 项仅 ELF
  build-id 不同，另 1 项为公开 public.libraries.txt 加自有 JNI 声明。
- framework33 在打包前选择这些公开来源，不再对这 242 个负载回落至样本。
  它们不是 242 个私有接口，也不代表新增功能；这是实际更换构建输入来源。
- [reference-inputs.sha256](../gfxprobe/tests/local_sf/reference-inputs.sha256)
  明确固定剩余 173 项路径及原始输入摘要。默认系统的 ELF 闭包发现如遇未列入或
  摘要改变的样本文件，立即报错，不能静默扩大依赖。错误摘要负例已验证。
- pack.py 按实际 ELF magic 发现 DT_NEEDED，避免将新公开清单里的 CA、字体、
  ICU 等数据误送 readelf。
- 宿主不再携带 assets/local-sf.zip；删除 restoreDemoRuntime，系统会话固定使用
  公开 Binder/DNS 路径，显式请求旧兼容模式会提示退出。首页导入应用统一走系统
  启动，不再选择内嵌旧演示。开发者手工部署的非系统切片入口仍保留，不打包分发
  其运行时。自有示例 APK 保留。

宿主 APK 从 **129,897,425 B 降至 3,101,560 B**，三个宿主原生库与上轮逐字节
相同。本轮不再分发原演示中的 443 个样本相同路径；这些原本与系统有重叠，
不与 242 相加冒充独立依赖数。体积减少不等于系统启动耗时同比减少。

## 剩余依赖的当前口径

782 个构建负载输入 = 563 个公开缓存输入 + 173 个样本输入 + 46 个本地产物；
后者包含 5 个混合 JAR。加 6 个生成条目，系统 ZIP 仍为 788 项。

| 剩余样本输入 | 路径数 |
|---|---:|
| 动态库 | 146 |
| allocator/composer 服务程序 | 2 |
| 系统 APK | 8 |
| 配置文件 | 17 |
| 合计 | 173 |

173 项仍分为 135 项与当前公开 GSI 内容不同、38 项该 GSI 无对应文件，不能一律
称为私有实现。5 个混合 JAR、两个 TwoyiValidation 类、样本 build.prop 的构建期
读取均未在本轮替换。目录选择仍参考旧 root 元数据，尚未做到无样本根目录构建。

## 构建与一次真机验证

完整打包已生成 782 输入 / 788 条目的系统 ZIP；Java 适配产物在前段构建完成，
修复 ELF 数据识别后逐一核对其记录摘要再复用完成打包，没有重复编译所有服务。
参考例外约束加入后，文件选择/摘要校验完整跑通，故意污染 allocator pin 的负例
也按预期拒绝。Python 语法、shell 语法和 git diff --check 通过。

手机只覆盖安装一次 3.1MB 宿主 APK；系统 ZIP 仅上传尾部 **4,665,292 B**，
59 个负载实际改变字节。没有全 ZIP 上传、卸载、清数据或正常容器数据重建。

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --rounds 1
```

marble / Android 13，普通 untrusted_app / UID10227，隔离 files/b-test：
真实 JS 点击、滚动、翻页/BACK/滚动位置恢复、客体 HOME、原版 Fossify 计算器、
最近任务恢复浏览器及退出均通过。336 帧、71 条输入全部接受，23 个客体 PID
全部回收，无 fatal/ANR/codec 拒绝。同一会话解包后的 557 个运行路径摘要核对通过。
正常 files/b 的 packages.xml 摘要、inode、
mtime 全程不变，结束后宿主 UID 零进程。手机未使用 su，写入仅本包 /data。
日志、截图、域和 DOM 结果位于 gfxprobe/out/local/browser-ui-20270102-145812/。

## 产物与后续主攻

- 宿主：gfxprobe/out/public-equivalent/host/container.apk，SHA256
  `21193af763a29ba29d69c339a95a98a7e6b4a9be503d231ace8c42bca3ada308`。
- 当前部署系统：gfxprobe/out/public-equivalent/system.zip，463,769,548 B，SHA256
  `053cd16e011ba4b849074e4da8369e282e17165b2446ece1aa23c395f2d8faad`。
  大小含既有增量历史块，不代表运行时负载变大。
- 完整重建：gfxprobe/out/public-equivalent/rebuilt.zip，312,965,518 B，SHA256
  `1951af58b8fb6e34f30e0bfd0db25a05f953912ed0fb72df5efae600981c16ca`。
  全部代码与部署包相同，仅初始设置/属性区两项不同；此重建包未上传。
- 本轮本地检查/部署材料：gfxprobe/out/public-equivalent/；二进制不入库。

下一批集中把 5 个混合 JAR 改为公开整包加明确适配，再成组处理剩余原生闭包与
HAL/配置。不继续逐个删除标准库，也不扩无关功能回归。

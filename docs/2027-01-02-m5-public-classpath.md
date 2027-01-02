# 启动与共享 Java 库统一公开来源

承接[公开 WebView](2027-01-02-m5-public-webview-provider.md)，默认完整系统打包
将剩余 35 个未适配 JAR、29 份 classpath 片段改为固定 Google QPR3 GSI 来源。
它们与当前参考样本逐字节相同：这是去除构建输入依赖，不是新增功能或重写 Java 实现。

## 改动与范围

继续使用 framework33.py 的公开 GSI 固定版本与整包 SHA256：
`aosp_arm64-exp-TQ3A.230805.001.A3-10454027-66e107ed.zip` /
`66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905`。

| 新选取公开输入 | 数量 | 内容 |
|---|---:|---|
| system/framework JAR | 13 | graphics/ext/telephony/voip/ims、location provider、HIDL Java、旧应用共享库 |
| APEX JAR | 22 | ICU、Conscrypt、权限、蓝牙、调度、媒体、SDK sandbox、adservices、statsd、UWB 等 |
| classpath protobuf | 29 | system 2 份、APEX 27 份；顺序与既有输入一致 |

逐文件来源路径和 SHA256 见
[固定清单](../gfxprobe/tests/local_sf/qpr3-classpath.sha256)，64 项输入共 16,500,377 字节。
framework33.py 增加普通 APEX 提取支持，继续只读 debugfs，不挂载镜像、不编译 AOSP。
类路径片段作为构建输入缓存，不新增到客体包。pack.py 从公开片段生成三份有效类路径；
完整系统模式要求每个 JAR 已选定公开或适配产物，禁止静默回退参考目录。

当前系统目录中共 53 个 JAR：37 个直接取自公开 QPR3、9 个来自公开 SDK、
7 个为现有适配产物（services、4 个网络 JAR、2 个 Wi-Fi JAR）。另有原创 bootstrap.jar。
SDK ART/相机与已有网络适配的选择均保留。
**services.jar 仍从样本保留未替换类，不能据此声称 Java 系统服务或完整系统已完全独立。**

## 验证与现场

一次完整默认打包退出 0，782 个输入文件，生成 ZIP 312,682,607 字节：

```sh
JAVA_TOOL_OPTIONS=-Xmx384m python3 -B gfxprobe/tests/local_sf/pack.py \
  /home/a1/android-container-reference/guest13/erofs_out \
  --system --core-boot-image --output gfxprobe/out/public-classpath/system.zip
```

与上一轮 out/public-webview/rebuilt/system.zip 比较，788 个解压条目全部逐字节相同，
包括 54 个 JAR 和 boot/server/standalone 三份类路径（32/8/6 项）。ZIP CRC 检查通过；
所有公开输出与固定摘要一致。新 ZIP SHA256
`dcc28ddb4fc867d5c7bcba998047c28ba154d66340ae2a632e583a397abd432a`；
归档摘要变化只涉及 ZIP 元数据，解压内容无变化。

因此本轮未部署、未重跑手机。手机仍为 out/public-webview/system.zip
（`a73436840359c44ac47d11835afb0620317f909fe7822036f9653e28109259d1`），
宿主仍为 out/merged-post/host/container.apk；正常数据未操作，没有任何手机写入。
原始比较、构建与验收结果在忽略目录 gfxprobe/out/public-classpath/。

下一步转剩余原生库与 HAL。对当前仍取用参考文件的 system/lib64 子集只读初筛 260 项：
91 项与公开 QPR3 完全相同，59 项仅 ELF GNU build-id note 不同，110 项有其他差异。
这一初筛不是全系统计数，也不能把所有差异当成私有实现；本轮尚未切换这些原生库。
音频后端、Keystore/KeyChain/downloads、独立 Linux UID 隔离等缺口仍在。

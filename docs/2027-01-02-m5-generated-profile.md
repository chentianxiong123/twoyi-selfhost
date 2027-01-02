# 默认系统打包不再读取两仪样本根目录

> 后续进展：[原生组件构建也已退出样本链接目录](2027-01-02-m5-public-native-build.md)。
> 下文末尾待迁移的三个构建入口现已无 root 参数构建通过，24 个入包原生路径
> 与本页真机好包逐字节一致；没有因此重复手机测试。

默认系统的样本负载输入 **2 → 0**：最后的 `apex/apex-info-list.xml` 和
`linkerconfig/ld.config.txt` 已改为本项目生成。四个公开图形 HIDL 入口成为
`--system` 默认选择，其独立构建也改用固定公开库链接。不是重编完整 AOSP 镜像。

## 实现与来源

- `gfxprobe/tests/local_sf/generate_guest_profile.py` 仅接收实际选中的负载路径，
  生成 22 个 APEX 的信息及 system/vendor 两组 linker 配置。APEX 路径对应真实
  `/apex/<module>` 展开目录；版本和导入/导出库来自公开 manifest，不沿用样本版本。
- `profile/apex-metadata.json` 固定 Google API33 SDK 和公开 QPR3 GSI 的 manifest
  信息、原始 manifest 摘要、源归档/分区摘要及 LLNDK 列表。
  `make_apex_metadata.py` 用只读 debugfs 重建；本轮重建结果逐字节相同。
- 所有 namespace 保留 `isolated=true`；库导出按公开 manifest 与已选库的交集
  生成，链接列表使用逗号、搜索路径与共享库列表使用冒号。保留 ART、VNDK、
  sphal、product 等独立命名空间。它是当前容器 profile，不实现完整设备的
  APEX 更新或 linkerconfig 策略。
- `pack.py --system` 无需 root 参数，内部 `ROOT=None`，未知系统依赖直接拒绝，
  不会回退样本。原样本白名单删除；`ro.hardware=container`。
- `build_public_hals.sh` 的链接目录由固定 framework33/runtime33 公开输入和公开
  VNDK Binder/HIDL 库组成，不再使用样本目录。四个 HAL 与上轮内容相同。

## 验证

本轮完整打包未传 root 参数，成功生成 777 个逻辑条目。与已通过的公开 HAL 包
逐项内容比较，仅上述两配置和 `dev/__properties__` 改变，无删除项。

电脑 ART 普通 VM 与 Zygote 两项通过：各接受五个核心镜像，工作校验值均为
`4073444695816706738`，无启动生成 art/oat/vdex。结果位于
`gfxprobe/out/public-profile/art-smoke/results.json`。

手机 `192.168.31.124:5555` 仅上传 **124,295 B** ZIP 尾部，无宿主 APK 安装。
`browser_ui.py --rounds 1` 通过网页点击/滚动/跳转/BACK、桌面、计算器、最近任务
及原网页恢复：70.0 秒是整轮测试时长，324 帧、74 条输入、23 个客体 PID 回收。
输入就绪 12.664 秒，首网页 14.265 秒；本轮没有证明启动提速。正常 `files/b`
包数据库摘要、inode、mtime 不变。临时测试目录复用 773 项，仅更新 4 项、188,835 B。
手机展开后的两份配置 SHA256 与候选一致。证据在
`gfxprobe/out/local/browser-ui-20270102-203018/`。所有手机写入仅本应用 `/data`，无 su。

电脑窗口诊断未通过，不算成功项：更新 `system_cpu.py` 的 HIDL 入口、原生 Binder
环境和四个发布者 PID 握手后，新包与上轮真机好包均在 HIDL 注册处失败。日志为
`out/public-profile/system-cpu-{candidate,baseline}.log`，尚未定位诊断环境原因；
未继续反复跑该链路，也没有因此改弱手机运行时的发布者认证。

## 当前产物与复现

手机当前 ZIP 对应 `gfxprobe/out/public-profile/independent-system.zip`：
`5ab74d817ed6cca5029f011f769dc9ce2089e9de45a5e063080bf2f49d820705`。
它与直接打包的 `generated-system.zip` 777 项内容一致，保留旧压缩块以减少手机写入。
回退包 `public-hals-system.zip`：
`3840aef74ba5e5480f6c494f7879b362b120df2ae17fb2cda9a42b279bfb2a63`。
宿主仍为 `out/public-equivalent/host/container.apk`。

```sh
JAVA_TOOL_OPTIONS=-Xmx384m python3 -B gfxprobe/tests/local_sf/pack.py \
  --system --core-boot-image --output gfxprobe/out/public-profile/generated-system.zip
python3 -B gfxprobe/tests/local_sf/art_smoke.py \
  gfxprobe/out/public-profile/generated-system.zip --output gfxprobe/out/public-profile/art-smoke
```

**边界与下一步：** 默认负载选择/打包已不读样本，不等于从干净环境构建所有本地
原生模块都已独立。`build_hidl.sh`、`binder/build_platform.py`、`build_reader.py`
等仍接受参考链接目录；旧非 system 演示模式仍需样本。本轮没有重编这些产物，
下一步把其链接输入迁到固定公开库，再完成不提供样本目录的原生构建。公开预编译
Android 组件和已列出的上游开源代码仍是明确依赖，不能称作全部自行编写或通用兼容已完成。

# 公开 SurfaceFlinger、libgui、libui 已在真机接通

承接[启动与共享 JAR 公开来源](2027-01-02-m5-public-classpath.md)，默认完整系统
现从固定公开 QPR3 GSI 取得 SurfaceFlinger、libgui、libui，并替换当前包中另 150 个
原生库的输入来源。普通应用域一次网页/桌面定点运行通过，没有安装宿主 APK。

## 实际替换

沿用 framework33.py 的 Google GSI 整包固定摘要
`66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905`，
只读提取，不编译 AOSP、不访问手机 system/vendor 分区。

| 公开组件 | 输入 SHA256 | 与样本的关系 |
|---|---|---|
| system/bin/surfaceflinger | `f15cd7600980cfb2c764c4d58431778f1d7af48de6b8001c45242e3fc051729b` | 实际代码/数据变化 |
| system/lib64/libgui.so | `d211c0603c4942be5505244dea3fffa2994364de5f4f5eba8b0c6d6266086449` | 实际代码/数据变化 |
| system/lib64/libui.so | `65d276d027b7be3dae4f22498d7c559ec066f6beb0088d5072eb06ddd8aa90ee` | 实际代码/数据变化 |
| 另 91 个原生库 | 逐项见固定清单 | 与原输入字节相同，固定公开来源 |
| 另 59 个原生库 | 逐项见固定清单 | 仅 GNU build-id note 不同，其余字节相同 |

共 153 个输入（一个程序、152 个库）见
[qpr3-native.sha256](../gfxprobe/tests/local_sf/qpr3-native.sha256)。
包含 EGL/GLES 平台入口、nativewindow、Android native API、媒体 JNI 和基础库等；
保留 SDK ART/JNI、已有 Binder/HIDL 与自研图形/输入桥的来源选择。

SurfaceFlinger 沿用既有打包流程，仅增加 libcontainer_binder.so 的 DT_NEEDED，
使用自家应用内 Binder 总线；没有改写其函数代码，也不连接宿主系统 Binder。
打包后程序 SHA256
`c4d85a9015d554914bc6d7a6196acae46e5527b6cba3e473f974e2814f9b717a`。
两份图形库保留公开原始字节。staged 检查同步区分公开程序原始输入与注入后的运行文件。

上机前比较新旧导入/导出符号及当前平台库集合，未发现新增未解析引用；
这个检查不等于完整 C++ ABI 证明。没有把全部差异都认定为两仪私有修改。

## 一次真机定点运行

marble / Android 13，UID10227，域为 untrusted_app；只更新本包 /data 中的 ZIP 尾部
6,696,732 字节，实际变化 62 项，无宿主 APK 安装、全 ZIP 上传或正常数据清理。

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py 192.168.31.124:5555 --rounds 1
```

退出 0：真实 JS 点击、两次滚动、翻页与 BACK、滚动位置恢复、客体 HOME、
原版 Fossify 计算器、最近任务恢复同一 task6/document、宿主退出全部通过。
合成 361 帧、70 条输入全部接受，23 个客体 PID 回收；各系统角色未在切换中重启。
峰值 19/32 窗口，峰值行 retained=31,795,456B，原 64MiB 预算未改。
已查看恢复后的中文网页截图；采集日志无 FATAL/ANR/native fatal signal 或 codec 拒绝。

全轮 66.6 秒，首次 DOM 12.053 秒，包含隔离会话准备与应用导入；不是启动性能验收。
本轮没有重跑 HTTPS、IME、手机 HOME 恢复、熄屏或长时间稳定性。
运行准备复用 724 项，仅写 64 项/16,113,649B，stage382ms/prepare435ms。
正常 files/b/data/system/packages.xml 的 SHA256
`bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24`
与 inode/mtime `2839526:1798624222` 不变，结束本包 UID 零进程。
没有使用 su，所有手机写入仅本应用 /data。

## 构建与当前产物

一次完整打包也已通过，782 个输入、312,965,509 字节：

```sh
JAVA_TOOL_OPTIONS=-Xmx384m python3 -B gfxprobe/tests/local_sf/pack.py \
  /home/a1/android-container-reference/guest13/erofs_out \
  --system --core-boot-image --output gfxprobe/out/public-native/rebuilt/system.zip
```

- 手机与 gfxprobe/out/public-native/system.zip 完全相同，459,173,660B，SHA256
  `83f83414fda9d0c7056258c91efcc9469dd82ef1271b03d0bb6fdef8a21d2026`。
- 完整重建包 SHA256
  `7d0ea0762a13b061d3ec1dc04ffc8b1867a5d20068f291a4770c0e37e34dc0d8`；
  与部署候选的全部代码相同，仅属性区和初始 Settings XML 两项不同。未部署此重建包。
- 两包 ZIP 检查通过，153 项输入逐一核对；手机解包后 315 个运行路径摘要检查通过。
- 宿主仍为 gfxprobe/out/merged-post/host/container.apk。日志/域/DOM/截图在
  gfxprobe/out/local/browser-ui-20270102-142629/，准备与回退材料在 gfxprobe/out/public-native/。

独立系统尚未完成：原 260 项 system/lib64 初筛中还有 108 项未切换，
其他命名空间、供应商 HAL 与 services.jar 未选类也仍需处理。
下一步集中剩余基础/图形依赖与 HAL，不重跑无关长回归。
音频后端、Keystore/KeyChain/downloads、独立 Linux UID 隔离等缺口仍保留。

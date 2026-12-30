# M5：宿主输入法进入客体原版浏览器

原版 WebMonkey v04.13.02 / 客体 WebView 109 已接通手机现用中文输入法。
普通启动下，实际点按拼音 `nihao` 并选中“你好”，文字进入客体网页 input；
另一轮自动检查通过标准宿主 InputConnection 验证组合、编辑和焦点切换。
目标浏览器、WebView APK 和 framework/JAR 均未修改。

## 实现

链路：手机现用输入法 → 宿主 GuestInputView / InputConnection → 当前会话继承的
SOCK_SEQPACKET → 客体 SystemServer broker → 自研标准 InputMethodService →
当前客体应用的 InputConnection。客体 IME 不创建第二套键盘窗口；宿主窗口
随软键盘调整尺寸，触摸继续按实际 SurfaceView 尺寸映射。

- 新增客体 `io.androidcontainer.ime/.BridgeIme`；仅在客体 SettingsProvider 中
  启用和选择它，不修改手机默认输入法或其他宿主设置。
- broker 仅接受已安装桥接 IME 的客体 UID，后续状态检查注册 PID；IME 命令端
  只接受客体 SystemServer UID1000。客体身份由已有身份桥提供，仍共享 Linux UID。
- 每次输入焦点分配代际，宿主连接固定该代际；宿主、broker 和 IME 均拒绝旧焦点
  命令。SystemServer 到 IME 使用 oneway Binder，结果通过序号确认和状态回报。
- C / Java 双侧校验消息头、长度、操作码和 UTF-16 单元。单条正文与周边快照
  上限4096单元，长编辑器以 offset 转发绝对选区。batch 上限32，输入队列限额128。
- 支持提交、组合、结束组合、UTF-16与码点删除、选区、组合区域、editor action、
  按键及 batch。后台/关闭结束组合，释放连接；不把输入正文写入会话日志。

参考 Android InputConnection / InputMethodService 接口及 Oronix 的宿主输入连接
职责划分；未复制其 Wayland/X11 实现，也未引入相关协议。

## 真机结果

marble / Android13 / Adreno725；宿主和登记客体进程均在普通 `untrusted_app`，
Linux UID10227。未使用 su，手机写入仅限自家 `/data`。

| 检查 | 实际结果 |
| --- | --- |
| 手机现用中文键盘，普通启动 | 点按拼音和候选，网页 DOM 为“你好”；非 instrumentation 会话 |
| 标准 InputConnection 自动检查 | 最终19项通过，独立网页观察到26条 DOM 事件 |
| 组合与编辑 | ni → nihao → 你好；emoji提交/码点删除、选区替换、组合区域替换通过 |
| 焦点 | TAB切换第二输入框；旧连接的 STALE 提交被拒绝 |
| 长文本 | 4500字符、4096单元周边窗口、非零offset、跨缓存选区和清空恢复通过 |
| 最终正文 | 第一框“中文”，第二框“第二框” |
| 图形与退出 | HWC84帧，主codec50帧；19个登记客体PID全部回收 |
| 错误检查 | 无FATAL EXCEPTION、输入桥失败或codec拒绝；所有脚本判据通过 |

自动检查由自家 instrumentation 调用宿主 InputConnection；客体状态回报与独立
HTTP DOM observer共同验算。UiAutomation仅截图。该轮56.3秒是整个测试用时，
不是冷启动耗时。此前15项基础轮与普通中文键盘会话分别留档，统计不混用。

[普通中文键盘实屏](../gfxprobe/evidence/2026-12-30-marble-browser-input.webp) ·
[最终结果摘要](../gfxprobe/evidence/2026-12-30-marble-browser-input.txt)。
完整原始日志、DOM事件、运行域和截图在忽略入库的
`gfxprobe/out/local/ime-20261230/`，基础轮在其 `basic-check/`。

## 构建与复跑

仓库根目录；参考镜像只读，系统ZIP写入宿主私有数据：

```sh
cd gfxprobe
bash tests/build_hidl.sh /home/a1/android-container-reference/guest13/erofs_out
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system
```

本轮已完整更新宿主APK并投放最终 `files/local-system.zip`，两者均需匹配。
安装使用 `adb install --no-incremental -r`；不清除宿主数据。之后仓库根目录：

```sh
python3 gfxprobe/tests/local_sf/ime_check.py 192.168.31.124:5555
```

脚本启动本地HTTP夹具和本轮adb reverse、检查真实客体WebView、退出并确认
登记PID回收，最后撤销自己的reverse。不要与已有客体会话同时运行。
本机消息边界检查已通过ASan/UBSan；NDK、Java和完整APK构建已通过。

最终产物SHA256：

```text
container.apk     cd2f7d164e55d8ea5a2fd754092367c3481a0e6d1a1e9cfde4a68266df4c4e1b
local-system.zip  7a3baff1c2df1712ca9d8aa2505d8b71d87945a44cb3cd9fd126f2c47e41fe57
ime.apk           4c324f1b6b73b0a9d654647ee910266dce1aaded6f0f883156d59703906ce6e1
```

## 当前边界与下一步

密码类型已实现不回传客体现有密码正文、宿主局部镜像遮蔽，但尚未单独真机验收。
富文本/commitContent、手写、cursor-anchor及通用剪贴板尚未提供或验证；
不能把浏览器通过等同所有输入法API兼容。Framework/ART/定制libc/socket Binder
仍来自兼容镜像；图形桥、自研输入桥和公开gfxstream codec不需要两仪私有图形宿主。
loader/假根线本轮未改，无需Debian。

基本桌面、真实应用启动/返回、应用HWUI、外网和中文输入均已有真机结果。
距离包含状态栏、导航栏、通知、最近任务的完整桌面，主缺口是SystemUI及系统侧
绘制/窗口协作，不能继续将“桌面未启动”作为现状。下一轮集中：

1. 补SystemServer自身的HWUI接入，围绕现有任务快照/转场关闭点验证必要的窗口、
   buffer和context寿命；不预先假设只需打开开关。
2. 引入已有镜像的SystemUI及其实际依赖，检查特权、Zygote派生和服务启动；
   验收状态栏/导航栏、通知、HOME/返回和最近任务，逐项报告真实结果。
3. 将冷启动、前后台恢复与连续应用切换组成桌面验收，定位仍有的阶段550偶发失败。

网络状态回调/切换、DownloadProvider/MediaProvider、音频与其他外设仍在后续清单；
ES3、任意AHB/YUV、异步native fence也未完成。完整桌面目前没有可靠工期，
应先完成SystemServer HWUI和SystemUI首次运行，再依据实际阻点给时间估计。

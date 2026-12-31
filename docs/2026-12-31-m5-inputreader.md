# Android 13 客体输入：AOSP InputReader + 自研 VirtualHub

[上一版](2026-12-31-m5-art-framework.md)直接用 SDK 的 libinputreader 会因缺少 CAP_BLOCK_SUSPEND 退出。现在默认 `--system` 不再打包兼容样本的 libinputreader；SDK 和旧版原生 EventHub 都不参与构建。仅构建 `frameworks/native` 的输入组件，不编系统镜像，不申请宿主权限。

- [构建脚本](../gfxprobe/tests/local_sf/build_reader.py)复用平台 Binder 校验过的 `android-13.0.0_r1` 源码与 NOTICE，在临时目录只保留 InputDevice 的键盘 mapper 创建逻辑，编译 InputReader、InputDevice、InputMapper、KeyboardInputMapper、PeripheralController。仅导出 SDK InputFlinger 实际要求的 `createInputReader`，构建时校验符号。依然链接客体的基础共享库。
- [VirtualHub](../gfxprobe/tests/local_sf/server/virtual_hub.cpp)实现 AOSP EventHubInterface，处理虚拟键盘 -1 的登记、重扫、超时和唤醒。不扫描宿主设备树，不请求阻止宿主休眠。没有物理输入设备、传感器、灯或振动器。来自宿主窗口的触摸和返回键仍经 InputBridge → InputManager → 客体 InputDispatcher；IME 走客体 InputConnection，不把注入事件重复送给 Reader。
- SDK r02 提供 `libinput`、`libinputflinger`、`libinputflinger_base`、`libinputreporter`、`libinputservice` 及 `Virtual.kcm`、`Generic.kl`。SDK 文件按清单核验，现场解包后的 reader 与本机编译产物比对。HOME 通过 Android API 读取虚拟键盘，核验 `a` 和 Shift+A 字符值，不依赖日志中的设备名称作结论。

按[上一版构建步骤](2026-12-31-m5-art-framework.md)重建客体和 HOME，宿主 APK 不变。`tests/build_hidl.sh` 已包含 reader；仅改此模块可用 `python3 tests/local_sf/build_reader.py "$root"` 后重新打包。浏览器测试需要已有的 WebMonkey 导入和含 ImeCheck 的宿主，使用临时 ADB reverse 和 `files/b-test`，不再使用正式 `files/b`。

```sh
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/ime_check.py "$serial"
```

2026-12-31 marble，Android 13，普通应用域。离屏 35 秒 61 帧、2698 命令，101 条路径、6 HAL、8 项权限、HOME、phase 1000、开机广播、键盘 97/65、AppSearch 和闹钟通过。实屏 WebMonkey → WebView 19 项输入检查、26 条 DOM 上报，中文、组合输入、emoji 删除、选区、焦点切换和 4500 字符通过；21 个客体 PID 全退。记录位于本机 `gfxprobe/out/runtime33/reader-boot.log`、`gfxprobe/out/local/ime-20261231-154907/`。键盘验证未覆盖外接设备、实体扫描码或本轮单独的触摸导航。此时 `libandroid_servers.so`、Framework、系统服务、SystemUI 和部分 HAL 仍来自兼容样本。

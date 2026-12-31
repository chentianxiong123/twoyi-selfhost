# Android 13 系统桌面：平台 Binder 源码替换（2026-12-31）

默认 `local-system.zip` 的 `system/lib64/libbinder.so` 已换成公开平台源码单独编出的 arm64 运行库。
连同[上一轮的三个位置](2026-12-31-m5-vndk-binder.md)，系统包中两份 Binder 和两份 HIDL 均已替换。
APK 中非系统演示包仍留着四个旧库，仅显式 `nativeBinder=false` 的系统会话恢复它们。失败不自动回退。

## 构建边界

[build_platform.py](../gfxprobe/binder/build_platform.py) 校验 [frameworks/native android-13.0.0_r1](https://github.com/aosp-mirror-neo/platform_frameworks_native/tree/583dd3a83a7a969dd765b41c494468145bd1b4d9/libs/binder)
归档 SHA-256 `c821e65cc51cfe34eab0a16f87ed9754f2539826b3f9cbf3ec0f1aeffa1ca6e7`，只提取 `libs/binder` 和 NOTICE，最多两路编译。
按 Android.bp 编译 32 个源文件和 5 项 AIDL，保留 `IPermissionController`、`PermissionController`、`PermissionCache`、`IServiceManager` 权限逻辑。
使用 SDK Build Tools 34.0.0 的 C++ AIDL 实现、VNDK 33 同版本接口声明和 Binder UAPI、NDK 28.2 API 33；由客体提供共享 libbase、libutils、libcutils、liblog、libc++ 和 Bionic。
显式链接 compiler-rt 的 `emutls.c.o`，满足 SurfaceFlinger、HWUI、libstagefright 的 `__emutls_get_address@LIBBINDER`。

平台编译不定义 `__ANDROID_VNDK__`，保留 AOSP 的 `SYST` Parcel 头、系统稳定性和 `/dev/binder`；供应商仍使用独立 `/dev/vndbinder`。
仅在源文件临时副本中将 ProcessState 和 IPCThreadState 的驱动调用接到 `libcontainer_binder.so`。普通文件、Parcel blob 不改。
Registry、SystemServer 适配库、Zygote 直接链接新平台库。权限策略仍校验调用 PID、UID 和权限名。客体共享 Linux UID，用户态传输不等于内核隔离。

## 真机结果

marble，`io.androidcontainer.localsf`，`untrusted_app`、UID 10227，隔离根 `files/b-test`。仅写自家 `/data`，未用 su，未改宿主分区、正常用户会话、原镜像或 loader。
首轮调试配置逐事务输出，启动至输入服务后出现 `Pure virtual function called!`，SystemServer 提前退出。切换 `-DNDEBUG` 后以下测试均通过；未独立定位调试版崩溃栈，未做长压测。

- 发布配置两轮离屏各 35 秒，76 帧 / 3533 命令、58 帧 / 2722 命令。权限 8 项、6 项 HAL、独立观察进程、SystemUI 单次启动、HOME、phase 1000 和 BOOT_COMPLETED 通过。末轮在兼容会话后运行，确认恢复公开库。
- `out/local/resolver-20261231-122237`：默认 HTTPS，85 帧，WebMonkey PID 17320 同时命中公开 Binder 和自研 DNS。`122444`：显式旧 Binder 和旧 DNS，80 帧。两轮 example.org 中英文正文均可见，其他文字仍有缺字，各跟踪 20 个 PID，正常退出零残留。
- 真机私有目录读回平台库 SHA-256：默认及回退后重启为 `d9532ef64889ece3340b4854efc289a7e89378421b2f4989912afa2ab2c22cc2`，回退为 `1144cbcda8cf095f26b2da6da2c4d93c76ceeda223f0e4e0fa52e555a7f6056f`。按 PID 检查目录、SystemServer、SurfaceFlinger、观察者、Zygote 子进程和浏览器，删除任一主要角色连接标记的离线负例被拒绝。

仍有非阻断日志，包括 `com.android.shell` 启动请求失败、部分系统服务缺失和两种模式均有的空字符串读取提示。定制 Bionic、Framework、ART、部分 HAL 仍来自兼容镜像。下一步分离定制 Bionic 依赖，先核对当前系统包实际用到的私有接口，再考虑预制 Lite 镜像。

在 `gfxprobe/` 目录，沿用已生成的 `out/local-activity.zip` 和私有应用库内的 WebMonkey：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py 192.168.31.124:5555 --install --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --legacy
python3 tests/local_sf/system.py 192.168.31.124:5555 --staged --home --window --seconds 35
```

# 系统桌面：公开 HIDL 与供应商 Binder（2026-12-31）

默认 `local-system.zip` 四个同名库位置中，三个已移除镜像实现：

| 客体路径 | 当前实现 | 真机检查 |
|---|---|---|
| `system/lib64/libhidlbase.so` | AOSP VNDK 33 arm64 | 目录、SystemServer、SurfaceFlinger、独立观察进程 |
| `apex/com.android.vndk.v33/lib64/libhidlbase.so` | 同一公开实现 | Allocator、Composer、ConfigStore 注册 |
| `apex/com.android.vndk.v33/lib64/libbinder.so` | AOSP VNDK 33 arm64 | Composer 连接用户态 `/dev/vndbinder`；未单独测跨进程 vendor 业务事务 |
| `system/lib64/libbinder.so` | 原镜像上层库 + 公开传输 | 仍依赖平台权限 API |

[AOSP VNDK 快照](https://github.com/aosp-mirror-neo/platform_prebuilts_vndk_v33/tree/d79ad875113d34c9665a65b8a33dcf7a4fb7dcf1/arm64/arch-arm64-armv8-a/shared) 的 `vndk-sp` 和 `vndk-core` 是运行库。
[构建脚本](../gfxprobe/binder/vndk.py) 固定来源、SHA-256 和 NOTICE，已验证空缓存下载。只改输出副本：
HIDL 的 `__open_2/ioctl/mmap`，供应商 Binder 另有 `access`。导入转向[适配库](../gfxprobe/binder/guest.c)，
普通文件和 Parcel 内存仍用 libc。初次用 patchelf 改名后有 582 个导出符号换位，启动时两目录均 SIGSEGV；
现原位更新未定义符号名和对应版本，逐项对照动态符号索引，保留 Android 打包重定位。
APK 内非系统演示包仍含旧库；仅显式 `nativeBinder=false` 从该包提取三个旧库到本次客体，失败不自动回退。

**下一步是平台 `libbinder`。** 对照真实依赖，VNDK 版缺 `checkPermission/checkCallingPermission`、
`PermissionCache`、`PermissionController`、`IPermissionController/BnPermissionController` 等；
SurfaceFlinger、libgui、libsensorservice、libmediautils、service.incremental 和自研 Registry 等直接引用。
需要单独构建 Android 13 平台实现或补齐其公开权限代码，并检查平台/供应商 Binder 的默认驱动、
Parcel 头、服务管理器及稳定性语义，不能直接复制供应商库或假放行权限。定制 Bionic、Framework、ART、部分 HAL 仍来自镜像。

## 真机和复跑

marble，普通应用域 UID 10227，隔离测试根 `files/b-test`。只更新自家 APK 和 `/data`，未用 su，未改原镜像、宿主分区或 loader。
本机普通/HIDL 传输测试通过。最终系统 ZIP 离屏 35 秒，54 帧、2574 条命令，权限八项、六条 HAL 注册、
观察者抢注拒绝与通知、SystemUI 一次、HOME、phase 1000 和 BOOT_COMPLETED 通过。
`hwregistry_result.py` 对照启动 PID 检查角色 1–7 的公开 HIDL 连接及 Composer 的 vendor 驱动，回退时检查无这些标记。

- `out/local/resolver-20261231-003445`：默认 HTTPS 83 帧，example.org 中英文正文可见，部分其他文字缺字。
- `003155`：显式兼容 Binder + DNS，HTTPS 正文可见。中途焦点丢失，恢复后核对原 PID 续跑退出检查。
- `003904`：负例超时，当次唯一 DNS 响应返回 1 个地址。已结束测试会话。按 RFC 6761 §6.4 在解析桥本地处理完整末级标签 `invalid`，包括大小写与尾点；其他域名继续交给宿主。ASan/UBSan 测试覆盖两种传输及相似合法域名。
- `005628`：更新 APK 后默认负例 94 帧，错误 8、零地址，实屏 `net::ERR_NAME_NOT_RESOLVED`。三次成功的浏览器会话各跟踪 20 个客体 PID，退出零残留。未做长压测。

在 `gfxprobe/` 下，沿用已有 `out/local-activity.zip` 和自家应用内的 WebMonkey 导入：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py 192.168.31.124:5555 --install --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --legacy
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --negative
```

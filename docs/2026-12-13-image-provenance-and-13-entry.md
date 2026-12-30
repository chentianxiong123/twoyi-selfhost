# 镜像 provenance 与 13 入口核对（2026-12-13）

> **2026-12-30 纠正，优先于下文历史概括**：当前镜像 libc 含 `__twoyi_direct_resolver_getaddrinfo` 和 `__twoyi_dns_exchange`，并经 `twoyi_hal` 请求宿主 DNS；当前 system ZIP 中 libc 与源镜像 SHA256 相同。因此，下文“13 定制只在 framework/HAL”以及 §4 笼统称 libc 为 stock AOSP 的说法不成立。PT_INTERP、镜像来源、绝对软链与当时 bootstrap 执行结果不受此纠正影响；仅凭 AOSP 字符串/PT_INTERP 也不足以证明 linker 与上游逐字节一致。详见[本轮核对](android-container/2026-12-30-twoyi-device-bridges.md)。

## 0. 结论先行

1. **13 镜像不是 Android 0.7.5 的 guest。** `extract/ios/erofs_out` 来自 `twoyi_1.5.1.ipa`（iOS）的 `Payload/Twoyi.app/rom/system.erofs`，是 **iOS 1.5.1 的 Android guest 样本**（Android 13 / SDK33 / userdebug）。
2. **0.7.5 的 147,768 B `libloader.so` 只属于 Android 8.1 宿主**；把它套到 13 上是版本错配。13 的入口是 stock AOSP 13 linker，不是这个 loader。
3. **13 的 linker 层是 stock AOSP：** `system/bin/init` 的 PT_INTERP 是 `/system/bin/bootstrap/linker64`；`toybox`/`app_process64` 用 `/system/bin/linker64`，后者是指向 `/apex/com.android.runtime/bin/linker64` 的绝对符号链接。两仪对 13 的定制在 framework/HAL（`TwoyiControlService`、`TwoyiDisplayCutout`、`/dev/vbinder`、`/dev/twoyi-display`、gfxstream），不在 linker。
4. **资产里没有 Android 13 宿主 loader。** IPA 主二进制是 Mach-O（478,766,736 B），IPA 内没有任何 Android `.so`/`AndroidManifest.xml`。13 的宿主是 iOS 1.5.1 引擎；Android 自研若要承接这份 guest，必须自建宿主/桥接层。
5. **trace 的 `libc.so not found` 是绝对符号链接假象。** 实体存在（1,024,032 B）；原因是 `system/lib64/libc.so -> /apex/...` 被内核按宿主根解析。把链接相对化后，stock bootstrap linker 执行 `true` 退出 0。
6. **`TYLOADER` 只属于 0.5.4。** 054 guest linker 含 `TYLOADER=`；075 guest linker 含 `__twoyi_ksu_*` / `TWOYI_KSU_DRIVER_V1`；13 的 init/linker 都不含 `TYLOADER`，13 init 用 virtual uid/groups + `/dev/twoyi-display`。详见 §1.1。

## 1. 资产对照

| 包 | 大小 | guest | 关键产物 | SHA-256 |
|---|---:|---|---|---|
| `dl/twoyi_0.5.4.apk` | 209,364,444 | Android 8.1 / SDK27 | `rootfs054.7z` → `extract/054/rootfs`；`libloader.so` 51,040 B / 17 导入 | loader `da4b609d90374b28495412b3d08653570a8fe2eac28f2792721bbd14acfa4b2f` |
| `dl/twoyi_0.7.5.apk` | 221,241,766 | Android 8.1 / SDK27 | `rootfs075.tar.zst` → `extract/075/rootfs`；`libloader.so` 147,768 B / 88 导入 | loader `666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106` |
| `dl/twoyi_1.5.1.ipa` | 564M（iOS） | **Android 13 / SDK33**（guest） | `Payload/Twoyi.app/rom/system.erofs` 1,074,266,112 B → `dl/system151.erofs` → `extract/ios/erofs_out` | erofs `0685d028a8c316bdb0db4e39477fe308c45c7451f78b8a170c875b76c2947179` |

- `a0/apk-res/resources/lib/arm64-v8a/libloader.so` 的 SHA-256 与 0.7.5 一致，**不是 0.5.4**。
- 0.7.5 loader 是混淆过的：静态可见的两仪串只有 `TWOYI_ROOTFS_EXEC=GRB_V2:CODE_OPEN:EXEC_SEALED`；Ghidra 产物在 `a0/evidence/loader075-contracts.c`、`libtwoyi075-direct-launcher.c`。不能把它的路径表直接外推到 13。
- 13 镜像里的 framework/HAL 证据：`a0/evidence/guest13-custom-boundaries.json`（`services.jar` 有 `TwoyiControlService`、`framework.jar` 有 `TwoyiDisplayCutout`、字符串 `ro.twoyi.bringup_minimal`）。

## 1.1 版本矩阵：TYLOADER / KSU / virtual uid 三条线

| 版本 | guest | 宿主 loader | guest linker 关键串 | exec/身份机制 | root 依赖 |
|---|---|---|---|---|---|
| 0.5.4 | Android 8.1 | `libloader.so` 51,040 B / 17 导入 | `TYLOADER=`、`TYLOADER` | `TYLOADER` 环境协议 | **rootless 线**（未发现 KSU） |
| 0.7.5 | Android 8.1 | `libloader.so` 147,768 B / 88 导入；`TWOYI_ROOTFS_EXEC=GRB_V2:CODE_OPEN:EXEC_SEALED` | `__twoyi_ksu_begin_exec`、`__twoyi_ksu_prepare_exec`、`__twoyi_ksu_redirect_su_path`、`TWOYI_KSU_DRIVER_V1` | KernelSU 驱动重定向 exec/su | **需要 KSU/root** |
| 1.5.1 (iOS) | Android 13 | iOS Mach-O 引擎（无 Android loader） | 无 TYLOADER、无 KSU；stock AOSP bootstrap/APEX | init 的 `virtual uid`/`supplementary groups` + `/dev/twoyi-display` | **rootless virtual uid**（宿主是 iOS） |

- 因此原问题“13 rootfs init 是否用 TYLOADER”答案是 **否**：`TYLOADER` 是 0.5.4 的 8.1 协议；0.7.5 换成了 KSU；13 换成 stock linker + virtual uid。
- 对“不给 su”的硬约束：**0.7.5 这条线不能作为产品基座**；0.5.4 和 13 是 rootless 线。0.5.4 是 Android 8.1 的 rootless loader 参考；13 是 Android 13 的 rootless guest，但宿主是 iOS，Android 宿主/桥接层仍需自建。
- 这也解释了为什么 0.7.5 的 88 导入、147KB 混淆 loader 与 13 的 stock linker 对不上：它们不是同一条演进线。

## 2. 13 入口的静态事实

```text
system/bin/init           PT_INTERP = /system/bin/bootstrap/linker64   (31 B)
system/bin/toybox         PT_INTERP = /system/bin/linker64             (21 B)
system/bin/app_process64  PT_INTERP = /system/bin/linker64             (21 B)
system/bin/linker64       -> /apex/com.android.runtime/bin/linker64    (38 B 符号链接桩)
system/bin/bootstrap/linker64  1,784,760 B  sha256 884bfe30a2968f95...
apex/com.android.runtime/bin/linker64  1,784,160 B  sha256 b63e87980bccd7cc...
```

- 13 的 `bootstrap/linker64` 是 AOSP 的 bootstrap linker（字符串含 `/bootstrap`、`/system/bin/init`、`/linkerconfig/ld.config.txt`），不是两仪自定义。它和 runtime linker 是两个不同构建；`cmp` 差异大是构建布局差异，不是“两仪 patch”。
- `init.twoyi.rc` 第一行注释：`# Independent twoyi userspace. Real guest services; no Android-host broker.`；服务表是 `twoyi-system-server`、`twoyi-binder-manager`（`/dev/vbinder`）、HAL、gfxstream 等。这符合“iOS 宿主提供设备/桥接、guest 是完整 userspace”的结构，不是 Android 0.7.5 的 broker 结构。

## 3. 绝对符号链接与 libc

trace 关键行：

```text
openat(-100,"/home/a1/twoyi-work/extract/ios/erofs_out/system/lib64/libc.so",O_RDONLY|O_CLOEXEC) = -1 errno=2
```

- `system/lib64/libc.so` 是绝对软链 `-> /apex/com.android.runtime/lib64/bionic/libc.so`；内核按**宿主**根解析，`/apex` 不是 `<rootfs>/apex`。
- 实体存在：`<rootfs>/apex/com.android.runtime/lib64/bionic/libc.so`，1,024,032 B。
- 用 `selfhost-research/android13-path-overlay` 把 `libc/libm/libdl/libdl_android` 改成相对链接，stock bootstrap linker 执行 `true` **rc=0**：

```sh
ROOT=~/twoyi-work/selfhost-research/android13-path-overlay
~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64 -L "$ROOT" \
  "$ROOT/system/bin/bootstrap/linker64" "$ROOT/system/bin/true"; echo rc=$?
```

- 含义：P1 路径层只改 `openat` 首路径不够；最终分量是绝对软链时仍需处理。两条可行路线：
  1. **镜像层归一化**：把所有绝对软链改成相对（overlay 已在做，需补全）；
  2. **handler 解析**：`O_PATH|O_NOFOLLOW` 打开最终分量 → `readlinkat` → 绝对目标重新按 guest root 解析 → 再打开。中间分量也需逐段处理。
- 对本项目（不允许 namespace/chroot/proot）来说，**镜像归一化是最稳的底座**；handler 解析作为运行期兜底。

## 4. 对自研路线的影响

- **不要把 13 样本当 Android 0.7.5 的 drop-in guest。** 0.7.5 只能承接 8.1；13 的宿主是 iOS 1.5.1 引擎（Mach-O），资产里没有 Android 13 宿主。
- **13 样本仍可作为 guest 侧 fixture：** stock AOSP 13 linker/libc/ART/framework/HAL 是真实的；用它验证路径层、exec、bootstrap 顺序、绝对软链策略是有价值的。
- **真正的产品缺口是宿主/桥接层：** `/dev/vbinder`、`/dev/twoyi-display`、gfxstream minor 6、`TwoyiControlService` 的宿主侧契约。0.7.5 的 Android 宿主只到 8.1；要做 13 产品，需要新建或移植这一层。
- **loader shim 的目标要改成 13 stock linker**（bootstrap/runtime），不是 0.7.5 的 147KB libloader；0.7.5 loader 只作为 8.1 参考。
- M1 最小 rootfs 已落地：`docs/2026-12-13-guest13-min-rootfs.md`、`path-trap/tools/make_guest13_min.py`、`path-trap/guest13-min.manifest`（23 文件 / 8,726,339 B，QEMU_RC=0）。

## 5. 证据边界

- 【已证】文件大小/SHA-256、PT_INTERP、IPA 主二进制为 Mach-O、IPA 内无 Android `.so`、libc 实体存在、overlay + bootstrap linker `true` rc=0。
- 【推断】13 的宿主桥接契约来自 iOS 1.5.1 引擎；Android 侧需要自建等价层。具体协议仍需从 `a0/evidence/ios151-*` 与 `guest13-custom-boundaries.json` 继续抽取。
- 【未知】是否存在未下载的 Android 13 宿主 APK；Enforcing 真机下的 seccomp/exec 行为；13 guest 在 Android 宿主上的完整冷启。

## 6. 复现命令

```sh
ssh debian '
cd ~/twoyi-work
sha256sum dl/twoyi_0.5.4.apk dl/twoyi_0.7.5.apk dl/twoyi_1.5.1.ipa dl/system151.erofs
unzip -l dl/twoyi_1.5.1.ipa | grep -E "Payload/Twoyi.app/(Twoyi|rom/system.erofs)"
for f in extract/ios/erofs_out/system/bin/init \
         extract/ios/erofs_out/system/bin/toybox \
         extract/ios/erofs_out/system/bin/app_process64; do
  echo "## $f"; readelf -p .interp "$f"
done
ls -l extract/ios/erofs_out/system/lib64/libc.so
readlink extract/ios/erofs_out/system/lib64/libc.so
stat -c "%s" extract/ios/erofs_out/apex/com.android.runtime/lib64/bionic/libc.so
'
```

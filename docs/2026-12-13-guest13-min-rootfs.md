# 13 最小可重定位 rootfs（M1，2026-12-13）

## 0. 目的与边界

给 loader shim / App TRAP 一个**真实 13 文件树**的 fixture：路径布局与真实镜像一致（`/system`、`/apex`、`/linkerconfig`），但只含 `toybox true` 所需的最小闭包，且**没有绝对符号链接**，可整体搬到 App 私有目录。

- 来源：Debian `~/twoyi-work/extract/ios/erofs_out`，即 `twoyi_1.5.1.ipa`（iOS）里的 Android 13 guest 样本（SDK33）。
- 这是 **guest fixture**，不是 Android 13 产品宿主；宿主/桥接层仍待自建。
- QEMU `-L` 成功只证明 rootfs/链接归一化正确，**不等于 Android 设备通过**；设备上必须由 shim + TRAP 承担 `-L` 的角色。

## 1. 生成方式

```sh
# Debian
python3 path-trap/tools/make_guest13_min.py \
  ~/twoyi-work/extract/ios/erofs_out \
  ~/twoyi-work/selfhost-research/guest13-min
# SUMMARY files=23 bytes=8726339 manifest=.../guest13-min.manifest
# QEMU_RC=0
```

脚本做三件事：

1. 从 `system/bin/toybox`、两套 stock linker、`ld.config.txt` 出发，用 `readelf -d` 递归求 `DT_NEEDED` 闭包；
2. 解析 guest 绝对软链时**只在 guest root 内重定向**（绝不跟随宿主 `/apex`），把实体拷到真实路径；
3. 把请求路径变成**相对软链**，并生成 `F/L` 清单（大小 + SHA-256 / 链接目标）。

## 2. 文件集（23 项，8,726,339 B）

| 类别 | 路径 | 说明 |
|---|---|---|
| linker | `/system/bin/bootstrap/linker64` | stock AOSP bootstrap，1,784,760 B，`884bfe30…` |
| linker | `/apex/com.android.runtime/bin/linker64` | stock runtime，1,784,160 B，`b63e8798…` |
| linker 别名 | `/system/bin/linker64 -> ../../apex/com.android.runtime/bin/linker64` | 相对软链 |
| 主程序 | `/system/bin/toybox` | 502,072 B，`762bf17e…` |
| applet | `/system/bin/true -> toybox` | 相对软链 |
| libc | `/apex/.../bionic/libc.so` | 1,024,032 B，`3c5c0666…` |
| libc 别名 | `/system/lib64/libc.so -> ../../apex/.../libc.so` | 相对软链 |
| libm/libdl | `/apex/.../libm.so`、`libdl.so` + `/system/lib64/` 相对别名 | |
| toybox 直依赖 | `libcrypto`、`libz`、`liblog`、`libprocessgroup`、`libselinux` | 全部实体 |
| 传递依赖 | `libbase`、`libc++`、`libcgrouprc`、`libpackagelistparser`、`libpcre2`、`ld-android` | 全部实体 |
| 配置 | `/linkerconfig/ld.config.txt` | 162,075 B，`c3482462…` |

完整清单：`path-trap/guest13-min.manifest`。

关键事实：

- `toybox` 的 `DT_NEEDED` 有 8 个：`libcrypto.so`、`libz.so`、`liblog.so`、`libprocessgroup.so`、`libselinux.so`、`libc.so`、`libm.so`、`libdl.so`；只拷 libc 不够。
- `libselinux` 拉入 `libpcre2`；`libprocessgroup` 拉入 `libbase`/`libcgrouprc`/`libpackagelistparser`/`libc++`；脚本已覆盖。
- `bootstrap/linker64` 与 `runtime/linker64` 自己无 `DT_NEEDED`（静态 PIE）。
- 最小 root 内**没有绝对软链**；`system/bin/linker64`、`system/lib64/lib{c,m,dl}.so`、`system/bin/true` 全是相对软链。

## 3. QEMU 验证

```sh
ROOT=~/twoyi-work/selfhost-research/guest13-min
~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64 -L "$ROOT" \
  "$ROOT/system/bin/bootstrap/linker64" "$ROOT/system/bin/true"
# rc=0（true 不打印）
```

- 结果：`QEMU_RC=0`；`-strace` 不再出现 `library "libc.so" not found`。
- 这同时验证了：`toybox` 的 8 个 NEEDED 闭包完整、`ld.config.txt` 可解析、相对软链在 root 内可解析。

## 4. 对 P1 的意义

- 真实 13 的路径集是 `/system`、`/apex`、`/linkerconfig`、`/data`、`/odm`、`/vendor`；不是 App 私有目录的合成前缀。
- 在 Android 上，内核不会像 QEMU `-L` 那样把 `/system` 重定向到 App 目录；必须由 **shim + seccomp TRAP** 完成：
  - `AT_FDCWD` 绝对路径 → `rootfd` 相对；
  - 宿主 root 前缀路径（linker 经 `/proc/self/fd` canonicalize 后得到）→ 剥前缀；
  - `/proc`/`/dev`/`/sys` 透传；
  - `/proc/self/exe` 需要伪造为 guest linker 路径，否则 linker 从 shim 路径推导 root 会错。
- 最小 root 8.7 MB，可作为 probe APK 的 asset；真实 13 rootfs（1.0 GB）留在 Debian，不塞 APK。

## 5. 下一步

1. **M2 loader shim**：静态 arm64，`main(root, exe_rel, args...)` → 映射 guest exe + guest linker → 构造 auxv/stack → 装 `AT_FDCWD`-only TRAP + SIGSYS handler → 跳 linker entry（不 exec，避免 handler 重置）。
2. **M3 设备**：App UID 10450 下跑 shim + 最小 root，验收 `true` 退出 0、TRAP 命中 `/system`/`/apex`/`/linkerconfig`、`/proc/self/exe` 伪造生效。
3. **M4 真实 13 init**：最小 root 只验 toybox；init 需要更多 HAL/属性/设备，另开。

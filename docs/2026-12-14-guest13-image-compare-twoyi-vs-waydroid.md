# 13 guest 镜像对比：twoyi 1.5.1 私有镜像 vs Waydroid LineageOS 20（2026-12-14）

## 0. 结论

两套镜像都是 Android 13 userdebug，但**执行模型不同**：

- twoyi 1.5.1 的 13 镜像是**为 App UID 用户态启动**准备的：`init.twoyi.rc` 直接假设宿主
  预挂 `/data`、`no-FBE/no-MAC`、APEX 静态投影，HAL 由外部 import 提供；镜像里
  `/product` `/odm` `/vendor` 是空的，没有任何 vendor HAL。
- Waydroid 的 LineageOS 20 镜像是**给 root/LXC 容器**用的：`init.waydroid.rc` 把 HAL 服务
  跑成 `user host`，要求 `/sys/kernel/debug` 可 chmod、`/data/waydroid_tmp` 属于 host，
  vendor 里带 audio/composer/gralloc 一整套 HAL，启动前提是 mount、/dev 节点和命名空间。

我们的路线是普通 App UID 10450、进程内 shim、不 mount 不改系统分区。因此**现阶段
bring-up 用 twoyi 13 镜像**，它和 M1–M4 的 shim 天然对齐；Waydroid 镜像留作对照和
未来的公开基座。用镜像不等于用 twoyi 的私有 loader——私有 ABI 在 `libloader.so` 里，
不在文件系统里。

## 1. 固定对象

| | twoyi 1.5.1 13 | Waydroid LineageOS 20 |
| --- | --- | --- |
| 来源 | `twoyi_1.5.1.ipa` 内 `system151.erofs`（Debian `~/twoyi-work/dl`，1,074,266,112 B） | 官方频道：`lineage-20.0-20260927-VANILLA-waydroid_arm64_only-system.zip`（733,009,660 B）、`lineage-20.0-20261022-MAINLINE-...-vendor.zip`（77,356,908 B） |
| 校验 | erofs，解出 `erofs_out/` | 本机复算 SHA-256 与频道一致：system `a7806741…ccd`、vendor `b634f637…4cc` |
| 构建号 | `TQ3A.230805.001.S2` | `TQ3A.230901.001` |
| flavor | `twoyi_arm64-userdebug` | `lineage_waydroid_arm64_only-userdebug`，`ro.lineage.version=20.0-20260927-VANILLA-...` |
| 安全补丁 | 2023-08-05 | 2026-02-01 |
| 格式/体积 | erofs 解出 1,013 MB（system 840 MB + `/apex` 172 MB） | `system.img` 1.63 GB（ext4，空闲 2 块）+ `vendor.img` 235.6 MB |
| 组件量 | `/system/bin` 261、`app` 6、`priv-app` 14、`lib64` 544、`/apex` 25 模块 | `/system/bin` 1248、`app` 40、`priv-app` 72、vendor `lib64` 70 个 `.so` |
| 发行内容 | AOSP 应用 + `TwoyiBrowser`、`MiniIme` 等定制 | LineageOS 20 VANILLA（无 GApps）+ 全套 Lineage 应用 |
| SELinux | `plat_sepolicy.cil` 等完整平台策略；rc 注释声明 no-MAC | 平台策略；容器内由 LXC 侧配合 |

## 2. 容器粘合层（差异核心）

twoyi `system/etc/init/hw/init.twoyi.rc`：

```text
# Independent twoyi userspace. Real guest services; no Android-host broker.
# Static flattened APEX projection; no mount, update or verified-boot claim.
# Product capability boundary: user0/no-FBE/no-MAC and unavailable peripherals.
import /vendor/etc/init/twoyi-hal-sensors.rc
...
# Host mounts the persistent user-data filesystem before starting init.
```

- 明确写了「宿主先挂好 `/data` 再起 init」，即 init 不做 mount_all。
- “Static flattened APEX projection”：APEX 不做 loop 挂载，直接按目录投影，规避了
  unprivileged 进程无法 mount 的问题。
- HAL 是 import 式外挂，镜像里 `/vendor` 为空；外设能力由 App 侧提供或直接缺失。
- dexopt 全部降为 `verify`，不依赖可写系统区。

Waydroid `system/etc/init/init.waydroid.rc`：

```text
on boot
    chmod 0755 /sys/kernel/debug
...
service vendor.audio-hal /vendor/bin/hw/android.hardware.audio.service
    class hal
    user host
...
service vendor.hwcomposer-2-1 /vendor/bin/hw/android.hardware.graphics.composer@2.1-service
```

- HAL 以 `user host` 运行，依赖 LXC 里存在的宿主用户与 `/dev` 节点。
- vendor 里带 minigbm gralloc、hwcomposer 适配器、vndservicemanager，是完整容器 HAL 栈。
- `/system/etc/init/hw/init.rc` 是标准 AOSP 版本，包含 `mount_all`、`mount configfs/bpf/...`，
  在无特权进程里必然 EPERM。
- `waydroid.prop` 只有一句注释 `# Dummy prop files`。

## 3. 对我们路线的影响

1. **Waydroid 镜像不是“更公共所以更省事”**：它的省事前提是 LXC 特权。我们的 shim 在
   UID 10450 里跑，mount/bpf/configfs 全被内核拒绝，需要先把这些能力用用户态补出来，
   工作量反而更大。
2. **twoyi 镜像的容器适配正好是我们要的形状**：数据目录预挂、APEX 静态投影、HAL 缺失
   可接受、no-MAC。M1–M4 的 linker handoff、路径 TRAP、exec 二次 handoff 都是在这套
   镜像上验证的，继续用它做 init 冷启动靶子，变量最少。
3. **长期基座另算**：twoyi 镜像是 2023-08 补丁的私有构建，不能从源码重建。产品化要么
   基于 Lineage 20/AOSP 13 源自己构建同形状镜像（保留 app-UID 适配），要么把 Waydroid
   的 vendor HAL 拆出来单独接。两者都是后续议题，不影响当前 bring-up。

## 4. 下一步（按此结论）

1. 以 twoyi 13 镜像为靶子，把 `/system/bin/init` 的最小依赖闭包拉齐，跑第一轮
   进程内 init，记录第一批失败点（预期是 property、/dev、socket 目录，而不是 linker）。
2. Waydroid 镜像保留在 `/home/a1/waydroid13/`，作为 HAL/图形阶段和“公开基座”对照，
   暂不进入启动链。
3. 若确认 init 冷启动可行，再评估把 twoyi 镜像替换为自建 Lineage 20 形状镜像的成本。

## 5. 证据位置

- twoyi：`ssh debian`，`~/twoyi-work/dl/system151.erofs`、`~/twoyi-work/extract/ios/erofs_out/`
- Waydroid：`/home/a1/waydroid13/{system,vendor}.zip|img`（SHA-256 已验证）
- 本文件的取值均来自静态读取：`build.prop`、`init.twoyi.rc`、`init.waydroid.rc`、
  `dumpe2fs` 块统计、`debugfs ls/cat`

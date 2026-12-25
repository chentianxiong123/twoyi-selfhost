# M5：独立构建的 guest 在真机提交双图层（2026-12-26）

[设备原始输出、哈希](../../gfxprobe/evidence/2026-12-26-marble-dual-layer.txt) · [构建与验收](../../gfxprobe/README.md) · [样本对照](2026-12-26-hwc-reference.md) · [上一版单层](2026-12-25-m5-client-target.md)

## 实测范围

marble Android 13。默认 `./build.sh` 用 NDK 28.2.13676358 的静态 Bionic 构建 ARM64 `frame_guest`，由应用内自研 loader 启动。`unzip -Z1 out/gfxprobe.apk` 仅见一个 guest 资产，`readelf -l -d out/stage/assets/guest13/system/bin/frame_guest` 为 ET_EXEC、无 PT_INTERP 和动态段。使用应用私有 `files/ndk-root`，不复用镜像兼容模式的 `files/guest-root`。构建 `guest13` 后再切回默认，确认五项镜像资产不残留，guest 可执行文件 SHA-256 与实测相同。此次手机运行的是默认版，兼容版仅验证构建。

**这条显示链路不依赖两仪库。** 宿主 JNI 仍用 Android 平台的 AHB、SurfaceControl，合成由手机 SurfaceFlinger 执行。guest 生产者仍用 CPU 和私有提交协议；没有启动 guest SF、加载标准 HWC2 HAL、跑 guest GPU 或验证完整桌面。

## 提交和回收

- 两进程均为 `untrusted_app`。fork 后宿主分配四块不同 inode 的 RGBA8888 AHB。底层两块 480×800、stride 768；上层两块 256×128、stride 256。沿用 [线性 backing 限制](2026-12-25-m5-client-target.md)，不能泛化到其他手机布局。
- `UPDATE` 同包交底层、上层、裁剪框和显示框。宿主核对槽位、元数据、设备号和 inode 后才用一次 transaction 提交。`KEEP` 只换底层，不重交上层也不取它的 release。`REMOVE` 在更新底层的同一笔事务中把上层脱离图层树；回调后释放本地引用。
- 总共 180 笔，5981 ms（主动限速）。上层更新 80 次，保留 80 次，序号 160 移除。guest 等待 180 个 present、178 个底层 release、79 个上层 release。NDK 规定上一缓冲已经释放时可以返回 -1；日志 `release_fd=0` 表示移除回调没有待等 FD。CPU 写完后才交帧，`acquire_fds=0`。
- 上层从 256×128 裁出中心 192×96，缩放至 guest 坐标 240×100，横向移动。宿主 SF 可见两个独立图层。合成截图归一化后，底层序号 43、95 分别对应上层计数 21、47，左边界 38、66，宽度 128、127；末帧 179 上层区域恢复底色。只抽查三张合成截图，不能声称逐帧像素均已核验。

Linux 测试沿用[上一版命令](2026-12-25-m5-client-target.md)，增加错误 inode、仍在显示的槽位、越界裁剪、FD 数量与重复移除检查。eventfd 和 memfd 只验证协议。下一步需接入实际图形生产者，检验非空 GPU acquire fence 与对应缓冲的传递。

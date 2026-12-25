# M5：480×800 client target 跨进程提交（2026-12-25）

[真机报告](../../gfxprobe/evidence/2026-12-25-marble-client-target.txt) · [运行方式](../../gfxprobe/README.md) · [上一版](2026-12-25-m5-surfacecontrol.md)

手机端不再通过 argv 传映射地址。`fork` 后 APK 才分配两块 AHB，guest 只拿到通信 socket，
通过 `SCM_RIGHTS` 接收 backing FD，再自己 `mmap(MAP_SHARED)`。图案仍是测试程序用 CPU 写入，
显示端是宿主 SurfaceFlinger。**尚未运行镜像中的 hwcomposer.twoyi.so 或 guest SurfaceFlinger。**

## 真机结果和布局差异

marble / Android 13，宿主与 guest 均为 `untrusted_app`。两个不同 inode 的显示缓冲区，
每块 2,457,600 字节。180 次提交均匹配登记的设备号、inode、槽位、格式、尺寸、stride 与帧号。
从首帧到末帧 latch 共 5982 ms（含主动限速）；guest 实际等待 180 个 present FD 和 179 个
上一槽 release FD，回执计数与宿主一致，退出 0。合成截图中帧 41、94、179 解码成功，
归一化圆心 x=120、210、40，进度条长 59、135、256。其余帧未逐帧截图。

[Debian 的原版 guest 分配记录](../loader-evidence/graphics-control/m5-gralloc-import/intel-p530-20261217/capture30/gralloc)
中，480×800 RGBA8888 的 stride 为 480，来自当时的诊断 allocator。手机 `lockAndGetInfo`
给出每像素 4 字节、每行 **3072 字节，即 768 像素**。不能按可见宽度或 Debian 的布局写手机缓冲区。

## 接口与同步边界

- `linear_buffer.c` 仅处理本应用分配的非保护 RGBA AHB。用 NDK lock 在每行首尾写入槽位与行号标记，
  同步 unlock 后从 `AHardwareBuffer_sendHandleToUnixSocket` 的附属 FD 中查找唯一匹配的
  线性 dma-buf。候选只读，核对容量和 DMA 同步，未命中或多解即失败。该方法依赖本机布局，
  不保证其他厂商或压缩格式可用，也不是 Vulkan `VK_EXT_external_memory_dma_buf` 导入。
- `client_target.c` 参考 [Android 13 HWC2 调用约定](https://github.com/LineageOS/android_hardware_libhardware/blob/0eb202d7ebd7d2410eb2f62c908c0341964a4829/include/hardware/hwcomposer2.h#L1861)，
  在 guest 内链接单显示、全帧 client target 适配器。测试生产者调用 validate → setClientTarget →
  present，使用私有 handle 和独立的 `SOCK_SEQPACKET` 协议。没有 HAL 模块入口、HIDL 服务、
  多图层合成或镜像 TWYIBF01 兼容性声明。
- guest CPU 用 `DMA_BUF_IOCTL_SYNC` 包围写入，写完才提交，因此本轮 acquire 为 -1。
  非空 acquire FD 的跨进程所有权已做本地测试，未在手机用真实 GPU 生产者验证。
  宿主 `OnComplete` 把本帧 present、上一帧 release 分开传回。严格双槽轮换，guest 先等上一槽
  release 才能重用该槽；present 单独交给调用方。末帧不重写。无宿主逐帧像素拷贝。

Linux 上可独立验证 FD 生命周期、错序回执和两类 FD 的区分（eventfd 仅用于测试，不是安卓 fence）：

```sh
cd gfxprobe
cc -std=c11 -Wall -Wextra -Werror -Iguest tests/client_target_test.c guest/client_target.c guest/frame_protocol.c -o /tmp/ac-client-target-test
/tmp/ac-client-target-test
```

下一步：恢复 Debian 镜像访问后，检查原版 gralloc 的 handle 元数据和 HWC layer 提交点。
原诊断端使用有 seals 的 memfd，与本机 dma-buf 不同；需建立同一 backing 的明确映射，
在真实 client target 产生后接入本轮 `receive_target` 对应的提交边界，并验证真实 acquire。

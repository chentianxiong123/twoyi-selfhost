# Android 13 样本：单层和多层提交边界（2026-12-26）

本地只读静态核对，样本为 iOS 1.5.1 中的 ARM64 guest。**没有运行样本 HAL，也没有在手机上发送这些 ioctl。**
这回答的是 [client target 记录](2026-12-25-m5-client-target.md) 末尾的接口问题，不能证明原版 SF 选择了哪条分支。

在 `erofs_out/system/vendor/lib64/` 执行：

```sh
sha256sum hw/hwcomposer.twoyi.so libtwoyi_gralloc.so
aarch64-linux-gnu-objdump -d -C --start-address=0x3914 --stop-address=0x43cc hw/hwcomposer.twoyi.so
readelf -Ws libtwoyi_gralloc.so | c++filt | grep -E 'RegisterBuffer|GetHostColorBuffer|UnregisterBuffer'
```

- `hw/hwcomposer.twoyi.so` SHA-256 `7fc8559c593feafbb56af91bb24e1a486d3121e4c574d10d27de8334b8a1dc15`
- `libtwoyi_gralloc.so` SHA-256 `d6a81d62c59c3c2c3e123e6dbe349992d8eaced3473673cce2f7c1361cb8b77a`

| 静态入口 | 可核对的提交点 |
|---|---|
| `twoyi_gpu_present` @ `0x3914` | clone handle、登记、取 host color buffer；`0x3ca8` 调用 `ioctl`，请求 `0xc0304c42`，编码长度 48 B。 |
| `twoyi_gpu_present_layers` @ `0x3eac` | `0x3f28` 起检查数量 1..8；循环中 `0x403c` 克隆、`0x4050` 登记、`0x406c` 取 host color buffer，`0x4084` 写入该层记录。循环后 `0x41b8` 一次 `ioctl`，请求 `0xc2684c43`，编码长度 616 B。 |

多层分支的输入步长 `0x78`，提交记录步长 `0x48`，首个 color buffer 值相对参数起点偏移 40；`40 + 8 × 72 = 616` 与清零长度及 ioctl 编码一致。未确认所有字段、返回 fence 含义或跨帧 ID 稳定性。不能把样本的 color buffer ID 当成手机的 dma-buf inode，也不能从这里推断 GPU 已产帧。

自研取舍：把帧作为提交单位，逐层核对 backing 和几何信息，使用一次宿主 SurfaceControl transaction。整帧 present 和各层上一块 buffer 的 release 分开管理。无需复制样本的私有 handle 或设备协议。

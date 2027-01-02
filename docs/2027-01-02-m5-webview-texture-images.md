# WebView 真实硬件绘制与纹理 EGLImage

补齐 `EGL_KHR_gl_texture_2D_image` 后，原版 WebView 实际进入硬件绘制：真机诊断轨迹出现 **201 次 `BrowserViewRenderer::OnDrawHardware`、220 次 `HardwareRendererViz::DrawAndSwap`**。撤掉观察代码后的生产版本完成三轮网页与桌面联测、手机 HOME 恢复和退出。原偶发滑动后点击失效仍不能宣布永久根治。

## 实现

- `guest_egl.cpp` 支持 `EGL_GL_TEXTURE_2D_KHR`、`EGL_GL_TEXTURE_LEVEL_KHR` 与 preserved 属性，并仅按宿主真实 EGL 能力声明扩展。原 AHB 图像入口继续校验登记 backing、lease 和尺寸。
- 新增进程内图像控制连接，传 source context 编号、GL 对象名和不复用的图像 ticket；不传宿主或客体指针。宿主按认证的 PID/start 查询源 context、导入 ticket，销毁还必须来自拥有该 ticket 的连接。每组最多 1024 个活动 ticket，编号溢出诚实失败。
- 图像由独立控制连接拥有，可在源纹理、源 context 删除后继续导入。texture/renderbuffer sibling 与 FBO 引用使用原寿命账本保活；保存的是当时的 backing 引用，不跟随后续同名对象或重导入。连接断开清理所属 ticket，已导入 sibling 继续持有独立引用。
- 创建者仅在源 context 属于当前线程时做 encoder 同步，不跨线程操作别人的 encoder/stream；其他线程的 GL 修改由应用正常的跨 context 同步保证。导入维持原 GL 绑定和错误，完成真实 host finish 后再替换旧 backing。
- 生成 mipmap 时上游不填各级尺寸，原生驱动确认非零级导出成功后按完整 mip chain 的 base 尺寸补足客体记录。未改 gfxstream 上游源码，未引入新私有库。

首轮真机 `out/local/browser-ui-20270102-105525/` 已实际创建并跨 context 导入纹理图像，但桌面切换达到旧的 8 条 GPU 连接上限，随后任务恢复超时，**该轮失败**。`app_render.c` 将连接上限调整为有界的 16；后两轮最高使用 slot8，即至少需要 9 个连接槽。窗口仍是 32 槽、登记 backing 仍限 64MiB，没有通过扩大窗口池掩盖问题。

## 验证

`python3 gfxprobe/codec/build.py all --run` 通过，两端 NDK 共享库链接成功，并发最多 2。新增 `codec_texture_image_test` 使用真实软件 EGL：独立且不共享的 context、无 current context 的另线程图像 broker、源对象及源 context 销毁、同名重用、ticket 销毁后 sibling 读写、renderbuffer、mipmap level1 的 1×1 红色像素、pipe lease 精确释放，以及不同 PID/start/owner、无效与过期 ticket、断连清理。既有正常/37字节分片像素往返、协议与 FBO 寿命回归也通过。软件测试不作为手机证据。

| 真机场景 | 结果 | 退出、恢复与资源 |
|---|---|---|
| `…105819/` 临时观察版本 | 三轮网页滚动、翻页、BACK、HOME、Fossify、最近任务全部通过，exit0 | 106.9秒，726帧/220输入，21 PID回收；手机HOME恢复0.498秒，同PID/document |
| `…110139/` 最终生产版本 | 同一正式脚本三轮与手机HOME恢复全部通过，exit0 | 102.9秒，736帧/221输入，21 PID回收；恢复0.547秒，同PID/document |

两轮分别通过，不合并为一次六轮。均无 codec 拒绝/失败、连接耗尽、FATAL或应用ANR。两轮窗口记录峰值均为21槽、36,710,656B；这不是整个进程或全部 GPU 内存的上限。最终生产准备复用784项，更新后的库及属性区共写11,480,016B，stage263ms/prepare336ms；首次DOM6.590秒，都是单次观察，不声称冷启动提速。

诊断轨迹有202个 `DidPrepareTiles` 样本：196个硬预算为26,214,400B（25MiB），6个为0，全部 `did_oom_on_last_assign=false`。前轮轨迹是396个全0、无 `OnDrawHardware`；两轮时长与内容不同，不作吞吐性能对比。没有强制修改 Chromium gate 或瓦片预算，硬件绘制来自实际接口补齐。生产复核没有注入观察代码。

## 当前现场与复跑

- 宿主：`gfxprobe/out/texture-image/host/container.apk`，SHA256 `7a1d1bc5ccb9de9ca8ce916a163e414e91aa8a212981a5ea200e499dfb972869`。相对旧生产 APK 只更换 codec host 与包含连接上限的 localsf 两库。
- 系统载荷：`gfxprobe/out/texture-image/final/system.zip`，280,268,284B，SHA256 `4c70b4fc347a18d7c8db8da9945129fd2a00a30ff8e779f4056dc2139c311e98`；相对前轮生产内容仅更新 `vendor/lib64/egl/libGLES_codec.so`。手机ZIP与提取后的库均已校验。旧默认和前轮候选保留。
- 生产 bootstrap 仍为 `8152ec2e…511a84`，system/vendor 两份 Binder 仍为 `2eeec11c…9ebb3`。临时 bootstrap 已从 ZIP 和提取目录撤回，正常 b 的 packages.xml SHA/inode/mtime 不变；结束 UID10227 零进程，无临时锁、观察标记或本轮 ADB 端口。
- 两次必要的宿主覆盖更新，没有卸载或清数据；全ZIP上传0次，四次尾部更新合计6,072,855B，另原子恢复bootstrap51,540B。所有设备写入均在本包 `/data`，无su，不碰宿主system/vendor。保留-Xint、关闭JIT、显式核心启动镜像。

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py \
  192.168.31.124:5555 --persistent --host-resume --rounds 3
```

此命令使用现有安装和载荷，不安装宿主或上传ZIP。其他 system runner 继续用 `--staged`，防止旧默认包覆盖当前候选。

[机器记录](../gfxprobe/evidence/2027-01-02-webview-texture-images.json)保留两轮边界、硬件事件计数、失败首轮与最终摘要。未宣布完整EGL扩展一致性、任意应用/格式兼容或原偶发点击问题根治；剩余兼容组件去依赖也未因本轮自动完成。下一步集中硬件绘制下的浏览器连续使用与剩余输入故障，再处理过多同步屏障的开销。

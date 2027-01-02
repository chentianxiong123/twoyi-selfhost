# 浏览器返回跳位与硬件绘制入口

本轮修正连续使用测试页的文字锚点，生产版本完成三轮完整网页/桌面联测及手机 HOME 恢复。引擎、宿主 APK、系统载荷仍是上一轮生产版本；**原偶发点击失效尚未确认根治**。另已查到 WebView 硬件绘制的一项明确实现缺口：从 GL 二维纹理创建 EGLImage。

## 返回偏移的原因与修正

生产现场 `out/local/browser-ui-20270102-102133/` 第一轮翻页、BACK 均成功，但 scrollY 从 643.2 返回到 615.2，严格位置检查失败。带临时输入/渲染观察的 `…102430/` 第一轮完整通过，第二轮从 1076 返回到 1048，同样偏移 -28 CSS px。后者前后视口、标题、首尾卡片尺寸及文档高度一致，不是页面变高或坐标缩放变化。

固定 Chromium 109.0.5414.123 的 [FrameLoader::SaveScrollAnchor](https://github.com/chromium/chromium/blob/109.0.5414.123/third_party/blink/renderer/core/loader/frame_loader.cc) 保存选择器及相对偏移；[ScrollAnchor::RestoreAnchor](https://github.com/chromium/chromium/blob/109.0.5414.123/third_party/blink/renderer/core/layout/scroll_anchor.cc) 用元素包围盒恢复。源码明确说明：选择器不能直接定位文字节点，可能找到父元素并损失精度。原夹具将标签作为 section 的直接文字节点，section 顶部内边距正好 28 CSS px，与两次偏差吻合。未直接读取内部序列化选择器，不把具体锚点对象冒称为已观测。

`continuity.html` 只给标签增加 inline span，维持原有文字、样式、绘制内容及坐标。没有设置 scrollTop、取消滚动锚定、增加点击重试、放宽位置阈值或修改浏览器。前后文档高度均为 7067.2001953125 CSS px，卡片高度均约 191.2 CSS px。

## 验证

| 现场 | 版本及结果 | 返回位置 | 退出及恢复 |
|---|---|---|---|
| `…102835/` | 临时观察版本，六轮完整网页→HOME→Fossify→最近任务通过，exit0 | 六次差值均为 0 | 166.9 秒、1416 帧、455 输入、21 PID 回收；手机 HOME 后同 PID/document，回执 0.562 秒 |
| `…103411/` | 撤回全部临时观察代码后的生产版本，三轮完整场景通过，exit0 | 三次差值均为 0 | 96.6 秒、732 帧、226 输入、21 PID 回收；手机 HOME 后同 PID/document，回执 0.495 秒 |

六轮诊断保留正式脚本的严格滚动恢复、桌面/任务/document、进程域及退出断言，另加只读 DOM 几何和 CDP 轨迹。生产复核直接执行：

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py \
  192.168.31.124:5555 --persistent --host-resume --rounds 3
```

两轮分别通过，不拼成一次九轮运行。两轮均无 FATAL/应用 ANR，codec 全部 ok=1；峰值分别为 25 槽/46,541,056B 与 24 槽/44,083,456B，仍低于原 32 槽/64MiB。生产准备复用 785 项，仅写 131072B 属性区，stage240ms/prepare330ms。这些不是多次统计性能基准。

## 下一主攻：纹理 EGLImage，而非扩大瓦片预算

六轮轨迹中的 `DidPrepareTiles` 给出硬内存预算 0，没有 `BrowserViewRenderer::OnDrawHardware` 事件；之前“View 开启硬件加速”不足以说明网页内容走了硬件绘制。

固定源码的调用链已核对：

1. [AwContents.java](https://github.com/chromium/chromium/blob/109.0.5414.123/android_webview/java/src/org/chromium/android_webview/AwContents.java) 的 `ForceAuxiliaryBitmapRendering` 取决于 native `hasRequiredHardwareExtensions()`。
2. [aw_contents.cc](https://github.com/chromium/chromium/blob/109.0.5414.123/android_webview/browser/aw_contents.cc) 返回 `can_support_threaded_texture_mailbox`。
3. [gpu_info_collector.cc](https://github.com/chromium/chromium/blob/109.0.5414.123/gpu/config/gpu_info_collector.cc) 在 Android 上要求 `EGL_KHR_fence_sync`、`EGL_KHR_image_base`、`EGL_KHR_gl_texture_2D_image` 与 `GL_OES_EGL_image`。
4. 当前 `codec/src/guest_egl.cpp` 只支持 `EGL_NATIVE_BUFFER_ANDROID` 图像源，没有实现或声明 `EGL_KHR_gl_texture_2D_image`。这是一项确实存在的接口缺口。

轨迹与辅助位图路径吻合；本轮没有直接读 native fallback 位，**没有证明零瓦片预算与偶发点击失效同因**。下一步应补真实的 `EGL_GL_TEXTURE_2D_KHR` 创建/销毁与 texture/renderbuffer sibling 导入，处理跨 context 共享、源纹理删除后寿命、错误返回及宿主能力检查。不能只加扩展字符串或强制绕过 Chromium 检查。保持现有 PID/start、句柄、lease/backing 验证，先做真实像素及寿命测试，再验硬件绘制入口和整场景。

## 现场恢复

[机器可读记录](../gfxprobe/evidence/2027-01-02-browser-scroll-anchor.json) 包含四次运行边界、返回位置及最终复核。零宿主 APK 安装、零全 ZIP 上传；临时 bootstrap 部署与撤回只上传尾部 198093B，另恢复提取后的生产 bootstrap 51540B。

手机 ZIP 仍为 `cdcc726f…1427`，b-test bootstrap 为 `8152ec2e…1a84`，system/vendor 两份 Binder 均为 `2eeec11c…9ebb3`。正常 b 的 packages.xml SHA/inode/mtime 保留；最终 UID10227 零进程，无数据备份目录、锁、观察标记或本轮 ADB 端口残留。所有设备写入均在本包 `/data`，无 su，不碰宿主 system/vendor。

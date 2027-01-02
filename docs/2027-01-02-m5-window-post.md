# 窗口提交合并与浏览器连续使用

窗口提交原先执行两组同步命令：codec finish → FINISH → codec finish → UNBIND。新增按能力协商的 `APP_GPU_POST`，在一次控制操作内完成真实 host glFinish、解绑和确认，提交/解绑阶段往返 **4→2**。codec 与控制通道之间的顺序屏障、GPU 完成后才 queue(-1)、PID/start/backing/lease 校验均保留。旧 host 未声明能力时仍走原路径。

## 结果

| 版本与目的 | 真机结果 |
|---|---|
| c0f0e8c，追查硬件绘制后的偶发点击失效 | 一次启动连续12轮全部通过；362.7秒、2758帧、855输入、21PID回收。12次翻页、12次BACK位置恢复、12次桌面/计算器/最近任务切换；手机HOME恢复0.522秒，同PID/document、无重新准备。未复现不代表永久根治。 |
| 合并提交，仅做一轮改动验证 | exit0，58.1秒、302帧、76输入、21PID回收；实际264次POST、18条codec连接均ok=1。网页翻页/BACK、桌面切换、手机HOME恢复通过，恢复0.441秒。窗口峰值19槽/31,795,456B。 |

电脑的既有像素往返、分片传输、协议、图像寿命测试通过，两端NDK链接通过。它们未覆盖新手机控制命令；264次真机POST与正常画面/退出才是新路径的运行验证。不把两次不同版本运行拼成13轮，也没有据此宣称帧率或冷启动提升。

后续按改动选择一次最短验证；偶发问题已有连续运行结果，无新失败或相关改动时不重复长测。当前不改输入桥、不增加点击重试。

## 当前载荷

- 宿主 `gfxprobe/out/merged-post/host/container.apk`，SHA256 `a2fff8e367114f842347c832ad9ab38b7f55f0d03cdc93d2c2dff7c1512c3170`。相对前轮仅替换host codec库。
- 系统 `gfxprobe/out/merged-post/system.zip`，283,132,868B，SHA256 `50929dfb9a36052aba399a11c35b40a320909c49cd3645c5520b5c3b190b09e3`。相对前轮仅更新guest codec，SHA256 `8f920e31ab1ec6d529977ed3d2b940e006f5bd14017078c16c3f55bd0b479a0c`。手机ZIP与提取后库已核对。
- 一次宿主覆盖安装，保留数据；完整ZIP上传0次，尾部上传2,933,700B。准备复用784项，仅新库与属性区写11,480,224B。
- 正常b的packages.xml SHA/inode/mtime保留；bootstrap与Binder未更改。结束UID10227零进程，无备份目录、锁、临时差量或本轮ADB端口。全部设备写入限本包/data，无su，绝不动宿主system/vendor。

复跑时使用已安装产物，无需安装或重传镜像：

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py \
  192.168.31.124:5555 --persistent --host-resume --rounds 1
```

其他system runner继续用 `--staged`，避免旧默认包覆盖当前载荷。原始记录分别在 `out/local/browser-ui-20270102-111229/` 与 `…112146/`；[精简记录](../gfxprobe/evidence/2027-01-02-window-post.json)。下一步应转向具体未覆盖的应用能力或剩余兼容组件，出现可重复故障再回到输入诊断。

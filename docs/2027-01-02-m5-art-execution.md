# 解除强制解释执行：桌面与浏览器冷启动

SystemServer 和 GuestZygote 不再传 `-Xint`，允许 ART 使用已有编译代码与
常规解释器；`-Xusejit:false`、`-Xuseprofiledjit:false`、
`-Xnoimage-dex2oat` 保留。没有新增编译器、启动镜像、服务裁剪或权限绕过，
仍使用同一公开 SDK ART、五组匹配核心镜像和公开 QPR3 框架。

## 真机结果

同一 marble / Android 13、同一持久测试 data、相同网页/桌面夹具。每次均
结束全部客体进程后冷启动，三个 APK 全部 retained，不清数据、不重新安装客体。

| 范围 | 原版一次 | 新版第一次 | 新版第二次 | 标准打包最终版 |
| --- | ---: | ---: | ---: | ---: |
| 运行文件准备 | 262ms | 270ms | 275ms | 261ms |
| framework TotalBootTime | 6664ms | 4649ms | 5140ms | 4562ms |
| 输入桥接线程到 boot-completed | 6893ms | 4830ms | 5341ms | 4720ms |
| 主机观察输入就绪 | 8.616s | 6.215s | 6.934s | 5.962s |
| 主机收到首次 DOM pageshow | 9.847s | 7.377s | 8.063s | 7.115s |
| 浏览器 Activity Displayed | 1304ms | 912ms | 973ms | 934ms |

最终标准打包版本的框架启动比这次基线少 2.102 秒，首次 DOM 少
2.732 秒。不同范围有重叠，不能相加；DOM 回报不是屏幕首帧。
这是单机一次基线、两次初始候选及一次标准打包候选的有限对照，含负载、缓存与测量波动，不是
统计性能保证，也没有达到秒开。没有把收益单独归因于 AOT 或某种解释器。

三轮新版均通过真实点击、双滑动、第二页、BACK、客体 HOME、Fossify
及最近任务恢复原浏览器；合计 941 帧、201 个输入，每轮 22 个客体 PID
全部退出。第二轮和最终版另通过手机 HOME 后台六秒再返回：0.506 / 0.510 秒确认、相同
22 个 PID/同一 document、准备日志不变。归档截图已查看，文字和图表正常；
日志未见 FATAL/ANR 或 codec 拒绝。未复跑全部应用、HTTPS、音频或熄屏用例。

现场：`out/local/browser-ui-20270102-211935/` 为基线；新版为
`214042/`、`214202/`、`214654/`（相同前缀）。分段对比保存在
`out/startup-system/comparison.json`。复现：

```sh
python3 -B gfxprobe/tests/local_sf/browser_ui.py \
  192.168.31.124:5555 --persistent --host-resume --rounds 1
```

## 定位与改动

基线准备仅 262ms、三个应用保留检查 92ms，主要时间在 Android 启动。
临时 Bootstrap 对 SystemServer 做十秒、10ms 周期 ART 采样；无溢出，
主线程启动 bootstrap 约 1.037s、other services 约 2.088s，基础字符串/
容器运算占用明显。采样后的 Looper 空闲不能算成可消除的启动阻塞。
没有据此删除公共服务生命周期或继续微调 Binder 传输。带采样轮次
`out/local/browser-ui-20270102-213507/` 不参加性能比较；诊断代码未入库、
诊断 ZIP 已撤回，手机 trace 已删除。

- `launch.c` 保留原先 JIT 关闭参数，不再用 `-Xint` 替换它。
- `server/zygote_main.cpp` 同步移除 `-Xint`，子应用沿用此模式。
- `boot33.py` 清单改为 `sdk33-core-image-precompiled-v1` / `xint=false`；
  原 ART/BCP 摘要约束不变。pack 帮助、电脑 SystemServer 入口同步。
- `art_smoke.py` 默认预编译可用、JIT 关闭模式，保留
  `--execution-mode interpreter` 用于旧模式对照。两种 VM 入口的现有
  线程/异常/反射校验通过，均加载五组核心镜像，未生成 data 下 art/oat/vdex。
  这是电脑 QEMU smoke，不替代上面的手机 app 域结果。

## 部署与构建

当前手机宿主：`gfxprobe/out/startup-system/final/container.apk`，
3,097,488 B，SHA256：

```text
a08d4eb196d519d69b07bdbef6e1c632290a29b490704b1c548a49e5eb68a9fa
```

当前手机系统：`gfxprobe/out/startup-system/final/system.zip`，
312,742,057 B，SHA256：

```text
8e1940ab734efc11fc61dbaa0d98c1c38d0f80ba105cf2745c75353afaddd63c
```

相对原 `out/public-profile/independent-system.zip` 只替换
`data/container-zygote`、`system/etc/container/boot33.json`；Bootstrap
仍为 `6a61ffe6…cb792b`，没有临时诊断。宿主覆盖安装一次，未卸载/清数据。
临时采样、初始候选和标准打包候选各上传 ZIP 尾部
182,039 / 130,743 / 135,337 B，合计 448,119 B；采样回滚使用
已保存尾部，没有整 ZIP 重传。正常 `files/b` 每次改名保护后恢复，
packages.xml 的 SHA/inode/mtime 相同；操作限本包 /data，不使用 su，
绝不碰宿主 system/vendor。原好包、正常数据均保留。

最终版使用标准 pack 注入 libcontainer_binder.so 首项依赖的 Zygote ELF，
并重测通过；前两次手工候选用的是尚未注入该依赖的裸 ELF。标准系统构建
输出 out/startup-system/rebuilt/system.zip（e5bc0ad5…8f52ff6），777 条目
与保留部署比较，原生/JAR/配置全部相同，仅五个重新打包 APK 的 ZIP 字节
不同，所有内部条目摘要相同。原生/宿主构建、五项 boot 镜像约束测试及
Python 语法检查通过。boot33 元数据变更命中 services33 保守输入集合，
本次系统打包重建耗时 180.317 秒，不是上一轮全缓存命中的 23 秒。
结束本 UID 零进程、无备份/锁/reverse 残留，部署摘要再次匹配。

下一步继续缩短公共 SystemUI 首绘与 WebView 初始化；音频、广泛应用
兼容、Keystore 和独立 Linux UID 等缺口没有由此解决。

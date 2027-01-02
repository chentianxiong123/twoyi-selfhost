# SystemUI 独立预编译与冷启动

已打通电脑端公开 SDK ART → 原版公开 SystemUI APK → 手机普通应用域加载
预编译代码。不是编译 AOSP，也没有改 SystemUI APK、增加手机编译器或开启
JIT。现为显式构建选项，尚未改成默认，避免把有限性能对照当成普遍收益。

## 实现与构建代价

`gfxprobe/tests/local_sf/dexpreopt33.py` 使用与现有五组核心镜像完全相同的
SDK r02 ART。七项编译工具输入逐项固定摘要，首次从已固定 SHA 的 SDK
归档提取；不能拿 QPR3 的编译器搭配这份 SDK ART。额外工具仅在电脑上，
手机 ZIP 只增加 SystemUI.odex、SystemUI.vdex 和输入/产物清单。

QEMU 电脑端一次正式编译 64.749 秒，2 个编译线程、Java 堆上限 384MiB；
前一次原型编译报告 Java 分配约 20MiB、native 分配约 75MiB，后者不是
整个构建进程的 RSS 上限。使用 speed、PCL[]、明确的 arm64 指令特性，
不创建 app image 或 framework boot image 扩展。正式 OAT 30,693,392B、
VDEX 299,044B。工作目录临时展开系统 ZIP，需额外约 1GiB 可用空间，
退出清理；已有公开 SDK 归档之外没有新增下载。

缓存按完整 BCP、核心镜像、ART、选中原生库、SystemUI、配置及生成器
内容建立键，并核对产物摘要；不匹配不能复用旧代码。四项新增拒绝/缓存
检查及既有五项 boot-image 检查通过。标准构建入口：

```sh
python3 -B gfxprobe/tests/local_sf/build_system.py --pack-only \
  --precompile-systemui --output-dir gfxprobe/out/dexpreopt/candidate
```

去掉 `--pack-only` 可从原生、宿主/客体应用开始完整构建。去掉
`--precompile-systemui` 保持原先系统包。没有 ADB 副作用。同输出目录、
相同输入命中预编译缓存，不重新运行 dex2oat。
标准入口已实际跑通并命中 AOT 缓存：首次因 services33 的保守依赖重建
耗时 195.159 秒，随后全部缓存命中为 25.529 秒；780 项逻辑内容与真机
测试包完全一致，报告在 out/dexpreopt/candidate/comparison.json。

## 手机结果

marble / Android 13，普通 `untrusted_app`，同一持久测试 data。

| 范围 | 上轮无 SystemUI AOT | 新版首次部署 | 新版第二轮 |
| --- | ---: | ---: | ---: |
| 运行文件准备 | 261ms | 408ms | 234ms |
| framework TotalBootTime | 4562ms | 4526ms | 3879ms |
| 主机观察输入就绪 | 5.962s | 6.514s | 5.355s |
| 首次 DOM pageshow | 7.115s | 7.439s | 6.434s |

首轮包含一次新增文件展开和构建元数据迁移；第二轮写入只有 128KiB 的
运行属性区。第二轮观察到约 0.68 秒改善，但只有这两轮和上一轮单次参考，
不宣称稳定比例；DOM 仍不等于屏幕首帧。第二轮实际 PID 31688 的
`/proc/PID/maps` 有 SystemUI.odex 的 `r-xp` 及配套 VDEX，确认运行时加载。
首次只按宿主进程名查找没有抓到；客体进程在宿主列表均显示宿主包名，
第二轮改用 guest ActivityManager 日志提供的 PID 观察。

两轮分别 345/343 帧、76/73 条输入，每轮 22 个客体 PID 全退出；真实
网页点击、滚动、第二页/BACK、客体 HOME、计算器和最近任务恢复通过，
无 FATAL/ANR。第二轮浏览器截图已查看。本轮没有另测手机 HOME、HTTPS、
音频、通用应用或其它机型。

同时补回固定公开 build.prop 已有、打包时漏选的
`ro.system.build.fingerprint`，公开 Build.isBuildConsistent 不再报告空值并
进入警告分支。未改该检查、顶层 ro.build.fingerprint 或伪造 vendor 指纹。
PackageManager 的分区扩展指纹因此首次变化，会按公开逻辑重授内部存储
权限并清理代码缓存；第二轮无此迁移。不能把它算作每次重复的提速来源。
正常 b 本轮未迁移，下次用新包启动该 data 时也会按公开逻辑发生一次。
WebView RELRO 和 WebView zygote 原本已经正常完成，本轮没有绕过它们。

现场：`out/local/browser-ui-20270102-220545/`、`220808/`；对照及运行映射
在 `out/dexpreopt/comparison.json`、`systemui-maps.txt`。
当前手机系统对应 `gfxprobe/out/dexpreopt/deployed.zip`：326,643,029B，
SHA256 `dd0de0831dd3d8ce3c14d101089a72dfb21b8dc7e94845cf511b85270ff3e6bd`。
宿主仍为 `out/startup-system/final/container.apk`，没有重装任何 APK。
系统仅上传 13,970,773B 尾部；正常 b 改名保护并恢复，packages.xml 的
SHA/inode/mtime 均不变，结束 UID 零进程，无 lock/reverse/回滚尾部残留。
所有手机写入仅本包 /data，无 su、无宿主 system/vendor 操作。

下一步集中公共 framework/SystemServer 的执行开销；不会因 SystemUI 已
预编译就声称其它 BCP、服务和 WebView Java 代码都已得到优化。

# 公开 ART 核心启动镜像候选

后续已完成[真机验证](2027-01-01-m5-core-boot-image-phone.md)：核心镜像实际加载、继承映射冲突修复及前台窗口池失败见新记录；下方保留本轮电脑阶段事实。

继[运行文件复用](2027-01-01-m5-runtime-reuse.md)后，继续减少每次启动的初始化工作。本轮只在电脑构建和运行测试，**未连接、安装、启动或写入手机**。默认系统 ZIP 和已验收宿主 APK 保留。

## 实现

当前 ART 来自 Google Android 13 default arm64 SDK r02（TE1A.220922.034 / 10940250），前五个 BOOTCLASSPATH JAR 也来自同一构建。该公开 SDK 提供与它们配套的五组核心启动文件：boot、boot-core-libart、boot-okhttp、boot-bouncycastle、boot-apache-xml，各含 art/oat/vdex，共15文件、6,031,368字节（约5.75MiB）。

- 新增 [boot33.py](../gfxprobe/tests/local_sf/boot33.py) 和15条固定[摘要](../gfxprobe/tests/local_sf/boot33.sha256)。首次从已固定完整 SHA256 的 SDK ZIP 中读取 system 分区，通过 debugfs 只读提取；不挂载、不编 AOSP、不在设备生成镜像。验证所有输出后才发布电脑缓存，后续只核对这些小文件。
- 打包前检查 BCP 的前五项及顺序、重复项，并核对当前28个 ART 模块输入（22 ELF、6 JAR）的固定摘要。变更核心 JAR、ART 版本或混入 framework 镜像扩展会拒绝打包。
- 设置客体属性 dalvik.vm.boot-image=/system/framework/boot.art。现有 AndroidRuntime 会将它用于自研 zygote 和独立 SystemServer 启动入口，不需要改 loader、宿主 native 库或启动器。
- 只加载这个匹配的核心前缀。QPR3 framework、自研 Camera JAR 和后续模块保持原样；没有引入 SDK 或两仪的 boot-framework 等镜像扩展。
- 保留 -Xint、关闭 JIT/画像 JIT、禁止启动时 image dex2oat。这一步复用预先准备的核心类与对象，**尚未解除强制解释执行，也未验证 AOT/JIT 加速**。
- pack.py 增加 --core-boot-image，必须同时指定 --system 和 --output，确保显式写独立候选。原命令的默认包行为保持。候选内 system/etc/container/boot33.json 记录来源、前缀、模式和全部摘要。

二进制仍来自公开 SDK 预制件，并非本仓库自行编译的 ART；许可证/NOTICE 沿用[现有 SDK 来源记录](2026-12-31-m5-art-framework.md)。仓库只提交脚本、校验和文档，不提交启动镜像或系统包。

## 电脑验证

[五项兼容性回归](../gfxprobe/tests/local_sf/boot33_test.py)通过：正确前缀可配置；重排/修改核心 JAR、换 ART、混入 framework 镜像、缺项/重复 classpath、损坏缓存均被拒绝；既有属性保留。

[art_smoke.py](../gfxprobe/tests/local_sf/art_smoke.py)使用电脑 QEMU user mode / cortex-a76，在隔离命名空间加载实际系统包。小型 AndroidRuntime 入口直接运行独立 Java 检查，不启动 Binder 或完整 SystemServer。普通 VM 和 -Xzygote 两种模式均测试：

| 系统包 | 普通 VM | Zygote 模式 | Java 检查 |
|---|---|---|---|
| 原包 | 0个核心 art 映射，imageless | 0个核心 art 映射，imageless | 两线程计算、已知结果、异常和反射通过 |
| 核心镜像候选 | 5个核心 art 映射 | 5个核心 art 映射 | 同样通过 |

候选日志确认 AndroidRuntime 实际采用属性指定的 -Ximage:/system/framework/boot.art，无 image-space fallback。测试以 Java 完成标记和进程 maps 判定；单独退出0不算成功。两种候选运行均未在客体 data 生成 art/oat/vdex。

这不是手机 untrusted_app 的 seccomp/SELinux 验证，也不是完整系统启动或性能验收。QEMU 耗时只保存在本地日志，不能换算真机加速比例。日志在忽略目录 gfxprobe/out/art-startup/smoke/；baseline为0-imageless-{vm,zygote}.log，候选为0-core-{vm,zygote}.log，候选汇总 results.json。

真实候选 ZIP 也通过现有 GuestRuntimeTest：

| 场景 | 复用条目 | 写入条目 | ZIP内容写入字节 |
|---|---:|---:|---:|
| 电脑首次准备 | 0 | 787 | 612,315,512 |
| 隔离测试再次准备 | 785 | 2 | 131,430 |
| 正常会话再次准备 | 785 | 1 | 131,072 |

相对原包只新增15个镜像文件和1个清单，修改128KiB属性区；其余所有条目的长度/CRC相同。启动文件后续复用，不因每次启动重写。这些数字仍不包含 Android 运行期间的日志、数据库等总写入。

## 产物与复现

候选系统包：gfxprobe/out/art-startup/local-system.zip，787条目，ZIP大小274,012,217字节；SHA256：

    2bf1186c358b71e7ba32bbb58b902a6c28307f6fe003f79bbcc88aa735e402f8

可配合上一轮的 gfxprobe/out/runtime-cache-tests/container.apk 验证运行文件复用，无需因本轮再编宿主。两者都尚未安装。原 gfxprobe/out/local-system.zip 和 out/local/container.apk 未替换。

仓库根目录执行，不调用 adb：

    python3 -B gfxprobe/tests/local_sf/boot33_test.py
    cd gfxprobe
    JAVA_TOOL_OPTIONS=-Xmx384m python3 tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system --core-boot-image --output out/art-startup/local-system.zip
    cd ..
    python3 -B gfxprobe/tests/local_sf/art_smoke.py gfxprobe/out/local-system.zip gfxprobe/out/art-startup/local-system.zip

电脑需已有 SDK/NDK、VNDK/native13头文件、QEMU user mode、bubblewrap及现有打包依赖；不依赖 Debian 远端或手机。所有编译串行运行，Java heap上限384MiB。实包复用测试沿用[前轮命令](2027-01-01-m5-runtime-reuse.md)，把可选 ZIP 参数换成候选路径即可。

## 下一步

用户允许设备验证后，再在自家 /data 的隔离会话验证镜像真实加载、现有桌面/浏览器无回归，并分别记录准备耗时和框架启动耗时。之后再决定是否启用为默认，以及是否解除 -Xint。当前不能承诺秒开；renderer Binder -14 和熄屏 ColorFade 也仍未修复。

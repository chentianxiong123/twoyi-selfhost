# 默认系统完整构建入口与 Java 内容缓存

> 后续：[启动执行模式已更新并真机验证](2027-01-02-m5-art-execution.md)。下文“解释执行配置”和部署路径是本轮历史状态。

默认系统现在可通过一个入口顺序构建原生组件、宿主/客体应用和系统 ZIP，
不传两仪样本目录。使用已有、通过摘要验证的公开来源缓存完成了一次完整
构建；不代表已验证空缓存、空工具链环境。没有调用 Debian，也没有操作手机。

## 使用

仓库根目录运行：

```sh
python3 -B gfxprobe/tests/local_sf/build_system.py
# 原生组件、宿主与客体应用已构建，只更新系统内容时：
python3 -B gfxprobe/tests/local_sf/build_system.py --pack-only
```

默认输出独立的 `gfxprobe/out/system-build/`，包含 `container.apk`、
`system.zip` 和记录本次模式、阶段耗时、产物摘要的 `build.json`。
系统包保留已验收的公开五组核心 boot image 与解释执行配置。
命令不部署手机、不覆盖此前记录的好包，不编译完整 AOSP 镜像。

`--pack-only` 复用已有原生组件和客体 APK；修改这些源码后应执行完整命令。
`--rebuild-java` 强制重建 Java；直接使用 pack.py 时可设
`AC_JAVA_REBUILD=1`。SDK/NDK、Java/smali、codec 源码、公开 Android 归档
等仍是显式构建依赖。

## 内容缓存与内存

- services33、connectivity33、netstats33、tethering33、wifi33 和 Bootstrap
  六个阶段接入 `java_cache.py`，独立保存在各自输出目录。
- 校验实际公开输入 JAR、生成器/适配器源码、Java 工具与运行时模块、
  smali/baksmali 及 manifest Class-Path 的传递依赖；Bootstrap 另校验
  javac、Android SDK JAR、D8 脚本及 d8.jar。Java 环境选项也进入缓存键。
- 命中前核对输出内容摘要；输入变化、输出缺失或损坏均重建，不依赖 mtime。
  各阶段用文件锁串行；失败先清旧标记，成功且输入未变化后原子写入新标记。
- services33 保守覆盖本目录全部 `*33.py`，可能因无关适配器改动而多重建。
  Bootstrap 重建先清理独立 classes 目录，避免已删除源码的旧 class 混入。
- 检查到 SDK D8 脚本默认传入 `-Xmx2G`，本轮在默认构建链的宿主、客体
  APK 和 Bootstrap 调用中显式设为 `-JXmx384m`。原生编译并发仍最多 2。

## 实际结果

| 阶段 | 秒 |
| --- | ---: |
| 完整入口：原生组件 | 40.589 |
| 完整入口：宿主与客体应用 | 25.219 |
| 完整入口：首次系统打包，六个 Java 阶段均未命中 | 190.372 |
| 随后 pack-only：六个 Java 阶段全部命中 | 23.328 |

完整入口合计 256.180 秒；相同系统打包阶段 190.372→23.328 秒，约快
8.16 倍、减少 87.7%。这是本机构建耗时改善，**不是手机冷启动提速**。
默认完整命令仍会构建原生组件/应用，打包仍构建公开 HAL、校验依赖并压缩 ZIP。

产物比较：

- 27 个已有 Java JAR/来源记录摘要不变，包含 Bootstrap。
- 与当前手机好系统比较，777 项无增删；772 项逐字节相同。其余 5 个自研
  APK 是重新构建后的 ZIP/签名字节变化，内部全部文件摘要一致；两侧均通过
  apksigner 校验且签名证书一致。
- 冷/热两次系统包的 777 个解压条目摘要全部相同。
- 新宿主的代码/原生库条目与好宿主相同；两个内嵌示例 APK 的内部文件内容
  相同，宿主签名通过且证书相同；外层签名条目随重打包更新。
- 缓存六项定向测试、Python/shell 语法检查及 diff 检查通过。测试覆盖同 mtime
  内容变化、输出损坏/缺失、构建失败、构建中输入变化、强制重建及 JAR 传递依赖。

本轮没有手机上传、安装或运行；手机系统仍为
`out/public-profile/independent-system.zip`（`5ab74d81…20705`），宿主仍
`out/public-equivalent/host/container.apk`，正常 `files/b` 保留。

本机最终候选 `out/system-build/system.zip` 为 312,714,600 字节，SHA256
`7e1c36d30cd823e1e42f147ec066b48948fc44f7449150cc4bc624a543f8c4ce`。
新宿主 `out/system-build/container.apk` 为 3,097,488 字节，SHA256
`737fa965f81f1f0c09ca410f8d3d716fd8203f0b354c3091d358aed44e83f30d`。

本机记录在 `out/system-build/`：`full-build.log`、`full-build.json`、
`warm-build.log`、`build.json`、`java-comparison.json`、
`archive-comparison.json`、`apk-certificates.json`、`warm-comparison.json`。
两次外层 ZIP 摘要不同，解压内容相同，不能将完整 ZIP 摘要不变当作缓存判据。

后续集中冷启动首屏耗时；当前没有建立新的启动提速结论。音频、广泛应用
兼容和电脑窗口诊断缺口仍在，旧非 system 演示仍要求样本目录。

# 公开 QPR3 存储服务与自研目录后端

> 后续：[网络管理/VPN 自研边界与旧控制服务移除](2026-12-31-m5-network-controls.md) 已追加到默认产物；本文摘要和结果保留存储替换首轮口径。

默认 `--system` 包的 `services.jar` 已将 **68 个存储相关类**换成 Google 公开 Android 13 QPR3 GSI 的实现，包括 `StorageManagerService`、其内部类和 `com.android.server.storage` 包。原有同名类从派生 JAR 中实际删除，不靠类路径优先级掩盖。公开实现保留权限检查和生命周期，5 个方法接入自研容器适配。真机 HOME、SystemUI、HTTPS 和中文输入回归通过。

这是 `services.jar` 的分组替换，**其余类仍来自兼容样本**，SystemServer 启动裁剪和定制网络服务尚未替换。没有编完整 AOSP，没有启动或刷入 GSI，没有改 loader/假根；手机全部写入限于自家应用的 `/data`。

## 固定输入与构建

沿用[公开 Framework 的 GSI 来源和整包校验](2026-12-31-m5-public-framework.md)：`TQ3A.230805.001.A3/10454027`，AOSP ARM64。`framework33.py` 只读提取原始 `services.jar`，缓存到 `~/.cache/android-container/qpr3-java/system/framework/services.jar`。

| 输入/产物 | SHA-256 |
| --- | --- |
| GSI 原始 `services.jar`，17,694,984 B | `7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef` |
| 其余类所用兼容样本 `services.jar` | `87e28bb5e72bd2d3d28d73cff36584d943f5584e4af707dee13bda0b017d6346` |
| 本轮派生 `services.jar` | `1c30cf4c545e900bacef8bc38e196131f20ef791051f5831f7aaec6f15d288f4` |

[ServicesDex.java](../gfxprobe/tests/local_sf/ServicesDex.java) 用 dexlib2 选择完整存储类族，检查类数、重复定义、替换前后的类集合以及公开实现中的两仪引用。旧 JAR 的其他类和资源保留，存储实现写入独立 DEX。该派生 JAR 仍是混合来源，不称为完整公开版服务包。

[services33.py](../gfxprobe/tests/local_sf/services33.py) 在生成目录内用 baksmali/smali 修改以下 5 个公开方法，每个签名必须精确匹配一次：

| 方法 | 容器适配 |
| --- | --- |
| `connectVold()` | 使用进程内目录后端，不向 ServiceManager 发布 vold，不设置 `mDaemonConnected` |
| `connectStoraged()` | 不连接缺席的守护进程，不建立无休止重连队列 |
| `prepareUserStorageInternal()` | 验证已准备好的内部 user0 目录；不调用缺席的 vold，也不吞掉目录验证失败 |
| `destroyUserStorage()` | 保留 `STORAGE_INTERNAL` 权限门槛，授权后仍明确抛出不支持 |
| `fstrim()` | 保留挂载格式化权限门槛，回调 `-EOPNOTSUPP` |

源码、转换脚本入库；上游 DEX、反汇编文件、JAR 和系统 ZIP 不入库。原 GSI NOTICE 随包保留。生成的 `system/etc/container/services33.json` 记录输入、修改方法和输出摘要；测试额外核对手机实际解包的服务 JAR 与这份来源记录。构建需要既有 dexlib2/Guava，并新增使用本机 `/usr/share/java/{baksmali,smali}.jar`，反汇编限 2 线程，汇编固定排序并使用 1 线程，Java 堆上限 384 MiB。修正前并发汇编的 DEX 摘要曾变化，反汇编代码相同；修正后两次独立生成的最终摘要一致。

## 自研后端的实际范围

[PlainStorage.java](../gfxprobe/tests/local_sf/server/PlainStorage.java) 只在客体 SystemServer 内使用，通过 Java `IVold` 接口连接公开存储服务。它不是 vold 守护进程，没有对外注册的 vold Binder 端点，也不提供内核挂载、密钥或加密服务。显式要求 `ro.container.storage=plain-user0-v1`，且客体文件加密检查为 false。

只接受内部卷、user0、合法 serial 和 DE/CE 标志。检查 `/data/{user_de,user,system_de,system_ce,misc_de,misc_ce}/0` 目录存在、可读写且最后一级不是软链。目录由宿主应用在启动客体前准备；后端不创建或销毁目录。除只读能力查询外，后端还要求客体调用身份为 uid1000。客体进程仍共享宿主 Linux UID，这些检查不构成独立 Linux 用户隔离。

检查点能力与需求报告 false。标准开机仍会调用 `commitChanges()`，此时明确记录无检查点可提交，不声称发生了磁盘提交。未支持的后端操作抛出异常；标准存储服务的部分原有方法可能捕获后端异常并记日志，不能据此声称所有公共 API 都具有完整错误返回。没有外部卷挂载、用户创建/销毁、加密或磁盘检查点支持。

## 真机结果

2026-12-31，marble / Android 13，`io.androidcontainer.localsf` 普通 `untrusted_app`，Linux UID10227，隔离测试目录 `files/b-test`。正式会话 `files/b` 保留，未重装宿主 APK，未调用 su、修改宿主分区、设置或其他应用。

| 检查 | 结果 | 本地记录，未入库 |
| --- | --- | --- |
| 离屏冷启 35 秒 | 58 帧、2698 命令；106 个路径摘要、9 角色、6 HAL、8 项权限；HOME、SystemUI 单次启动、phase1000、BOOT_COMPLETED、虚拟键盘、AppSearch 通过；普通闹钟本次晚 4 ms | `gfxprobe/out/runtime33/storage-boot-final.log`、`storage-guest-final.log` |
| 独立进程访问存储服务 | 公开 QPR3 `IStorageManager` 的 `supportsCheckpoint=false`；准备目录、销毁目录、启动检查点和 `needsCheckpoint` 四个无权限请求均为 `EX_SECURITY` | 同上，observer 日志 |
| 原版 WebMonkey HTTPS | DNS 返回 4 地址；人工查看截图可见 example.org 中英法正文，部分其他文字仍缺字；20 PID 退出后无残留 | `out/local/resolver-20261231-171611/`、`runtime33/storage-https-final.log` |
| 真实点击 → WebView 输入 | 19 项 InputConnection 检查、27 条 DOM 事件，中文组合、emoji、选区和跨框焦点通过；21 PID 全回收，临时 ADB reverse 已撤销 | `out/local/ime-20261231-171647/`、`runtime33/storage-ime-final.log` |

复跑，在 `gfxprobe/`：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
serial=192.168.31.124:5555
bash tests/build_hidl.sh "$root"
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py "$serial" --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py "$serial"
python3 tests/local_sf/ime_check.py "$serial"
```

MediaStore provider、KeyChainService 和 DownloadsProvider 缺失、客体 shell fork 失败仍存在；未重验所有文件管理器授权、跨冷启持久化、多用户或加密。标准服务仍可能为缺席的外部存储构造兼容列表，不能把它当作真实 vold 卷。

下一主攻是移走 SystemServer 启动裁剪，以及 `services.jar`、`service-connectivity.jar`、`service-wifi.jar` 中的定制网络逻辑。SystemUI、资源、其他启动 JAR、部分 HAL、SurfaceFlinger 和 WebView 等仍需逐项核对替换。

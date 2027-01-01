# 启动复用系统文件，避免反复完整解包

后续已完成[真机验证](2027-01-01-m5-core-boot-image-phone.md)：运行复用计数、耗时与仍未通过的前台交互见新记录；下方保留本轮电脑阶段事实。

后续已完成[公开ART核心启动镜像候选](2027-01-01-m5-core-boot-image.md)的电脑检查；本页记录文件复用这一轮，真实手机耗时仍未验证。

用户要求减少重复写入。本轮只改本机代码、构建和本机文件系统测试，**没有连接、安装、启动或写入手机**。手机仍是上一轮版本；新宿主候选包单独输出，未替换当前已验收包。

## 改动

- GuestFiles.refresh 对系统会话保留 runtime 目录和固定 data payload；正常 b 继续保留客体 data/storage。隔离 b-test 仍清除用户状态、日志、导入应用和共享存储，只复用不可变运行文件。
- GuestFiles.stage 用 ZipFile 直接查询条目。以条目 size/CRC 和目标文件 size/mtime 缓存复用结果，正常重启不展开未变化内容。首次迁移无索引、索引损坏或目标元数据变化时，先只读比较目标文件 CRC；内容相同就接管，不强制重写。
- 每个变化文件先写临时文件、核对完整长度和 CRC、置只读，随后原子替换。全部完成后才提交 .runtime-index；没有文件变化时也不重写索引。失败不会截断正在替换的旧文件；这不是整包事务回滚。
- 只遍历清理不可变 runtime 目录中已不在包内的文件，不扫描删除正常会话用户数据。拒绝路径穿越、重复条目和文件/目录冲突；清理不跟随软链，写入不穿越软链父目录。
- /dev/__properties__ 是客体每次启动必须重新初始化的可变属性区，仍重建 131,072 字节。socket、输入标记等会话状态继续清理。
- 已导入 APK 通过 SHA256 比较跳过相同内容的复制；客体原有 AppImports 同字节跳过真实 PMS 安装的行为保留。
- system.py 和 system_ui.py 默认先比较本机/手机已有 ZIP 的 SHA256；相同则零上传，变化才完整上传一次并复核摘要。--staged 保持原有显式复用行为。此上传分支只在本机替身中测试，本轮未访问手机。
- 宿主日志新增 runtime reused/written/removed/bytes、stageMs、prepareMs 和 imports 复用计数，便于下一次上机区分文件准备与系统启动。

索引是同一应用 UID 内的 I/O 缓存，不提供同 UID 恶意篡改检测保证；没有把 CRC 当作认证。正常缓存命中不重新哈希整个运行树。

## 本机验证

Host JVM 上限384MiB，Java 11源级别：

- 原 GuestFilesTest：正常用户数据/PMS/共享存储保留，测试隔离、旧图形模式保留行为通过。
- 新 GuestRuntimeTest：无索引迁移不重写同字节文件；重复启动保留 inode/mtime，包括索引；单文件更新；移除旧库；损坏 ZIP 不截断目标、不提交索引；索引丢失/损坏恢复；已部署文件变更修复；软链/路径穿越/文件目录冲突；隔离数据清理；导入 APK 复用/更新/清理通过。
- stage_system_test.py 三项：未变化不上传，缺失/变化只上传一次，传输摘要不符中止。
- 宿主 Java 使用 Android SDK 编译、D8、zipalign、签名验证；候选 APK 的 native 库、资源和兼容 assets 与原宿主保持相同字节，仅 DEX 更新。

使用当前真实 out/local-system.zip，在**电脑临时目录**执行同一准备器：

| 场景 | 复用条目 | 写入条目 | 解包内容写入字节 |
|---|---:|---:|---:|
| 全新目录首次准备 | 0 | 771 | 606,278,433 |
| 隔离测试再次准备 | 769 | 2 | 131,430 |
| 正常会话再次准备 | 769 | 1 | 131,072 |

两次重复准备的769个运行文件均未重写；隔离模式另初始化358字节设置种子。表格只计 ZIP 条目写入，不包含首次索引、目录和会话标记，也不代表 Android 运行期间日志/数据库的总写入量。电脑测试不代表真机启动/耗时验收。

在仓库根目录复现：

    mkdir -p gfxprobe/out/runtime-cache-tests/classes
    javac -J-Xmx384m --release 11 -d gfxprobe/out/runtime-cache-tests/classes gfxprobe/tests/local_sf/GuestFiles.java gfxprobe/tests/local_sf/GuestFilesTest.java gfxprobe/tests/local_sf/GuestRuntimeTest.java
    java -Xmx384m -cp gfxprobe/out/runtime-cache-tests/classes io.androidcontainer.localsf.GuestFilesTest
    java -Xmx384m -cp gfxprobe/out/runtime-cache-tests/classes io.androidcontainer.localsf.GuestRuntimeTest
    python3 -B gfxprobe/tests/local_sf/stage_system_test.py

可选：给 GuestRuntimeTest 追加参数 gfxprobe/out/local-system.zip，首次在电脑临时目录展开真实包，后续两轮验证仅写属性区/种子，结束自动清理。

候选包：gfxprobe/out/runtime-cache-tests/container.apk，尚未安装；现有 out/local/container.apk 和 out/local-system.zip 保留。

候选 APK SHA256：18f1f05ea9c624a5d0eb8b71eae948675fcb551ad274c0673d7e68e178111d0d。

## 后续

下一次允许设备验证时只覆盖更新宿主，不清空正常 b；验证已有工作树迁移和再次启动的实际写入计数与准备耗时。本轮没有修改 ART 的 -Xint/JIT/boot image 配置，因此不能承诺秒开。先前框架 TotalBootTime=9373ms 不含系统解包和全部入口开销；60秒是观察窗口。

renderer Binder -14、熄屏 ColorFade 仍未修复，服务替换和 WebView 结果继续以[前轮记录](2027-01-01-m5-public-webview.md)为准。

# HIDL FD 数组释放与窗口池回收

接续[核心镜像真机回归](2027-01-01-m5-core-boot-image-phone.md)。本轮保持 32 个窗口槽、64MiB 预算和原有 lease、像素 backing、身份、fence 校验，修正公开用户态 Binder 后端的 FD 生命周期，没有通过扩容避开耗尽。

## 原因与修复

原候选在真实 Fossify HWUI 中重复打开弹窗时稳定出现：32 槽全部占用，retained=57,497,856B，随后 BufferQueue 分配失败、EGL_BAD_ALLOC、应用 abort。新一轮旧后端对照在 out/local/system-ui-20270101-182143/ 再现同一故障；同应用 UID 的 /proc/PID/fd 快照看到 allocator、SF 和消费者保留旧窗口 lease 写端。

对照固定上游 MIT Binder 代码和 [Linux v6.1 binder_transaction_buffer_release](https://github.com/torvalds/linux/blob/v6.1/drivers/android/binder.c)：普通 BINDER_TYPE_FD 交给接收方关闭；BINDER_TYPE_FDA 随 BC_FREE_BUFFER 自动关闭事务借用的 FD。HIDL native_handle 通过 PTR+FDA 传递，消费者要保留时自行 clone。旧后端虽然安装了 FDA FD，却没有实现释放时自动关闭；旧 transport_test 又手动 close(incoming)，因此漏检。窗口 lease 写端也在 FDA 中，它泄漏会阻止 host 的 POLLHUP 回收。

build.py 继续校验同一上游提交和源码摘要，只在生成副本中适配：

- broker 给 FDA fixup 的原保留 pad 写入 buffer-offset+1，普通 FD 为0；不改 fixup 的大小。两个部署位置必须同步使用同一新版库。上游缓存、宿主内核和 loader 都不改。
- fda_lifetime.h 在客户端记录真实收到的 FD 与事务缓冲区地址，不从可变 Parcel 内容重新读取待关闭的 FD 数字。
- 发出 BC_FREE_BUFFER 前从共享账本摘下该事务记录，待响应确认 write_consumed 后关闭；未消费的部分恢复。摘下期间仍保持 FD 打开，确保同批转发的 FD 已经由 sendmsg 传递。
- 摘下步骤必须早于 broker 消费释放请求：其他线程可能立刻收到复用同一地址的新事务，响应回来后只关闭摘下的旧记录，不能按地址误关新 FD。账本使用原有客户端锁。
- 释放包含 FDA 的缓冲区时，broker 设置已有 need_return，使空闲读线程及时返回并完成延迟关闭。关闭本进程 Binder 连接时清理剩余账本；保留普通 FD 和消费者独立 clone 的副本。

## 本机验证

NDK arm64 API33、Linux 本机与 ASan/UBSan 构建通过；普通 Binder 和 HIDL 上下文各执行96次真实跨进程 PTR+FDA 事务，验收自动关闭、clone 保留、普通 FD 在 buffer free 后仍可用，并保留 UID、同步回复、远端对象、oneway、死亡通知和 EFAULT 检查。FDA free+阻塞read 在没有待处理回复时也必须返回。独立真实 FD 夹具覆盖未消费释放请求和并发地址复用。

旧提交 build.py 在临时目录重建的后端作为负例，在第一轮 FDA 释放的 EBADF 断言失败；因此新测试能检出原错误。原始负例输出在 out/window-lifetime/old-negative.log。

    python3 -B gfxprobe/binder/build.py all
    python3 -B gfxprobe/binder/test.py
    python3 -B gfxprobe/binder/test.py --hidl
    python3 -B gfxprobe/binder/build.py host --sanitize
    python3 -B gfxprobe/binder/test.py --sanitize
    python3 -B gfxprobe/binder/test.py --sanitize --hidl

## 真机与测试脚本

手机 marble / Android13；宿主 io.androidcontainer.localsf / UID10227，客体真实 untrusted_app 域，只运行 files/b-test。本轮无宿主 APK 安装、卸载或清数据，无 su、无宿主系统分区/设置/其他应用写入。

第一版生命周期修复已经越过原重复弹窗崩溃点，峰值15槽，无池耗尽；测试随后因陈旧坐标点到菜单顶部留白而未打开 Settings。修正为实际 Settings 行后，Settings 打开/返回通过，峰值17槽；旧等号坐标 y=755 实际命中 SystemUI 的最近任务，未生成计算记录。system_ui.py 根据真实截图将该组坐标移回实际按键，并用带退出状态的 shell -T 读取 SQLite 文件、校验文件头，避免 exec-out 把 cat 错误文本误存成数据库。这两轮不是完整交互通过。

最终候选的完整前台回归 **exit 0**：原版 Fossify 1.4.0 APK 摘要不变，真实 HWUI MainActivity→弹窗→BACK→再次弹窗→Settings→BACK→计算，原应用 SQLite 实际得到 [('7+8', '15')]；BACK 恢复 HOME，宿主退出回收全部18个客体 PID。305帧、19条真实输入全部 accepted，窗口峰值16槽，无 window pool full、EGL_BAD_ALLOC、FATAL EXCEPTION 或应用 ANR。保留32槽/64MiB限制，证实正常引用结束后能够回收。记录 out/local/system-ui-20270101-183223/，外层输出 out/window-lifetime/final-ui.log。

该轮复用783条目，只写4条/251,830B（含两份变化的60,200B库和原有种子），stageMs=257、prepareMs=308；Framework TotalBootTime=5,863ms。均为单次观察，非点击到可交互耗时，不据此宣称秒开或统计加速。

同一最终候选的60秒离屏系统服务/WebView复核 **exit 0**：两份VM实际加载全部5个客体核心镜像、119路径摘要、既有Binder/HIDL/服务/权限/用户生命周期判据、HOME和BOOT_COMPLETED、本地JS/中文及HTTPS DOM全部通过。83帧/3938命令；重复准备复用785条，只写131430B，stage195/prepare249ms，Framework8745ms，仍为单次且模式不同，不与前台耗时直接比较。记录 out/window-lifetime/final-webview.log 与 webview/。本次保存的 guest/8/presents 日志未再检出 -14，但不足以证明此前 renderer Binder -14 已修；SIGSYS已有handler警告、Chromium tile memory limits警告仍在，不宣称完整浏览器兼容或显示内存问题全部消失。

## 小文件部署与现场

保留已安装宿主 out/art-startup/host/container.apk（SHA256 5f326661f2872c56815f2c754c27cdf4b2c34913032b9d4b1721bafb6a5ce567），只替换私有 ZIP 的 system/lib64 与 vendor/lib64 两份 libcontainer_binder.so。电脑 ZIP 逐条核对仅两项 CRC/长度变化、无重名，读取完整 CRC 通过。保留其余条目的原始压缩字节，只更新 ZIP 尾部，在停止本包且核对基包完整 SHA256 后写入；提供旧尾部回滚并核对新包完整 SHA256。此为本轮开发部署步骤，不是产品通用差分更新器。

首版上传132,163B，补齐空闲返回的最终版上传192,629B，共324,792B；没有重传274MB镜像。数字是传输量，不是总磁盘写入；设备先接收临时尾部，再更新 ZIP 尾部，运行准备还会写变化条目、用户数据和日志。

最终库60,200B，SHA256：

    01810905cb5957701fd83d7919bbfe694792e4ecbf40a155b03b61211cb18a1f

电脑 out/window-lifetime/final-system.zip 与手机 files/local-system.zip，274,133,109B，SHA256：

    93ab3e11cd49baf7323993bc772d9822ec0bd7fabe3d5abe4fa34d72337f0a07

原 out/art-startup/local-system.zip 和默认 out/local-system.zip 保留。正常 files/b 未启动；packages.xml 前后 SHA256 均为 bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24。这只证明该文件未变，不替代整棵用户数据校验。结束后 ps -AZ 无 u0_a227 进程，最终ZIP完整摘要再次匹配。核心镜像仍需显式候选，保持 -Xint。renderer Binder -14、闲置 ColorFade 和其余组件替换缺口不能算本轮已修。

复跑已经部署的候选：

    python3 -B gfxprobe/tests/local_sf/system_ui.py 192.168.31.124:5555 --staged --fossify --hwui

从当前构建库重新生成候选（不覆盖电脑默认包）：

    python3 -B gfxprobe/tests/local_sf/pack.py /home/a1/android-container-reference/guest13/erofs_out --system --core-boot-image --output gfxprobe/out/window-lifetime/repacked-system.zip

该完整重新打包结果的 ZIP 字节布局/摘要可以不同；测试以明确选定的包为准。

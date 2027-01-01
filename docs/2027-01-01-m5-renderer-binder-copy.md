# WebView renderer 的 Binder 复制修复

接续 [FDA 生命周期修复](2027-01-01-m5-binder-fda-lifetime.md)。这次定位并修正真实 renderer 在页面检查完成后发生的 Binder `-14` 中止；窗口池仍为32槽/64MiB，loader、宿主APK、Chromium和系统服务均未修改。

## 原因与实现

先仅增加失败诊断，在现有真机环境复现：renderer PID9326/TID9340 的 `write_read:650` 复制72字节 BR 响应、`write_read:654` 回写48字节 BWR 结构都返回 `process_vm_writev=-1, errno=38`。前者是带 top-byte tag 的堆地址，后者是普通栈地址；二者同样失败，不能误判为堆指针标记问题。旧 compat.h 把所有 syscall 失败和短复制统一转成 EFAULT，因此 libbinder 看到的是 `getAndExecuteCommand(fd=256) ... -14, aborting`。

发生在 WebView renderer 已开始运行、复制最初成功而后置 syscall 限制生效之后，符合 Chromium seccomp 阶段变化。本轮没有读取内核中的过滤器字节码；能够直接确认的是原始 ENOSYS、方向、调用点和进程线程，以及相同 ENOSYS/EPERM 限制下的本机复现。没有把该错误当成真实坏地址，也没有直接 memcpy 任意用户指针。

`gfxprobe/binder/compat.h` 保持正常情况下的 process_vm 快路径。当某线程某个复制方向返回 ENOSYS 或 EPERM 时，后续该方向采用本次调用独占的 `pipe2(O_CLOEXEC|O_NONBLOCK)`：先 write 把源地址交给内核检查，再 read 把数据复制到目的地址。每块最多4096字节，写完立即读；处理 EINTR、短复制和真实 EFAULT；任一步失败都关闭两端，下一次没有残留数据或旧FD。管道不跨调用缓存，不新增线程退出时清理长驻FD或fork后重置管道缓存的要求；代价是受限线程多出管道和复制 syscall，尚未进行性能基准。

实现不修改 seccomp 或进程信号处理器，不能读取其他进程。真实坏地址、PROT_NONE、只读目的地址仍失败；如果管道也不能建立，同样诚实返回失败。失败诊断保留原 errno 和调用点；每线程首次回退记录 PID/TID、方向和触发 errno。API语义依据 [process_vm_readv](https://man7.org/linux/man-pages/man2/process_vm_readv.2.html) 和 [pipe](https://man7.org/linux/man-pages/man7/pipe.7.html)。

## 本机检查

- Linux和NDK arm64 API33构建通过；ASan/UBSan通过。
- guest_copy_test.c 使用真实 seccomp 规则分别让 process_vm 返回 ENOSYS/EPERM，验证64KiB逐字节一致、零长度、坏地址、跨保护页、只读目的地、96轮失败后恢复及无FD泄漏；管道资源失败也不伪造成功。
- 原有普通Binder/HIDL三进程事务，在正常、ENOSYS、EPERM三种条件下分别完整运行，包括96次FDA自动关闭、独立clone、普通FD、对象引用、oneway和死亡通知。
- 用上一提交的 compat.h 编译同一复制夹具，普通路径通过，ENOSYS子进程在首次有效复制断言失败；原始输出 out/binder-copy/negative/result.log。

    python3 -B gfxprobe/binder/build.py all
    python3 -B gfxprobe/binder/test.py
    python3 -B gfxprobe/binder/test.py --hidl
    python3 -B gfxprobe/binder/build.py host --sanitize
    python3 -B gfxprobe/binder/test.py --sanitize
    python3 -B gfxprobe/binder/test.py --sanitize --hidl

system.py 的 WebView 检查增加 Binder ioctl 复制失败和 getAndExecuteCommand 中止判据，避免DOM通过掩盖其后崩溃。新判据对保存的诊断轮明确拒绝、对最终轮接受，未为这项检查额外启动手机。

## 真机结果与部署

只用 marble / Android13 / untrusted_app / UID10227 的 files/b-test；无su、无宿主APK安装/卸载/清数据，只写本包/data。诊断轮和最终轮各运行一次75秒离屏WebView场景，正常 files/b 没有启动。

最终轮：

    python3 -B gfxprobe/tests/local_sf/system.py 192.168.31.124:5555 --staged --core-boot-image --webview --seconds 75

既有全部系统服务、119路径、两VM核心镜像、用户生命周期、HOME/BOOT_COMPLETED、本地JS/中文和HTTPS DOM检查 **exit 0**。renderer PID10225/TID10245 真正记录 `direction=out process_vm_errno=38 fallback=private-pipe`，其后没有复制失败、Binder -14或中止，排除了仅靠本轮未触发限制而偶然通过。73帧/3152命令。仍是离屏回归，不代表完整可见浏览器或全部网页兼容；Chromium原有SIGSYS handler和tile memory警告仍在。

准备复用783条、写4条254982B，stage229ms/prepare279ms；Framework TotalBootTime8602ms，均为单次观察，非点击到可交互基准。保存位置 out/binder-copy/{diagnostic,fixed}/ 与对应 *-phone.log。

保留原宿主 out/art-startup/host/container.apk；只替换ZIP末尾两份 libcontainer_binder.so，其他条目原压缩字节保留。核对基包与更新后完整SHA、ZIP完整CRC及条目集合，电脑保留回滚尾部。诊断上传132581B，最终上传133141B，共265722B（约260KiB），不是整包274MB；这是传输量，不是总存储写入量。两份库必须同时更新，当前手机 files/local-system.zip 对应电脑 out/binder-copy/fixed-system.zip：

| 产物 | 字节 | SHA256 |
| --- | ---: | --- |
| libcontainer_binder.so | 61776 | 1accf7496cdfd16e2e39541bf37def1147af0021986ec874a6b489c8f6a12602 |
| fixed-system.zip | 274135061 | 38e1c8175653ad79007925ec73ff29b462af111525eb9e27153519c2ab4d0ec2 |

电脑默认包、原核心镜像候选和FDA候选均保留。复跑使用 --staged，避免旧默认包覆盖当前设备候选。正常b的packages.xml前后SHA仍为 bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24；只校验了这个文件，未声称整棵数据目录不变。结束后确认u0_a227零进程。

下一主攻闲置ColorFade：此前SurfaceTexture导入截图EGLImage失败，应用侧仅接受bitmap槽，而截图可能来自可渲染窗口槽。需要核实槽来源和真实usage，再连通生产者完成同步、采样授权和lease生命周期，不能直接放宽句柄校验。该问题尚未修改或验证；其余私有组件替换、客体Keystore和独立Linux UID隔离缺口不变。

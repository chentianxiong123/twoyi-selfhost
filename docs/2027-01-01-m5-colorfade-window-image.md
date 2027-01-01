# ColorFade 窗口截图导入与熄屏恢复

本轮修复客体闲置后 ColorFade.prepare → SurfaceTexture.updateTexImage 拒绝 EGLImage、导致 SystemServer 崩溃的问题。沿用现有镜像，新增代码不依赖两仪私有图形协议；loader、Binder 和启动参数未改。

## 原因与改动

此前日志中截图为480×800、stride768、usage0xb33。应用 EGL 与 APP_GPU_IMAGE 宿主端都只接受 bitmap 槽；SF 截图使用 window 槽，因而在导入前被拒绝。本轮真机确认 SystemServer 实际使用窗口槽10、16、17、10，全部位于 bitmap 槽范围之外。

- guest EGL 对 window 使用已有 panel_size 边界，bitmap 继续使用 bitmap_size；保留格式、尺寸、stride、文件长度与双FD检查。
- host 接受已登记 window，同时核对 BufferInfo、像素 backing 的真实身份、FIFO lease 的设备/inode和O_WRONLY；另核对真实AHB的采样/渲染usage。没有接收任意外来AHB。
- SF 原有 SEAL_WINDOW_TARGET 在宿主glFinish完成后才回复，guest同步KHR fence也经过真实finish；截图消费者随后导入已完成的backing。应用侧导入前仍有同步codec barrier，没有新增伪造的native fence。
- EGLImage 销毁后，GL sibling仍可能存活。新增按真实share group组织的lease/AHB引用：纹理/renderbuffer、跨context的FBO附件、对象删除及数字名称复用分开处理。无效FBO替换保留旧引用；真正释放backing时完成当前context，session退出也先finish。普通TexImage/RenderbufferStorage重定义保守保留最近一次导入，直到下次导入、对象删除或group退出，不宣称立即回收。

窗口池仍为32槽/64MiB，bitmap池仍为128槽/64MiB；没有放宽分配预算或身份认证。

## 检查与真机结果

    python3 -B gfxprobe/codec/build.py all --run

Linux与NDK arm64构建通过；原像素往返、37字节分片、协议边界检查通过。新增 codec_image_lifetime_test 使用两个真实共享EGL context、实际decoder包和管道lease，验证：删除纹理后跨context FBO仍可读回红色像素并保留writer；重用同名新对象不会夺走旧FBO引用；无效附件替换不提前释放；renderbuffer删除和最终group退出关闭writer。本机使用软件Mesa，不访问RX580。该测试验证引用生命周期，不代替Android AHB导入实测。

    python3 -B gfxprobe/tests/local_sf/system.py 192.168.31.124:5555 --staged --core-boot-image --colorfade --seconds 150

marble / Android13 / untrusted_app / UID10227，隔离files/b-test，150秒正常到期。新增测试只调用客体PowerManager/Display服务：三次sleep→OFF→wake→ON，再等待未修改的60000ms自然闲置超时，确认OFF并唤醒至ON。SystemServer PID11669的四次480×800截图均与SF完成记录对应，external纹理导入error=0，无ColorFade/EGLImage崩溃、Binder中止或窗口池耗尽。255帧/20522命令；SystemServer codec109帧/4次截图，窗口峰值17槽/26,880,256B。

外层脚本首次退出1，原因是本地校验仍读out/local/server/bootstrap.jar旧构建，而新夹具编在out/colorfade/server/。手机运行已完整到期，截图检查已通过。保留原参考副本，将同一新构建放回标准产物路径后，对**同一现场只读复核**全部后置判据exit0，没有再启动/安装手机：119路径、两VM核心镜像、HIDL目录、既有服务检查、用户生命周期、HOME/BOOT_COMPLETED通过。原始输出phone.log与复核recheck.log分开保存，不能把首次外层退出写成0。

准备复用783条、写4条11,524,029B，stage266ms/prepare315ms、Framework8410ms，均为单次离屏观察，不是点击启动基准。KeyChain/downloads等旧缺口仍存在；本轮未重跑可见浏览器、完整桌面或重新验收WebView网络。

## 投放与现场

本轮宿主只修改libcontainer_gles2_host.so，执行一次 adb install --no-incremental -r 覆盖安装，保留用户数据。APK沿用原assets、Java与其他native库，没有卸载、清数据或重解整包客体。客体ZIP只更新GLES库与bootstrap.jar的中央目录引用，新条目写在旧目录位置，旧无引用local record留在开发包中；这是开发投放手段，不是产品更新器。上传尾部2,985,459B，电脑保留原尾部回滚，核对ZIP完整CRC、条目集合及设备完整SHA。

| 当前产物 | SHA256 |
| --- | --- |
| out/colorfade/host/container.apk | 1f1c4ce26ffbc34fd401c021e11cd29c468aff3b62827a9598ca341b658fffb1 |
| out/colorfade/system.zip → 手机files/local-system.zip | 82d2683dbc0fca0f6b617354d1cfb09f54fa1a892a989a5375ee392027e38397 |
| out/codec/ndk/libGLES_codec.so | df61de81f6aef338b34c989b75d744e9f0cebcaf4cb5fdcb529e00be96776fe4 |

原始日志、delta/rollback及构建产物在忽略目录gfxprobe/out/colorfade/。默认旧ZIP保留，复跑使用--staged或显式指定当前archive，避免被旧包覆盖。手机仅操作本包/data，不用su，不碰系统分区、其他应用或宿主电源设置；正常b的packages.xml前后SHA仍bcf83159c51de4735235c59602036127341123a7309f5f6dcc1ca5fc5a37cc24，未据此宣称整棵data无变化。结束检查UID10227零进程。

API检索使用Context7，但返回的是当前版本文档；隐藏PowerManager签名另外对照公开android-13.0.0_r3源码，并在上述客体实测，未用新版文档冒充13版依据。

# 自研显示桥：从 GPU 资源到首帧、释放与驻留回返

> 2026-12-11。目标是做自己的极速 Android 容器；本轮把公开实现中的图形路线落实成可检查的接口条件。只读固定源码与官方接口资料，没有编译图形依赖、运行 Android 或取得性能数字。

## 1. 目前能确定什么

【已证，固定源码】Wayondroid `99f64b19a62500f03ee3b82175fe06ebcf54299c` 给出了 Android 宿主上的具体 GPU 显示通路：guest gfxstream-vk/ANGLE、宿主 kumquat/rutabaga/gfxstream、AHardwareBuffer 跨进程传递、App 的 SurfaceControl 提交。我们不用先恢复两仪私有 renderer 的握手才能设计自己的显示桥。

【已证，接口/源码差异】该候选最终显示协议没有携带 producer fence；宿主提交时传 -1，完成回调丢弃 stats、只写序号；Wayland 端还在旧 buffer 被替换满 100ms 后允许释放。这些代码不是完整同步正确性的证明。其文档也承认 guest 下一次绘制与 host compositor 之间没有 fence。

【推断】这条公开路径适合作为 GPU 资源流转与构建参照，仍需实现自己的生产完成、显示完成、旧 buffer 释放和重启代际契约。是否实际撕裂、首帧耗时和设备支持仍【未验证】。

## 2. 资源拓扑与两条实际路径

GPU 路径（固定代码与文档共同支持，不称全链路零拷贝）：

    guest App/SurfaceFlinger -> ANGLE / gfxstream Vulkan HAL
      -> kumquat -> rutabaga -> gfxstream backend -> host GPU ColorBuffer/AHB
    guest gralloc -> gralloc socket -> resource id + CPU backing + lifetime fd
    guest HWC -> android_wlegl handle -> vine_wl -> vinefb 的 gpu_resource/seq
    host DisplayBridge -> AHB socket 查询 resource -> 接收/缓存 AHB
      -> SurfaceControl transaction -> 宿主合成器/显示

【已证，`gpu/kumquat/src/main.rs:67–86` 与 gfxstream 补丁02】AHB 查询只交换 u32 resource、u32 status 及 AHB handle。lookup 先 acquire；服务发送后 release；接收端缓存并在淘汰/断开时 release。它处理引用存活，不自动提供 GPU 完成同步。`gralloc_gpu.c` 的 CPU 锁还可能触发 guest backing 与 host resource 的 transfer；不能把局部 handle 共享外推为渲染、转换、合成均无复制。

软件路径：

    guest 软件渲染 -> HWC/wl_shm
      -> VineFbSink 像素换序（必要时）/拷贝到共享 vinefb
      -> VineFbReader 校验 seq 并复制/转换到 ANativeWindow buffer
      -> 宿主提交

【已证】共享文件的奇偶 seq 用于发现 CPU 像素在复制时被覆盖；它不是 GPU fence。软件路径可作为显示 bring-up 和错误定位基线，不能作为极速 GPU 产品目标的通过结果。

【推算，非性能实测】以 1080×2400 RGBA 为例，一帧约 10.37MB。仅两次完整 CPU 像素复制，读加写的内存流量约 41.47MB/帧，60帧约 2.49GB/s；还未计渲染、换序、重试及合成。此例只说明避免往返复制的工程价值，不证明具体设备会达到某速度或功耗。

## 3. 官方接口到底保证什么

【已证，AOSP `android-13.0.0_r1/include/android/surface_control.h` 提取页选段；已补查当前 Android NDK 官方文档】

| 行为 | 接口保证与本项目边界 |
|---|---|
| setBuffer 的 acquire_fence_fd | 非 -1 时表示生产工作完成、buffer 可安全读的 fence；framework 接管传入 fd 并负责关闭。传 -1 不会替生产者等待工作完成 |
| SurfaceControl buffer 的 usage | 官方要求可供 GPU sampled image 使用；必须核对实际分配与驱动支持，不只核格式名 |
| OnComplete | 异步回调及 stats；要按前一个 buffer 的具体 release fence 判断可复用。不能把当前帧提交完成当成该当前 buffer 已可覆写 |
| getPreviousReleaseFenceFd | 对该 surface 的前一个 buffer；>=0 时还未释放，等 fence signal；-1 表示已释放。取出 fd 的调用方负责关闭，所有 pending refs 都须满足 |
| getPresentFenceFd | 用于 transaction 实际呈现；fd 由取出者负责关闭。返回 -1 可以是设备不支持，不能凭 -1 编出硬件呈现时间 |
| OnCommit | API31起；只说明已应用且可等待呈现，不说明 buffer 已释放；不能在这个回调查询上述 present/release fences |
| SurfaceControl_release | 释放引用；parent 仍显示时该 surface/子节点可能继续显示。不是显式移除、释放所有 buffer 的替代操作 |
| API版本 | 此处核心 SurfaceControl/transaction/fence API 为29起；AHB socket接口为26起。候选在运行时检查符号，低版本退软件路径；该行为不证明产品已支持所有低版本 |

【边界】当前文档还有 API36 的 setBufferWithRelease/OnBufferRelease；不把它当 Android13 主机上的可用前提。AOSP13 提取页只读 0–20000 字符，覆盖本表目标声明；不是全文审计。第一次尝试的两条 header 目录错误和 raw Gitiles 超时均保留。

官方入口：

- https://developer.android.com/ndk/reference/group/native-activity
- https://developer.android.com/ndk/reference/group/a-hardware-buffer
- https://android.googlesource.com/platform/frameworks/native/+/android-13.0.0_r1/include/android/surface_control.h

## 4. 候选序号协议为什么还不足

【已证，代码】

- `gpu_presenter.cpp:103–107,147–171`：on_complete 忽略 stats，给该帧写 shown 序号；set_buffer 传 -1。
- `vinefb_sink.h:20–24`：shown_seq 严格大于旧 seq 就认为后续帧已显示。
- `wl_server.cpp:259–297`：旧 buffer 在后续 shown_seq 或被替换满 100ms 时发送 wl_buffer.release；最新 buffer 被正常分支保留。2ms 轮询只在等待旧 buffer 时启用。
- `wl_server.cpp:555–587`：Wayland frame callback 在 commit 处理末尾完成，不是宿主硬件呈现回执。

【推断，接口允许的反例；不是设备复现】

1. A buffer 已交宿主显示，B buffer 将其替换。
2. B 的 OnComplete 到达，但 A 的 previous release fence 仍有效且未 signal；官方接口允许这种 stats 状态。
3. 候选忽略这个 fence，只写 B 的 shown_seq。
4. 候选 Wayland 端因此释放 A，guest 随后可能开始覆写 A，早于宿主允许的释放。

即使未收到 shown_seq，100ms 后的放行也没有从 fence 得到释放证明。没有 producer fence 的问题是相反方向：CPU 已发布 resource id，不单独证明 GPU 已完成供显示读取的内容。其他上游同步/隐式同步是否覆盖了部分路径尚未核清，不能把这个反例写成所有设备必现撕裂。

## 5. 新找到的首帧与回返关键路径

【已证，固定候选源码；以下均不是本项目实测耗时】

| 位置 | 代码行为 | 对自研的影响（推断） |
|---|---|---|
| DisplayBridge::loop，常量:13–16、:100–122 | 活跃2ms轮询，750ms无成功绘制后用40ms；首帧前 last_frame=0 | 普通主机运行较久时，首次等待也可能用40ms；以新帧/重绑事件唤醒可避免等下一轮 |
| 同函数替换检测 | 每500ms检查共享文件inode是否被替换，重开后 reset GPU缓存 | guest重启后可能等待检测；不等于每次启动固定加500ms |
| GpuPresenter::connect，:202–220 | 尝试前设置1000ms retry gate；socket收回复有1秒接收超时 | 过早连接失败可能使首帧继续等待；用明确就绪/可重试事件，记录连接与资源导入分别耗时 |
| GpuPresenter::buffer，:174–199 | 首次resource查询AHB，后续命中缓存；最多8项 | 首帧有一次导入成本，后续和同代驻留回返可复用；不能把缓存命中计作冷导入 |
| DisplayBridge::draw_if_changed，:132–153 | GPU尺寸变化先post一帧同尺寸黑色window buffer，再提交子Surface | “GPU路径”也有尺寸切换时的CPU工作，需独立计时；帧计数不等于可见时间 |
| set_surface / set_window | 强制重画，重建SurfaceControl，但保留同guest资源缓存 | 可在guest不重启、不新画帧时回显最后资源；须保持buffer存活与正确代际 |
| rutabaga补丁05/06、07:65–89 | listener先建立，首次GPU连接或gralloc请求才ensure_gpu | socket可连接不等于GPU renderer ready；lazy仅移动初始化成本，不消除首次GPU画面成本 |

【推断】独立产品应比较“GPU初始化与 Framework boot 重叠”与“首次使用再初始化”的真实首帧时间。延迟初始化有利于不使用GPU的会话与故障隔离，但不能直接称其缩短GPU冷启。首帧需要GPU时，renderer ready、首个resource与producer完成均在关键链上。

【已证，pins而非构建结果】该候选 deps.list 固定 Mesa `06f9e28304d5d3f109c33535c1c25b9df5769af2`、gfxstream `7f77a8faf1d67311deec9d9a1e5301223c06a039`、rutabaga `2f0c6a55fd36e61b22a1b3679f69d4273c056602`。它们不同于先前独立阅读的gfxstream提交；要连同该组补丁核对，不能混用当前master再称已匹配。没有下载/编译这些依赖。

## 6. 对自有显示桥冻结的最小契约

【推断，设计规格；尚未实现】

| 对象/事件 | 必要内容与语义 |
|---|---|
| Session | guest启动代际、协议版本、能力；重启换代，同guest Surface重绑另记窗口代际 |
| Buffer | 资源id加代际、尺寸/格式/stride/usage、AHB引用与所有权；首次导入可缓存，不用裸指针跨进程 |
| Frame | 独立frame_id、resource+代际、producer-ready条件；有fence则正确传递/转接，无fence须已证明同步完成 |
| Notify | 新帧、服务ready、重绑和重启可唤醒；不把每2ms扫描共享内存作为唯一通知 |
| Submit | 显式关联Surface/窗口代际与transaction；记录提交时间，不能立即报presented |
| Presented | 关联frame/transaction的呈现证据；支持时用present fence，无支持时记录较弱回调口径 |
| Release | 关联具体旧buffer及所有引用；release fence signal后才能返回复用权限，fd关闭责任明确 |
| Fault | 超时是同步失败或待恢复状态，不能伪造release；与guest挂起/Surface移除/后台回收分开 |
| Detach/rebind | 显式撤下旧surface/引用，处理在途callback；同guest可保留最后完整帧，重启不可误用旧资源id |

缓冲状态至少区分：可写 → GPU生产中 → 待显示 → 显示引用中 → 等释放 → 可写。presented与released是两个不同的观测；AHB对象引用活着也不等于buffer可写。避免在UI线程里做阻塞AHB查询或等fence，具体调度待实现。

## 7. 真正能判通过的证据

【推断，待执行验收；全部 NOT_RUN】

1. 同一AHB在两进程可见，AHB/FD在断开、导入失败、缓存淘汰后无遗留；真实usage与驱动格式记录。
2. 人为延后生产完成，宿主不会过早显示；人为延后旧buffer release，guest不会因超时覆写。
3. 跨多buffer/多Surface、帧丢弃、回调乱序及不支持present fence时，资源归属与判定口径正确。
4. 旋转、尺寸变化、Surface销毁/重建、GPU服务/guest重启，旧代回调不会释放新代资源；同guest驻留回返不重启Android。
5. 冷启分别记录renderer init、首资源、首frame发布、AHB导入、transaction提交、present、输入应答与Agent应答。驻留返回另测，不用frames_drawn或Wayland frame_done冒充真实呈现。
6. 达成GPU首帧后继续验证持续帧、内存流量、掉帧和功耗；软件路径通过不升级为GPU产品通过。

## 8. 证据和恢复入口

- `rootless-display-source-index.json`：固定Git对象、选定范围、SHA-256；逐文件阅读边界登记在索引，不称全仓审阅。
- `aosp13-surface-control-page.json`：成功的精确tag页面提取物；其哈希不是原始源码blob哈希。
- `graphics-ndk-surface-context7.json` / `graphics-ndk-ahb-context7.json`：当前官方NDK文档查询，版本差异以精确tag为基线。
- `graphics-surface-header-path-failures.json` / `aosp13-surface-control-fetch.json`：错误目录与raw超时；已经通过正确页获得本轮所需声明，不重复重试。
- 本轮工具为本机Python/Git、Context7和Exa；没有SSH、大文件、图形构建、Android或速度测试。后续有设备时先独立验证buffer/fence，再接完整Android图形链。

【PASS，静态检查】18个文件的字节摘要/本地固定Git对象、6份外部保存物、10项选定分支文本和6份文档链接均检查通过，见 [检查记录](rootless-display-checkpoint-verification.json)。这只证明本轮证据与文档链接一致；Android/GPU执行和性能均为NOT_RUN。

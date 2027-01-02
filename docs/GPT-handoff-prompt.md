# 交接提示词：请接管「自研现代 Android 沙箱 / Agent 原生 OS」技术主导

> **2027-01-02 当前：** [SystemUI独立预编译与冷启动](2027-01-02-m5-systemui-dexpreopt.md)。SystemUI公开ART独立预编译已在手机普通应用域加载（执行映射已确认），两轮网页/桌面通过。第二轮framework 3.879秒、首次DOM 6.434秒；前版参考4.562/7.115秒，首轮含迁移为4.526/7.439秒，有限对照不宣称稳定收益。构建显式加 --precompile-systemui，2线程/384MiB堆，首次约65秒、支持缓存，不编整套AOSP、不在手机编译。当前系统 out/dexpreopt/deployed.zip（dd0de083…f3e6bd），宿主仍 startup-system/final/container.apk；无重装，仅传约14MB尾部，正常b已恢复，仅本包/data、无su。下一步集中framework/SystemServer执行开销。

> **2027-01-02 最新：** [完整公开构建与 Java 内容缓存](2027-01-02-m5-public-build-cache.md)。单入口构建原生组件、宿主/客体应用和系统ZIP，不传样本root；已有公开缓存条件下完整构建256.2秒。六个Java阶段全部命中后，同一系统打包190.4→23.3秒（约8.2倍）；27个Java产物/记录不变，777项系统内容等价，重打包APK内部内容及证书一致。D8显式限堆384MB。本轮零手机操作，手机系统/宿主维持既有好包。下一步集中冷启动首屏；未宣称手机启动提速，尚未验空缓存整链。

> **2027-01-02 前轮：** [原生构建退出两仪样本目录](2027-01-02-m5-public-native-build.md)。build_hidl、平台Binder、InputReader和公开图形HAL统一使用469项固定公开链接输入；无root参数实际构建通过。19个原生产物与修改前逐字节一致，24个入包原生路径与当前真机好包一致，因此本轮零手机上传/安装/运行。默认系统打包与本轮原生构建均不再需要样本root；尚未做空缓存整链构建。系统仍为out/public-profile/independent-system.zip（5ab74d81…20705），宿主仍public-equivalent。下一步收口完整构建入口并减少不变Java服务的重复构建；通用兼容/音频与电脑窗口诊断缺口仍在。

> **2027-01-02 最新：** [公开系统应用与设备配置](2027-01-02-m5-public-guest-profile.md)。样本负载47→6：allocator服务/实现、composer服务、mapper实现、APEX清单和linker配置。样本APK、JAR、属性及默认目录遍历已清掉。真机48.4秒通过桌面/浏览器/计算器/最近任务，324帧/71输入/23PID，711项展开摘要一致；只传13,259,876B尾部，无APK安装，正常b保留。本轮系统out/public-profile/system.zip（20435743…04ea9），宿主沿用public-equivalent。下一步单组件构建公开图形HIDL入口，保留自研后端，再清掉两个配置和剩余构建引用。

> **2027-01-02 最新：** [公开原生库与构建属性](2027-01-02-m5-public-platform-abi.md)。样本负载173→47：23库、2 HAL服务、8 APK、14配置；样本属性读取和混合JAR均已清零，目录发现仍依赖样本。真机49.8秒通过桌面/浏览器/计算器/最近任务，339帧/70输入/23PID；681项展开摘要核对，正常b保留。仅传9,421,424B尾部，无APK安装、无su。系统out/public-platform/system.zip（879712e6…a5d），宿主沿用public-equivalent。下一步优先收口图形HAL与配置。

> **2027-01-02 最新：** [五个混合 JAR 改用完整公开底包](2027-01-02-m5-public-java-base.md)。默认生成链不再读取两仪 JAR；剩余样本负载173项，另有 build.prop 和目录元数据。一次真机桌面/浏览器/计算器/最近任务验证通过：347帧、78条输入、23个PID回收，557项展开摘要一致。未重装APK，只上传9,018,410B尾部；正常b不变。系统 out/public-java/system.zip（747dce8c…d4ed），宿主沿用 public-equivalent。下一步成组替换配置与原生闭包。

> **2027-01-02 最新（优先于下方历史快照）：** [批量公开输入与旧演示清理](2027-01-02-m5-public-equivalents.md)。新增242项固定公开来源，剩余样本负载由415降至173，另有5个混合JAR，共178个相关路径；仍读样本build.prop，不宣称独立。剩余输入已用路径/SHA清单约束，禁止隐式增长。宿主已去掉旧演示ZIP和旧Binder/DNS恢复，130MB降至3.1MB。手机仅一次覆盖安装、4,665,292B系统尾部上传；browser_ui --rounds 1通过336帧/71输入/23PID回收，正常b数据不变、UID零进程。当前宿主out/public-equivalent/host/container.apk，系统out/public-equivalent/system.zip（053cd16e…faad）；仅本包/data、无su。下一主攻5个混合JAR改公开底包，再处理剩余原生/HAL/配置；不复测已通长链、不编译AOSP。

> **2027-01-02 当前：** [公开框架资源与SystemUI启动缺口](2027-01-02-m5-public-framework-resources.md)。公开framework-res.apk已默认替换，12,336个资源ID一致；去掉两仪默认浏览器配置。一次33.3秒真机桌面/计算器/HOME/最近任务恢复/退出通过，242帧，19PID回收，无APK重装、正常数据保留。当前系统out/public-res/system.zip（2e9911f9…fccb3），宿主仍merged-post版。公开SystemUI整包试跑被缺失media_router服务阻断，失败候选已撤回；下一步补真实媒体服务依赖，SystemUI尚未替换。手机仅本包/data，无su。

> **2027-01-02 前轮：** [公开显示、电源与锁屏策略](2027-01-02-m5-public-display-policy.md)。公开显示、电源与锁屏策略124类/1255方法已原样切到固定公开QPR3；删除显示几何属性解析和host_managed_display分支。一次32.6秒真机短测通过桌面/计算器/HOME/最近任务恢复/退出，222帧，18PID回收。未重装APK，仅上传7,719,296B，正常数据保留，手机仅本包/data、无su。当前系统out/public-display/system.zip（e9621a01…d06ae3），宿主仍merged-post版。SystemUI未声明KeyguardService，本轮未实现锁屏认证；下一主攻公开SystemUI与匹配资源，整体镜像尚未独立。

> **2027-01-02 前轮：** [公开待机、电池与同步服务](2027-01-02-m5-public-power-sync.md)。待机/电池/同步三组完整类族共199类、1244公开方法原样替换，services.jar旧降级开关读取3→0；兼容SystemUI仍读取，属性暂保留。仅一次47.9秒离屏实测通过三服务查询和真实联网任务，70帧、无APK安装；正常数据保留，仅本包/data，无su。当前系统out/public-power/system.zip（12e279ff…ad420），宿主仍merged-post版。下一主攻窗口管理/系统界面剩余定制，公开镜像独立与通用应用兼容尚未完成。

> **2027-01-02 前轮：** [公开任务调度网络约束替换](2027-01-02-m5-public-job-network.md)。任务调度网络控制整组10类/87方法切到公开QPR3，移除两仪无网络降级分支；旧兼容位直接读取类4→3。仅一次47.6秒定向真机运行通过：联网任务实际执行、不可用网络任务保持pending。无APK安装，尾部更新7,698,006B，正常数据保留。当前系统out/public-jobs/system.zip（ea19e3b6…bbd1a），宿主保持merged-post版；手机仅本包/data，无su，后续按改动短测。

> **2027-01-02 前轮：** [窗口提交合并与浏览器连续使用](2027-01-02-m5-window-post.md)。硬件绘制版本连续12轮网页/桌面及手机HOME恢复通过，未复现旧点击失效。新增按能力协商的APP_GPU_POST，提交/解绑往返4→2，GPU完成与身份/lease校验保留；改后仅一次58秒定向验证通过，实际264次POST。当前宿主out/merged-post/host/container.apk、系统out/merged-post/system.zip（50929dfb…09e3）；正常数据保留，仅本包/data，无su。后续按改动短测，无新故障不重复长回归。

> **2027-01-02 前轮：** [WebView真实硬件绘制](2027-01-02-m5-webview-texture-images.md)。真实纹理 EGLImage 已打通 WebView 硬件绘制：201次OnDrawHardware、220次DrawAndSwap，196个瓦片样本硬预算25MiB。图像支持跨context与源资源删除后的保活，PID/start及lease检查保留。修复首轮8条GPU连接耗尽，上限有界调整为16，窗口仍32槽/64MiB。带观察三轮及撤观察后的生产三轮网页/桌面/手机HOME分别通过；最终736帧/221输入/21PID回收，正常数据保留。原偶发点击问题仍未宣称根治。当前宿主out/texture-image/host/container.apk，系统out/texture-image/final/system.zip（4c70b4fc…c311e98）；仅本包/data，无su。

> **2027-01-02 前轮：** [浏览器返回跳位与硬件绘制入口](2027-01-02-m5-browser-scroll-anchor.md)。测试页文字增加 inline span，修正 Chromium 文字锚点返回时 -28px 跳位，严格位置断言保留。六轮带观察的完整联测通过；撤诊断后生产三轮网页/桌面切换及手机 HOME 恢复全部 exit0（732帧/226输入/21PID）。引擎未改，原偶发点击失效尚未确认根治。查到 WebView 硬件绘制要求 EGL_KHR_gl_texture_2D_image，当前仅支持原生缓冲图像源；下一步补真实纹理 EGLImage，不能只加扩展名。零APK安装/全ZIP上传，正常数据与生产载荷恢复，仅本包/data。

> **2027-01-01 前轮：** [Binder具体事务与Zygote缓存预热](2027-01-01-m5-browser-desktop-stability.md#binder具体事务与zygote缓存预热)。补齐原生Zygote ICU/数字/日期缓存钩子，三轮真实浏览器/桌面/手机HOME回归通过：106秒、658帧、223输入、21PID退出。首次DOM6.442秒，参考6.341秒，未证明冷启动提速。具体Binder事务已分段，下一步转服务/UI初始化及偶发滑动后点击无导航；后者尚未根治。夹具增加页面帧稳定与真实touch观测，不重试输入。宿主零安装，本轮仅尾部上传323522B，原正常数据恢复、无进程/锁/reverse残留。当前系统out/zygote-hooks/candidate/system.zip（cdcc726f…6a91427），bootstrap8152ec2e…511a84；两份Binder库不变，诊断库已撤。宿主仍out/colorfade/host/container.apk，runner用--staged。仅本包/data，无su，绝不碰宿主system/vendor；-Xint/JIT关闭/显式核心镜像保留。

> **2027-01-01 前轮：ColorFade 截图导入已打通。** [实现与真机结果](2027-01-01-m5-colorfade-window-image.md)。应用EGL接受经完整身份/lease校验的窗口截图，补齐GL sibling与共享context/FBO引用保活，32槽/64MiB不变。150秒客体实测三轮熄屏/唤醒与一次60秒自然闲置恢复，四次截图导入成功，无ColorFade崩溃，255帧。外层首次因本地bootstrap参考旧版退出1，对齐构建后同一现场只读复核全部后置判据exit0，未重跑手机。宿主一次覆盖安装保留数据，客体尾部上传2,985,459B；当前宿主out/colorfade/host/container.apk，系统候选out/colorfade/system.zip（82d2683d…38397），复跑--staged。仅本包/data，无su，结束UID10227零进程。核心镜像仍显式、-Xint；下一主线回到剩余兼容组件替换与可见浏览器/桌面稳定性，Keystore等缺口仍在。下方为历史记录。

> **2027-01-01 前轮：WebView renderer Binder -14已定位并修复。** [原因/实现/现场](2027-01-01-m5-renderer-binder-copy.md)。诊断真机PID9326/TID9340在write_read:650/654复制72/48字节时process_vm_writev实际errno38，旧实现统一误转EFAULT；包括普通栈地址也失败。compat.h保留正常快路径，仅ENOSYS/EPERM按线程/方向转本次调用独占非阻塞pipe的内核用户地址复制，无任意memcpy、无信号/seccomp改动、无长驻FD；保留坏地址/只读失败。Linux/NDK及ASan/UBSan、真实seccomp/64KiB/跨保护页/资源失败和两上下文三种限制下96次FDA完整事务通过；旧compat负例失败。最终75秒真机system.py --staged --core-boot-image --webview exit0：PID10225/TID10245实际命中out/errno38回退，无Binder中止，本地JS中文/HTTPS DOM/119路径/两VM核心镜像/既有全部检查通过，73帧3152命令；stage229/prepare279ms/Framework8602ms仅单次。system.py新增Binder中止判据，同轮保存日志接受、诊断轮拒绝，没为检查重跑。无APK重装，两次尾部上传共265722B。手机files/local-system.zip=out/binder-copy/fixed-system.zip，274135061B，SHA38e1c8175653ad79007925ec73ff29b462af111525eb9e27153519c2ab4d0ec2；两份库61776B，SHA1accf7496cdfd16e2e39541bf37def1147af0021986ec874a6b489c8f6a12602。宿主仍out/art-startup/host/container.apk；电脑旧默认/ART/FDA候选保留，复跑务必--staged避免旧包覆盖。只动本包/data/b-test，无su；正常b的packages.xml SHA仍bcf83159…37cc24，结束UID10227零进程。下一主攻ColorFade截图EGLImage导入，尚未改：app侧仅bitmap槽，截图可能是window槽，先核实usage和来源，再补同步/授权/lease，不能直接放松校验。保持32槽/64MiB和-Xint。SIGSYS/tile警告、可见浏览器完整兼容、其余私有组件/Keystore/独立Linux UID缺口未解决。以下均为历史记录。

> **2027-01-01 前轮：32槽耗尽修复，完整Fossify前台回归通过。** [方法/测试/现场](2027-01-01-m5-binder-fda-lifetime.md)。根因是公开用户态Binder缺少BINDER_TYPE_FDA在BC_FREE_BUFFER后自动关闭借用FD的语义，HIDL native_handle中的lease写端泄漏。build.py只改固定上游生成副本：FDA fixup.pad=buffer-offset+1；fda_lifetime.h记录实际收到的FD，发请求前摘下记录、按write_consumed关闭，未消费恢复，避免并发地址复用误关；broker FDA释放后need_return确保空闲线程及时返回。普通FD/消费者clone不关，窗口32槽/64MiB和身份/lease/backing/fence检查均不变，loader没改。Linux/NDK与ASan/UBSan、两上下文各96次事务通过，旧后端负例失败。最终真机out/local/system-ui-20270101-183223/ exit0：Fossify原APK、真实HWUI、弹窗关闭再开、Settings往返、SQLite [('7+8','15')]、BACK回HOME、18客体进程全部回收；305帧/19条输入accepted、窗口峰值16槽，无池耗尽/EGL_BAD_ALLOC/FATAL/应用ANR。脚本原Settings和等号坐标陈旧，已按实际截图修正，数据库读取改shell -T并验文件头。准备复用783条、写4条251830B、stage257/prepare308ms/Framework5863ms，仅单次，非点击总时间。本轮没有宿主APK安装/卸载/清数据；两次只更新ZIP尾部共324792B上传，完整ZIP校验，系统/厂商两份新库60200B、SHA01810905…18a1f须同步。手机files/local-system.zip与电脑out/window-lifetime/final-system.zip SHA93ab3e11…f0a07；宿主仍是5f326661…5ce567的out/art-startup/host/container.apk，旧默认/ART候选包均保留。同最终候选60秒离屏system.py --core-boot-image --webview exit0，5个core镜像/两VM、119路径、全部既有服务/HOME/本地JS中文/HTTPS DOM通过，83帧3938命令；重复复用785条写131430B、stage195/prepare249ms、Framework8745ms，非统计基准。该轮保存日志未再见-14，尚不能断言根治，Chromium SIGSYS/tile内存警告仍在。正常b的packages.xml SHA仍为bcf83159…37cc24，结束ps -AZ无u0_a227进程。只用b-test、普通untrusted_app/UID10227、无su、只写自家/data。核心镜像尚不默认、保持-Xint；下一优先renderer Binder -14的具体复制错误与闲置ColorFade，其余兼容镜像组件替换/独立UID缺口不变。以下为历史记录。

> **2027-01-01 前轮：启动优化已上机，下一优先修32槽窗口池耗尽。** [完整结果/现场/复现](2027-01-01-m5-core-boot-image-phone.md)。手机已安装out/art-startup/host/container.apk（SHA256 5f326661…5ce567），files/local-system.zip为显式core候选2bf1186c…e402f8；电脑原默认ZIP/APK保留。修复fork继承宿主ART低4GiB映射冲突：只在SCENE/ZYGOTE子进程交接前清理可识别旧dalvik/JIT/boot映射，父VM/原生/未知映射保留，loader_shim.c未改；两个VM各释放132映射虚拟1.31GB，实载5个客体core art，无imageless回退。重复准备复用785条、写131430B，离屏stage221/prepare274ms/Framework8467ms，原包基线503/557/9689ms；单次且不含点击总耗时。离屏60秒所有既有服务/HOME/本地JS中文/HTTPS DOM检查通过，Binder -14仍出现。前台Fossify实际HWUI/菜单通过，旧整屏判据被时钟换分钟干扰，修测试排除顶部24像素后，第二次打开弹窗出现真实崩溃：32槽用满、retained57497856B（未达64MiB）→分配失败→dequeue -38→EGL_BAD_ALLOC→应用死亡。整轮前台回归失败，未到Settings/计算/退出验收；两轮目录out/local/system-ui-20270101-{155529,155757}/，勿冒称通过。下一步审计窗口/lease/BufferQueue引用与retire，不能盲扩槽或删除live lease。未证明新改动导致该故障，需保留因果边界。保持-Xint，尚不默认启用核心镜像。所有设备实验仅b-test；正式b的packages.xml SHA前后不变，宿主覆盖更新两次，无卸载/清数据、不用su、不碰宿主system/vendor或其他应用。最后失败脚本已force-stop本包。其余Binder/ColorFade/独立UID/私有组件缺口不变。以下为历史记录。

> **2027-01-01 历史电脑阶段：公开ART核心启动镜像候选完成，尚未上机。** [实现和复现](2027-01-01-m5-core-boot-image.md)。boot33.py从同一固定SDK r02离线提取15个core art/oat/vdex（6,031,368B），28个ART输入摘要和BCP五项前缀必须匹配，不混framework镜像扩展。客体dalvik.vm.boot-image=/system/framework/boot.art由现有AndroidRuntime读取；没有改loader/native/zygote源码，保留-Xint和关闭JIT。pack.py新增--core-boot-image，要求--system和--output，不改默认包。独立候选out/art-startup/local-system.zip：787条目，612315512B原始内容，ZIP274012217B，SHA256 2bf1186c358b71e7ba32bbb58b902a6c28307f6fe003f79bbcc88aa735e402f8；仅新增15镜像+1清单、修改属性区，其余条目CRC/长度相同。电脑QEMU user-mode普通VM和-Xzygote均实载5个art映射、线程/异常/反射已知结果通过，未生成data下art/oat/vdex；这是运行时smoke而非完整桌面或手机app域证据。五项兼容性回归通过。实包GuestRuntimeTest重复准备复用785条，正常写131072B/1条、隔离131430B/2条。可搭配上一轮out/runtime-cache-tests/container.apk，二者均未安装；原local-system.zip/local/container.apk保留。下一步设备验证需遵循用户当时授权，当前回合不连接/操作手机；验证真实加载、桌面/浏览器回归和分段耗时后才考虑默认启用或解除-Xint。Binder -14/ColorFade未修，以下复用/WebView条目是前轮记录。

> **2027-01-01 历史电脑阶段：启动文件复用，只完成本机测试。** [实现与复现](2027-01-01-m5-runtime-reuse.md)。GuestFiles保留正常/隔离会话未变runtime，ZipFile条目size/CRC+目标size/mtime索引复用，变化条目完整校验后原子替换；无索引先读CRC接管。正常b保留data/storage；b-test仍清空用户数据/日志/导入，只保留不可变payload。当前真实ZIP在电脑首次写606278433B/771条，隔离重复写131430B/2条，正常重复写131072B/1条，均复用769条目；不含运行中写入，不是真机耗时。导入APK SHA256相同不复制；system.py/system_ui.py新stage_system默认SHA256相同不上传ZIP。本机回归及Android Java/D8/签名验证通过。候选out/runtime-cache-tests/container.apk；未替换out/local/container.apk，未改local-system.zip、loader、native、ART/JIT参数。手机仍是前轮版本，本轮不安装/不启动设备；下轮按用户授权决定是否上机，验证已有b迁移及再次启动统计。原Binder -14/ColorFade仍未修复，前轮WebView结果见下。

> **2027-01-01 最新：公开WebView更新服务替换，离屏HTTPS页面检查通过。** [实现、摘要和完整边界](2027-01-01-m5-public-webview.md)。QPR3完整webkit包13类/103方法原样写classes10.dex，删除旧延迟RELRO字段/方法；services33在AppOps后替换。旧全局兼容位读取类5→4：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController，不可删全局位。provider APK/libwebviewchromium仍来自兼容样本。DNS客户端改3秒连接请求/15秒完整响应预算，半截响应不续期；延迟3401ms成功/15004ms超时及旧实现反证回归通过，宿主增加resolve_ms/authorized/send_errno，未实现resolver取消。system.py --webview --window --seconds 60等待真实解锁/BOOT完成后8秒，单次真实HOME WebView本地JS/中文及HTTPS DOM通过，启动期RELRO子进程/preload通过（未验RELRO文件内容），HOME PID11143 DNS sent=1。60秒103帧/5706命令、119路径及既有服务判据通过，HOME/SystemUI单次。外层采集返回1原因未确定；原system.py全部后置判据对同轮结束现场只读复核退出0，不另跑手机；日志out/runtime33/webkit/{offscreen-accepted,accepted-recheck}.log及accepted-{guest,5,8,presents}.log。最终8.log仍有一次Binder -14，进程/时机不能确定，不能宣称整个会话无Binder错误；下一主攻renderer Binder -14，binder/compat.h的process_vm复制目前丢原errno、统一转EFAULT，本轮未改。客体约60秒闲置ColorFade经SurfaceTexture/EGLImage 0x300c崩system_server也未修，当前只保持客体测试窗口唤醒，不代表熄屏稳定。当前好包out/local-system.zip、手机files/local-system.zip，备份out/runtime33/webkit-good.zip；services cba19af9…3f12a、JSON76793446…50e3、HOME742847a7…9747d、DNS89367277…63be6、bootstrap85aafc5c…22f696。只读ps已确认UID10227零残留。宿主完整重建/非增量安装，loader/Zygote JNI未改；仅自家/data、不用su、不动宿主system/vendor，不抢宿主焦点，无Debian依赖。本轮运行已完成，不再重复本轮手机测试；下一轮处理Binder诊断与ColorFade。其余Keystore/KeyChain/downloads/Linux UID隔离缺口不变。下方均为历史记录。

> **2027-01-01 最新：公开 AppOps 服务与策略97类整体替换并真机通过。** [实现与结果](2027-01-01-m5-public-appops.md)。com.android.server.appop93类+AppOpsPolicy全族4类，757方法原样不改；公开classes9.dex直接提取，旧TWOYI_BRINGUP_MINIMAL字段与缺定位服务跳过分支删除，真实客体LocationManagerInternal提供监听。新增appops33.py/AppOpsCheck.java，services33在notification之后替换。普通HOME自身check/note/start-finish与7项越权拒绝通过；45秒exit0、57帧/2688命令、118路径，既有通知发布列表/权限/用户/进程/socket/网络等检查全部保留，alarm lateMs=6、SystemUI单次。现场out/runtime33/appops/，好包out/local-system.zip、手机files/local-system.zip，备份out/runtime33/appops-good.zip；services SHA9777468b…8d2ade、JSON656fecfa…d0a457、bootstrap85aafc5c…22f696、HOME83aab0be…0179a。旧兼容位直接读取类6→5：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、WebViewUpdateServiceImpl；下一步WebView真实依赖，不可直接删全局位。前轮可见HTTPS最终失败仍未重测，本轮只离屏，不抢手机前台。未改宿主APK/loader/Zygote JNI，不编完整AOSP，无Debian依赖，只写自家/data不用su；Keystore/KeyChain/downloads等既有缺口保留。下方为历史记录。

> **2027-01-01 最新：公开通知包232类整体替换并真机通过。** [实现、来源、验证与边界](2027-01-01-m5-public-notifications.md)。固定公开QPR3的2337方法中2332原样、5处适配；旧coreUiEffectsUnavailable与ZenModeConditions.TWOYI_BRINGUP_MINIMAL实际删除，公开通知权限/排序/监听器/Zen逻辑保留。新增notification33.py、NotificationEffects.java、NotificationCheck.java；ProcessDex增加notifications-extract/replace和classes8.dex；services33次序storage→startup/network→process→user→lock→notification→其他网络。ro.container.notifications=visual-user0-v1，保留自研“音效不可用”查询端点；无音频播放/振动/硬件灯输出，不伪造播放成功。公开buzzBeepBlinkLocked原样，通过空AudioManager走原分支。仅check-services测试在阶段600真实授予HOME的POST_NOTIFICATIONS，并在原始mNotificationLock下观察mNotificationList的发布/更新/移除3状态，HOME逐步等待私有标记；不能只用也返回enqueued记录的getActiveNotifications当完成证明。不开放HOME监听权/勿扰权。普通HOME渠道/发布/更新/取消/删除与7项真实Binder权限拒绝通过，Zen不变。最终45秒exit0、90帧/4089命令、118路径，原有用户/进程/socket/网络/LockSettings等回归保留，alarm lateMs=9。最终日志out/runtime33/notification/offscreen-final.log与检查时快照offscreen-final-guest.log；同一services的前次可见HTTPS通过（https-before-publication.log、resolver-20270101-003411）；最终可见重试未通过（https.log、resolver-20270101-004356，ERR_NAME_NOT_RESOLVED及失去前台焦点，实际浏览器DNS响应sent=0原因未定位）。resolver_ui误将首个DNS辅助进程当浏览器，browser_alive=False不是浏览器崩溃证明；勿抢占手机前台。之前AudioStatus误判、隐藏API夹具失败、旧HOME摘要拒绝和active-list-only基线均留存，不混作最终证据。当前好包out/local-system.zip、手机files/local-system.zip；备份out/runtime33/notification-good.zip。services SHAd681068f…1b6538、JSON6f0e5b71…6fed4f、bootstrap85aafc5c…22f696、HOME8e88d50a…4a74437。未改loader/Zygote JNI/宿主APK，未重装宿主。旧全局兼容位直接读取类8→6：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、AppOpsPolicy、WebViewUpdateServiceImpl；下一主攻AppOpsPolicy等剩余服务，不可直接删全局位。通知栏视觉/真实监听器回调及全部Zen条件未完整验收；客体Keystore/凭据加密/Linux UID隔离仍缺，SystemUI/资源/其他未选JAR和部分HAL仍来自样本。TrustManager授权后端/KeyChain/downloads缺失、guest shell UID2000启动拒绝保留。不编完整AOSP、不依赖Debian；手机只写自家/data、不用su、不碰宿主system/vendor。下方为历史状态。

> **2027-01-01 最新：公开 LockSettingsService 28 类完成替换并真机通过。** [实现、验证、摘要与边界](2027-01-01-m5-public-locksettings.md)。公开314方法替换旧316，304方法原样、10处适配；删除shouldSkipKeystoreUnlockWork及桥方法，公开onUnlockUser Runnable原样。新增lock33.py/LockProfile.java/LockCheck.java，ProcessDex增加locks-extract/replace和classes7.dex；services33次序storage→startup/network→process→user→lock→其他网络。新ro.container.credentials=none-user0-v1配合plain-user0-v1，要求无存储凭据/SP handle、无加密/secure-lock特性和无客体GateKeeper/Keystore。操作明确不支持，不提供假令牌或验证成功。仅离屏标记触发9项系统进程内无后端拒绝/前后空状态检查，普通HOME经Binder完成3项能力/9项越权检查。45秒exit0、68帧/2747命令、118路径，原有用户/进程/socket/网络回归通过；HTTPS正文实看通过，SystemUI单次、21PID退出零残留。日志out/runtime33/lock-{home-build,pack,offscreen,offscreen-guest,https}.log；现场out/local/resolver-20261231-235922/。好包out/local-system.zip、手机files/local-system.zip，备份out/runtime33/lock-good.zip。services SHA98374e1e…2bacf6b、JSON76dff1d0…e03a8b、bootstrap5430cdba…73094、HOME5a3741f3…cb512。宿主APK/loader/Zygote JNI未改、未重装宿主。全局兼容位直接读取类9→8，下一主攻通知/Zen/AppOps等剩余服务。TrustManager的keystore authorization缺失、KeyChain/downloads缺失和guest shell UID2000启动拒绝仍存在；无凭据加密/客体Keystore/Linux UID隔离；其余未选服务/SystemUI/资源/JAR/部分HAL仍依赖样本。不编完整AOSP、不依赖Debian；手机仅自家/data，不用su、不碰宿主system/vendor。下方为历史状态。

> **2026-12-31 最新：公开 UserController 32 类完成替换并真机通过。** [实现、结果、摘要与剩余边界](2026-12-31-m5-public-usercontroller.md)。固定公开 QPR3 services.jar：32类/257方法替换旧32类/261方法，仅finishUserBoot的慢启动诊断使用自研StartupPolicy.elapsedSinceStart；256方法原样，公开解锁/广播状态机保留。删除旧提前解锁、解锁去重/延迟广播添加，删除前轮临时SystemServiceManager.getBootElapsedTimeForDiagnostics(J)J；Manager为原样公开实现。新增user33.py；ProcessDex增加users-extract/users-replace和classes6.dex，构建次序storage→startup/network→process→user→Connectivity/Stats/Tethering。UserCheck在真实LOCKED_BOOT_COMPLETED写DE，BOOT_COMPLETED核对UserManager已解锁并完成独立CE/DE读写，system.py要求各一次及顺序正确；不宣称凭据加密或USER_UNLOCKED接收。普通untrusted_app/Linux UID10227下45秒exit0、59帧/2476命令、118路径，HOME/phase1000/权限和原有进程、socket、网络等回归通过；user-offscreen.log、user-offscreen-guest.log。独立可见HTTPS正文实看通过，SystemUI单次、21PID退出零残留；user-https.log、out/local/resolver-20261231-225704/。ZIP四项与本机构建一致；services SHA82f9eb5f…e1088d8，JSON193ae8e8…ab2b596，HOME26150233…c62b6b，bootstrap未变062b97d6…18901。当前好包out/local-system.zip、手机files/local-system.zip，备份out/runtime33/user-good.zip。宿主APK/loader/zygote未改，未重装宿主。本轮查明最终services仍有9类读ro.twoyi.bringup_minimal：DeviceIdleController、BatteryStatsService、SyncManager、job.controllers.ConnectivityController、LockSettingsService、NotificationManagerService、ZenModeConditions、AppOpsPolicy、WebViewUpdateServiceImpl；全局位不可直接删，UserController本来无直接读取。下一主攻公开LockSettingsService与无keystore/gatekeeper后端的明确能力边界。前轮也存在的keystore authorization/KeyChain/downloads缺失、guest shell UID2000启动拒绝仍未解决。其余未选服务/SystemUI/资源/JAR/部分HAL仍依赖样本；仅普通user0目录，无客体加密和Linux UID隔离。不编完整AOSP，不依赖Debian；手机只写自家/data，不用su、不改宿主配置、不碰system/vendor。下方为历史状态。

> **2026-12-31 最新：公开 AMS / ProcessList / ActiveServices 已替换完成并真机通过。** [实现、回归与边界](2026-12-31-m5-public-processes.md)。固定 QPR3 services.jar 全族 139 类替换旧 141 类，移除 EarlySystemUserHomeStarter 与多余 lambda；1406 个方法只适配 5 个，公开 systemReady/finishBooting 原样。process33.py / ProcessDex.java / ProcessPolicy.java 接入 services33，诚实报告无客体 lmkd、校验 mount mode、停止不存在 daemon 的重连、无 app-zygote 时保留 primary/WebView HostingRecord、避免 persistent SystemUI 重复启动。普通/隔离服务各两轮，身份4/死亡4/重绑定2通过。首轮夹具 Path.of 不适配API33，已改 FileReader。可见启动随后暴露 sys.boot_completed 属性连接 ENOENT；不是缺属性后端，loader 的 bind/connect 共用全局地址缓冲。新增 PropertyCheck 在旧代码直接复现连接到不存在的 socket；已局部改成 handler 栈内地址，按完整64位 syscall PC识别自身调用，其他路径策略不改。宿主APK因此完整重建并以 --no-incremental -r 更新；Zygote JNI/客体属性服务未改，绝无宿主属性转发。修复后八线程1000次属性写读/4000次不存在socket连接通过，最终离屏45秒、75帧/3637命令、118路径摘要、既有所有检查通过；out/runtime33/process-property-after.log、process-property-after-guest.log。HTTPS正文实看通过，SystemUI单次、21客体PID退出零残留，out/runtime33/process-https-final.log、out/local/resolver-20261231-221006/。首轮失败日志 process-https.log、resolver-20261231-215534/ 与 property-before 日志均保留；新并发检查加入硬断言之前原脚本退出0不算该项通过。当前好包 out/local-system.zip、手机 files/local-system.zip，备份 out/runtime33/process-good.zip；services/JSON/bootstrap沿用本轮生成，HOME已重建，核对118路径。下一主攻公开 UserController 与解锁/用户广播链，再消除其他服务的 ro.twoyi.bringup_minimal 依赖；该位暂不可删。网络累计删除67类不与141/139替换混算。仍有未选服务、SystemUI、资源与部分HAL依赖样本；共享Linux UID不等于安全隔离。不编完整AOSP、不依赖Debian。手机只写自家/data，不用su、不改宿主设置或其他应用、不碰system/vendor。下方均为历史状态。

> **2026-12-31 最新：公开 SystemServer 与 SystemServiceManager 共 15 类已替换并真机通过。** [实现、来源、摘要与限制](2026-12-31-m5-public-systemserver.md)。从固定公开 QPR3 services.jar 选 SystemServer 全族 12 类与 SystemServiceManager 全族 3 类，旧定义实际移除；SystemServer 47 方法保留全部签名，43 原样/4 适配；Manager 44 公开方法原样，另加自研 getBootElapsedTimeForDiagnostics(J)J，供未迁移的 UserController 使用。新增 startup33.py/StartupPolicy.java，16 个无后端可选生命周期明确省略；公开核心顺序、定位/country/twilight 与 boot phases 保留，自研网络端点接回。删除 ro.twoyi.hal.gps 注入，新增 ro.container.startup=app-data-v1；仍保留 ro.twoyi.bringup_minimal 给 AMS/ProcessList/ActiveServices 等未迁移服务，移除全局位的试验 35 秒无 HOME，不能将主类替换当作可删全局位。网络累计 67 个私有类删除口径不变。最终离屏 35 秒、57 帧/2574 命令、117 路径摘要，HOME/phase1000/BOOT_COMPLETED、PermissionController、既有网络/权限、键盘、alarm/AppSearch 通过；原断言误拦 SystemUI 的旧标记，限定到 SystemServer 后复用同轮完整现场复判退出 0，记录 out/runtime33/startup-offscreen-recheck.log，原 startup-boot-accepted.log 退出 1 要如实保留。独立可见 HTTPS 正文已实看，SystemUI 单次、21 客体 PID 退出零残留，out/runtime33/startup-https.log 与 out/local/resolver-20261231-212944/。当前好 ZIP 为 out/local-system.zip 和手机 files/local-system.zip；前轮备份 out/runtime33/wifi-good.zip。services.jar / services33.json / bootstrap.jar SHA 分别 cd78f5c5…5e80917 / c6ae6707…545f64 / b47da921…2629ed。下一主攻公开 AMS/ProcessList/ActiveServices 与自研进程启动适配，再逐项消除其他兼容服务对旧全局位的依赖；其余 services.jar、SystemUI/资源、Provider 和部分 HAL 未迁移。宿主 APK 未改/未重装，不改 loader/假根，不编完整 AOSP、不依赖 Debian；手机只写自家 /data，不用 su、不改宿主设置或其他应用、不碰 system/vendor。下方为历史状态。

> **2026-12-31 最新：Wi-Fi 私有服务已整体替换，网络累计移除 67 个样本专用类。** [实现、范围与结果](2026-12-31-m5-wifi.md)。旧 service-wifi.jar 的 3,087 类由 3 个自研类替代，15 个 TwoyiWifi 类实际删除；公开 QPR3 IWifiManager/IWifiScanner 为 159/3 方法，接口/事务号逐项核对。framework-wifi.jar 已确认原本就与公开版本同字节（781 类，SHA b575f800…19e6d9aa），现固定从公开来源提取，不冒称新替换了私有 Framework。自研 WifiControl/WifiScannerControl 只报告无客体无线后端，不碰宿主开关/扫描/配置；公开 Framework 保持无 FEATURE_WIFI 时 WifiManager=null，SystemServer 无条件发布标准能力 Binder。四个 oneway 调用都有失败/无样本回执；被动回调按 token+种类去重、所有者与每 UID16/总128限额，死亡清理已接入未单独注入。最终真机离屏35秒、58帧/2660命令、116路径摘要；HOME独立进程无硬件/关闭/无连接、3项控制失败、7项越权拒绝、4种异步回执、重复/限额/释放及空回调拒绝通过，既有服务检查通过。首轮新增测试误把无硬件时的空 manager 当失败，仅改测试保留公开特性门；WifiInfo.CREATOR 不在SDK，改读固定QPR3序列化前缀，不放宽隐藏API。HTTPS正文实看通过，部分非中英法文字仍缺字；SystemUI单次，21PID退出零残留，out/local/resolver-20261231-210154/。日志 out/runtime33/wifi-{boot,guest,https}-final.log。当前好ZIP为out/local-system.zip及手机files/local-system.zip，前轮备份out/runtime33/tethering-good.zip。HOME/Bootstrap在本机、ZIP、手机摘要一致，分别8bd423e8…a4fd085c / 76e40bee…ef371ae。下一步集中迁公开SystemServer启动策略；主类/未选服务、SystemUI和资源仍依赖样本，尚不能独立生成整包。不编完整AOSP、不依赖Debian、不改loader/假根、不重装宿主APK；手机仅自家/data，不用su、不改宿主设置或其他应用、不碰system/vendor。下方为历史状态。

> **2026-12-31 最新：tethering 与 Connectivity 初始化器已自研，网络累计删除 52 个样本专用类。** [实现、边界与复现](2026-12-31-m5-tethering.md)。删除 TwoyiOfflineTetheringService，公开 QPR3 AIDL 选 12 类，核对 connector/event/int-result 的 11/8/1 方法与事务号；自研 TetheringControl 使用 oneway 回调返回权限失败与不支持。只报告客体无共享后端，不控制宿主热点/USB；包名/权限检查、空初始事件、token 去重/所有者、每 UID16/总128限额、释放与 linkToDeath 已接入，死亡注入未单独验收。ConnectivityServiceInitializer 全部重写，只发布 connectivity/tethering。最终包离屏35秒、59帧/2617命令、113路径摘要；HOME独立进程1项不支持、10项越权回调、空状态、重复/限额/释放通过。首轮测试读取隐藏 CREATOR 被拒，改为按固定公开 AIDL 格式解析后通过；不改应用隐藏 API 限制。HTTPS正文实际显示，SystemUI单次，21 PID退出零残留，记录 out/local/resolver-20261231-203549/、out/runtime33/tethering-{boot,guest,https}-final.log。构建链 services33→connectivity33→netstats33→tethering33，check_staged 以最后阶段 service JAR为准；最终 service SHA fba0f434…d8279657。当前好 ZIP为 out/local-system.zip及手机私有files/local-system.zip，前轮备份 out/runtime33/stats-good.zip。下一步 Wi-Fi，再迁公开 SystemServer；主类、其他未选类/SystemUI/资源仍依赖样本，热点/流量计量未实现。不改宿主代码/loader、不重装APK、不编完整AOSP镜像、不依赖Debian；手机仅自家/data，不用su、不碰system/vendor、不改宿主设置。下方为历史状态。

> **2026-12-31 最新：网络统计已自研替换，网络部分累计删除 51 个样本专用类。** [实现、边界与复现](2026-12-31-m5-network-stats.md) · [前轮默认网络与回调](2026-12-31-m5-connectivity.md)。删除旧统计类族 5 类；NetworkStatsServiceInitializer 已重写为自研发布逻辑。公开 QPR3 framework-connectivity-t.jar 选 8 个 AIDL 类，核对服务 17/会话 10 方法与事务号；生成 StatsBinder 转发 StatsControl。共享 Linux UID 下无按客体 UID 计量后端；直接字节/包计数返回 -1，历史/provider/配额明确不支持，不创建空历史会话；移动 helpers 对客体空接口清单仍求和为 0，不是宿主移动流量测量。最终包离屏 35 秒、62 帧/2832 命令、111 路径摘要；HOME 独立进程 16 项计数返回、12 项越权拒绝、3 项不支持、3 项畸形请求、count=0 幂等通过。HTTPS 正文显示，SystemUI 单次启动，21 客体 PID 退出零残留；两轮真机均首轮通过。日志 stats-{boot,guest,https}-final.log，截图/回收清单 out/local/resolver-20261231-200354/。构建顺序 Connectivity → netstats，两阶段 JSON 分别记录中间和最终 service-connectivity.jar 摘要；check_staged 以最终阶段为准。下一步主攻 tethering/Wi-Fi，之后迁公开 SystemServer；主类/启动裁剪及其他未选类仍来自样本，尚不能独立生成完整系统包。本轮未改宿主代码、未重装 APK；手机仅自家 /data、不用 su、不碰 system/vendor、不改 loader、不编完整 AOSP 镜像。下方为历史状态。

> **2026-12-31 最新：services.jar 的 68 个存储类已换成公开 QPR3 实现。** [替换、目录后端与真机回归](2026-12-31-m5-public-storage.md)。旧同名类实际移除，5 个方法接自研 PlainStorage；仅内部 user0 已准备目录，无 vold/storaged、加密、挂载或检查点。HOME/SystemUI、四类越权存储请求拒绝、HTTPS、中文输入通过。其余 services.jar、定制网络、SystemUI、资源等仍依赖样本；下一步集中启动裁剪与网络适配。手机仅自家 `/data`，不改 loader，不编完整镜像。下方为历史状态。

> **2026-12-31 最新：默认 framework.jar 已切换公开 QPR3 GSI 组件。** [来源、适配与真机检查](2026-12-31-m5-public-framework.md) · [AOSP InputReader 与自研 VirtualHub](2026-12-31-m5-inputreader.md) · [SDK 系统服务 JNI](2026-12-31-m5-platform-services.md)。标准 ViewRoot 所需 UI 音效查询由自研端点明确报告不可用，不提供音频播放。下一步处理 services.jar 启动、存储与网络适配；SystemUI、资源、其他 JAR 和部分 HAL 仍依赖样本。只写自家 `/data`，不改 loader，不编完整镜像。以下为历史记录。

> **2026-12-31：默认桌面已换掉定制 Bionic、网络客户端、HWUI 和 Vulkan loader。** [Google API 33 组件来源、真机结果与复跑](2026-12-31-m5-sdk33-runtime.md)。真机 HOME、HTTPS、显式旧后端和回退后默认重启通过，12 个路径实测校验。旧 DNS 回退会恢复旧 Bionic。下一步处理 Android 13 QPR3 的 libandroid_runtime 与相机 JNI 版本差异；Framework、ART 和部分 HAL 仍来自兼容镜像。只写自家 /data，不改 loader，不编完整镜像。

> **2026-12-31：默认系统包两份 Binder、两份 HIDL 均已替换。** [平台 Binder 单组件构建与真机验收](2026-12-31-m5-platform-binder.md)。平台权限代码来自 AOSP 13，传输走用户态 broker。普通应用域两轮 HOME、HTTPS 和显式回退通过；演示包仍保留旧库。下一步分离定制 Bionic 依赖，Framework/ART 和部分 HAL 仍来自兼容镜像。只写自家 /data，不改 loader，不编 AOSP 镜像。

> **2026-12-31：已换掉系统和 VNDK 两份 libhidlbase、VNDK libbinder。** [公开运行库、权限缺口与验收](2026-12-31-m5-vndk-binder.md)。真机 7 个角色确认公开 HIDL，Composer 确认连接用户态 vndbinder。桌面、权限、HTTPS、显式回退和 .invalid 错误页通过。下一步单独替换平台 libbinder，保留真实权限语义。定制 Bionic、Framework/ART、部分 HAL 仍依赖镜像；不编整套 AOSP，不改 loader，手机只写自家 /data。

> **2026-12-31：系统 ZIP 已移除镜像 hwservicemanager。** [自研 HIDL 目录、验收和复跑](2026-12-31-m5-hwregistry.md)。默认和回退传输都使用新目录。真机通过发布者 PID 拒绝、继承查询、通知回调、HOME、HTTPS、错误页和回退。修复离屏 SystemUI 重启，以前仅凭开机广播不能证明它稳定。下一步核对上层 libhidlbase / libbinder 的公开替代与 ABI；定制 Bionic、Framework/ART 等仍依赖镜像。绝不自编 AOSP 镜像，手机只写自家 /data。

> **2026-12-30：系统桌面默认已切换公开源码 Binder/HIDL 传输和自研 DNS。** 自研 Registry 启动 MIT broker，原 bcs/bis 和 twoyi_hal 监听在新模式关闭；nativeBinder / nativeDns 分别传 false 回退。最终包通过真机 HOME、BOOT_COMPLETED、权限、浏览器 HTTPS/失败域名及旧后端回退，三轮浏览器退出零残留。已修复 Toast 需要第25个窗口槽导致的 SystemUI 崩溃；之前级联故障中一次 Binder -14 未独立定位。普通应用域，仅自家 /data，无 su、宿主分区或 loader 修改。上层 libbinder/libhidlbase、定制 Bionic、Framework/ART 仍依赖兼容镜像。绝不自编 AOSP 镜像，逐项稳定后再选可追溯预制 lite 镜像。[本轮结果和复跑](2026-12-30-m5-public-binder.md) · [独立 DNS 首轮](2026-12-30-m5-independent-resolver.md) · [桌面检查点](2026-12-30-m5-full-desktop.md)。下方是历史状态。

> **2026-12-30 最新：标准中文输入已通，下一轮转向完整桌面。** 宿主现用输入法→自研InputConnection/继承socket→客体SystemServer broker→标准自研InputMethodService→原版WebMonkey/WebView109。普通启动真实拼音选词“你好”已进入网页；最终自动回归19项、26条独立DOM事件，组合/中文/emoji删除/选区/焦点与旧连接拒绝、4500字符及跨4096快照选区均通过；HWC84帧/主codec50帧，普通untrusted_app/LinuxUID10227，19客体PID全回收。密码遮蔽仅实现未专测，富文本/剪贴板等未覆盖。最终APK及系统ZIP已投放，测试退出，reverse撤销；无需Debian，loader/假根未改，手机仅写自家/data，无su/system/vendor/宿主设置修改。**基本HOME与应用启动/返回已经能用；下一主攻SystemServer HWUI、SystemUI/导航/通知/最近任务及桌面启动稳定性，网络状态/下载/媒体作为后续缺口。** Framework/ART/定制libc/socket Binder仍依赖兼容镜像，不称全功能或独立Linux隔离。详见[本轮实现、结果与复跑](2026-12-30-m5-browser-input.md)。下方“尚未实现文本输入”等是旧检查点。

> **2026-12-30 最新：浏览器真实外网已通，优先于下方静态定位和本地网页快照。** 新增自研host_dns通道2窄适配，宿主正常getaddrinfo；原版WebMonkey/WebView在普通untrusted_app通过https://example.org/、HTTPS IANA和真实HTTP IANA；不存在域名返回客体EAI_NODATA=7，浏览器诚实显示ERR_NAME_NOT_RESOLVED。最终HTTP轮4context/HWC44帧/主codec17帧；HTTPS IANA、负例、最终HTTP各轮18客体PID全回收。监听固定abstract twoyi_hal，冲突失败；SO_PEERCRED+本会话PID/starttime认证、4连接预算、严格360B/988B结构、分片传输期限、未知通道拒绝并限流日志，子进程关闭继承FD。**3秒仅为传输期限，宿主libc解析本身仍用系统resolver超时，退出可能等待慢解析；通道19/framework网络状态尚缺，DnsConfig警告仍在。下一主攻标准InputConnection/客体IME文本输入，尚未写IME代码，不要将本轮称全功能完成。** 手机已完整更新最终APK并退出会话，只写自家/data，无su/system/vendor/宿主设置变更；system ZIP、guest/framework/browser和loader假根均未改，无需Debian。普通及ASan/UBSan本机协议/凭证/容量/退出检查、NDK/Java/完整APK构建通过。详见[外网结果与复现](2026-12-30-m5-browser-network.md)。

> **2026-12-30 设备桥接静态定位，运行基线仍为下方浏览器记录**：已重读官方旧 App 固定源码及电源/Wi-Fi patch，并定点反汇编当前 Android13 镜像。公开输入由宿主事件→Unix socket→虚拟设备描述/事件，属性修改写私有 rootfs/vendor/default.prop；13 相机/音频/传感器/GNSS等客体 HAL 连接 `twoyi_hal`，不等于物理设备全透传。**当前实际打包的 libc 有定制 DNS：getaddrinfo 域名分支→通道2（360B请求/988B响应），另有原始DNS通道19；主线缺宿主对端。握手须回显channel ID，不是固定回1。** 尚未捕获此次Chromium失败调用，不能认定唯一根因；未写运行代码、未上机。下一步先自研宿主解析和窄兼容对端，处理会话认证/固定socket名冲突，再验真实域名HTTP/HTTPS与网络状态，之后文本输入；不重建整套Wi-Fi、不回退私有图形库、不碰loader/假根。旧文档笼统称13 libc为stock的结论已加纠正。详见[源码定位与协议](android-container/2026-12-30-twoyi-device-bridges.md)。

> **2026-12-30 浏览器当前检查点，优先于下方历史快照**：主场景已转向原版 WebMonkey v04.13.02。镜像原版 WebView 109.0.5414.123 经真实 PMS/AMS/主 Zygote/WebView 子 Zygote 启动，在 marble / Android13 / untrusted_app 中完成本地 HTTP 网页 CSS/文字、JavaScript 按钮、Canvas 图表、链接跳转、BACK 返回和连续滚动。修复同线程 eglMakeCurrent 切换 context 时对原 surface 的错误占用判断；本轮5 context、HWC167帧、86输入全部 accepted，退出17个客体PID全回收。新增 WebView 准备进程1037、子 Zygote1053和 renderer99000的受限派生；fork请求仍校验原SystemServer PID+starttime+SO_PEERCRED，身份表原子占槽避免并发覆盖。所有进程共享Linux UID10227，不将多进程或sandboxed名称当作独立安全隔离。**外网 https://example.org/ 显示 ERR_NAME_NOT_RESOLVED，尚未到TLS阶段；下一步集中DNS/联网和文本输入**，不再单独扩散图片手势任务。ES3、异步native fence、任意AHB/YUV、SystemServer通用HWUI等仍未通。未改loader/假根、框架或目标APK，图形桥不依赖两仪私有图形协议，Framework/ART/socket Binder仍来自兼容镜像。手机只写自家/data，绝不碰system/su/宿主配置或其他应用；无需Debian。会话已退出、本轮adb reverse已撤。见[浏览器里程碑与复跑](2026-12-30-m5-browser.md)。

> **2026-12-30 图片阶段历史检查点，后续以顶部浏览器记录为准**：原版 Material Files1.7.5 已通30张硬件缩略图、真实权限页→AppOps授权/撤销→系统ResolverActivity→原版ImageViewerActivity；1536×1024与4096×3072图片实际显示，返回/切页通过。4K真实AHB 50,331,648B；尺寸上限每边4096、原64MiB登记预算保留，峰值58,490,880B。4K双击放大未确认，不计通过。授权跨完整宿主更新/客体冷启仍为UID10010/op92/mode0，独立observer越权查询/设置均EX_SECURITY。Zygote仅增加guest uid=gid1000、精确system:ui例外，并将fork调用者固定为原SystemServer PID+starttime，其他低UID仍拒绝；Linux身份不变。最终HWC297帧/55输入全accepted/退出15客体PID全回收。前轮多context EGLImage缩略图、后台恢复、书签持久化与Fossify/固定窗口/codec回归保持为历史已证，本轮未重复跑全套。阶段550偶发、MediaProvider缺失、异步native fence、ES3/任意AHB/YUV、SystemServer通用HWUI/任务转场未解决。下一步先定位真实手势时序与资源寿命，不重查已通首帧。所有手机写入只在/data；不碰system/su/宿主配置/loader假根，不需要Debian；已从自家按钮退出会话。仍依赖兼容镜像Framework/ART/socket Binder。参考AOSP13 Settings/AppOps、原版Material源码和Oronix槽位寿命；未迁移Wayland。产物SHA与具体边界见[本轮里程碑](2026-12-30-m5-scene-persistence.md)。

> **本轮收尾**：最终 `container.apk` 已完整更新；同包默认软件 Canvas 完整交互回归 exit0，HWC270帧、19输入 accepted、14客体PID回收（`system-ui-20261229-215539`）。此前一轮在首帧前的 PermissionController 阶段550初始化失败，InputBridge等待启动完成超时；未改代码重跑通过，根因仍待定位，不能称为已修复。详情见下方 HWUI 里程碑的“最终打包与软件模式回归”。

> **2026-12-29 最新 HWUI 实测（优先于下方历史检查点）**：原版 Fossify 1.4.0 在 marble / Android13 / untrusted_app / Linux UID10227 通过公开 gfxstream GLES codec + 自研 EGL/BufferQueue/AHB 窗口桥完成真实 HWUI 主界面、菜单、设置、`7+8=15`、BACK 与退出回收。应用 codec 188 帧 / 20,952 包 / 613 控制请求；HWC 282 帧；19 输入全部 accepted；14 客体 PID 全部回收。关键修复：按宿主能力确认 ES2 RGB8/RGBA8 声明，解除 Skia 空 Surface；GPU buffer 携带 FLIP_V，并按实际方向保留全屏像素检查。临时信号诊断已移除。每 context/share/TLS 与 PID/starttime、backing/lease 校验已接入；此次仅一个 context，多 context 尚未实测。普通入口仍软件 Canvas；开发入口 `--ez hwui true`；复跑 `gfxprobe/tests/local_sf/system_ui.py SERIAL --staged --fossify --hwui`。下一主攻沿已通 codec 拓展多 context/EGLImage/同步及其他真实应用，不再重查 EGL_BAD_MATCH 或逐个手写 GLES。Framework/ART/socket Binder 仍依赖兼容镜像，不宣称完全摆脱两仪；loader/假根线未改。手机所有写入仅 `/data`，绝不碰 system。详见 [HWUI 里程碑](2026-12-29-m5-hwui.md)和[真机摘要](../gfxprobe/evidence/2026-12-29-marble-hwui.txt)。

> **2026-12-29 GLES 编解码落地（后续新增）**：独立调研已回交，主线新增 `gfxprobe/codec/`，固定公开 gfxstream `f2a035a1d2cb`，用真实 protobuf v21.12 lite 解决构建依赖。NDK28.2/API33/arm64 的 guest encoder 与 host decoder 两个共享库均完整链接；本机软件 Mesa 经 Unix stream 往返的 VBO/IBO offset、纹理子更新、FBO/stencil、client arrays 像素检查通过，37字节分片重复通过（各125包，最大262188 B），协议边界与缺失函数检查通过。仅 ES2/helper 预检集合，非完整扩展/ES3；生成代码/上游源码/二进制不入Git。未操作手机或Debian、未动loader/假根、未接入localsf，**手机 HWUI context/首帧仍未通**。下一步集中实现 EGL window producer→经认证的 GPU AHB→宿主FBO color+stencil→实际glFinish确认→queue，并接每context encoder/decoder、share/current与framebuffer0。无需重做codec调研或重跑软件Canvas。见[本轮结果](android-container/2026-12-29-gles-codec.md)和[构建入口](../gfxprobe/codec/README.md)，复现 `python3 gfxprobe/codec/build.py all --run`，并发限制2。

> **2026-12-29 HWUI 源码对照（运行基线仍为 7f2cc1e）**：已读 gfxstream、libhybris、Oronix 与老两仪宿主入口。确认窗口 producer 与 GLES 语义是两个独立缺口；当前驱动仅定义 142 个 ES2 核心入口中的 52 个，且多有限制，不能靠逐次启动补函数推进通用 HWUI。主线自研 ANativeWindow/BufferQueue→经认证的宿主 AHB 渲染附件→queue/swap；优先验证公开 GLES 编解码层的复用边界。首帧同步可先在宿主实际 glFinish 完成后 queue(-1)，再优化异步 fence。独立调研提示词与固定源码入口见 [HWUI 参考与任务](android-container/2026-12-29-hwui-reference.md)。本轮仅源码核对，未改运行代码、未测手机、未宣称 HWUI 已通；尚未实际委派该独立任务。

> **2026-12-29 HWUI 后续检查点**：新增显式 `--ez hwui true` 开发会话，普通启动仍用已通过的软件 Canvas。真实 AMS/Zygote 启动原版 Fossify 后，PID4595 / guest UID10010 成功连接独立 app_gpu 端点，宿主 EGL 初始化成功并处理 21 条请求；随后 HWUI 创建 context 报 `EGL_BAD_MATCH`，**未完成应用硬件绘制，也没有证实应用 GPU context 成功创建**。应用连接各用独立线程与 TLS EGL/GLES 状态，SO_PEERCRED+PID/starttime 认证，不能操作 SF 显示目标；退出 14 PID 全部回收。代码审查与 AOSP13 EglManager 对照定位下一接口：WINDOW_BIT/stencil 配置、window surface 的 dequeue/queue 与 GPU 缓冲绑定，以及 Skia 所需 GLES；当前驱动仅覆盖 SF 的 PBUFFER 合成路径。不要只改能力声明或复测软件路径。见[连接记录](../gfxprobe/evidence/2026-12-29-marble-app-gpu-channel.txt)与[里程碑](2026-12-29-m5-system-desktop.md)。

> **2026-12-29 原版第三方真实系统最新（优先于以下历史快照）**：已完成真实 PackageInstaller 安装未改写的 Fossify 1.4.0，PMS/AMS/Zygote/WMS 启动 MainActivity；菜单、设置、计算、BACK 返回 HOME 与宿主退出回收 14 个客体进程均通过完整回归（278 帧、19 条输入全部 accepted，exit 0）。安装后 APK 与原包 SHA256 一致，原应用 SQLite 保存 `7+8=15`。宿主私有应用库接入同一路径；首页点 Fossify 可自动安装并打开，已补验可见画面及 14 PID 回收。应用使用软件 Canvas：父 Zygote 在 specialization 前关闭 ThreadedRenderer，SF 仍走宿主 GPU；**应用端独立 HWUI 通道是下一主攻点，不能宣称已通 GPU 应用绘制。** 仍依赖兼容镜像 framework/ART/socket Binder、共享 Linux UID，系统工作树 `files/b` 每次重建不保留客体应用数据。手机 Enforcing、普通 untrusted_app / UID10227，应用无 su；所有写入只在 `/data`，不碰 system、宿主配置或假根线，不依赖 Debian。见[里程碑](2026-12-29-m5-system-desktop.md)、[真机结果](../gfxprobe/evidence/2026-12-29-marble-system-fossify.txt)、[回归脚本](../gfxprobe/tests/local_sf/system_ui.py)（`--staged --fossify`）。不要重跑已通的 HOME、Provider、原版 APK 软件绘制排障。

> 用法：整段（从下面分隔线开始到文件末尾）复制给强模型。之后由它做技术决策，我（本地执行者）负责动手执行并回报原始数据。

> **2026-12-29 可见系统桌面最新（优先于以下历史快照）**：真实 PMS/AMS/Zygote/WMS 启动自研 HOME，SF/宿主 GPU 实际上屏；从桌面打开计算器，通过真实 InputManager/InputDispatcher 完成并落盘 `7 + 8 = 15`，BACK 恢复 HOME，宿主退出回收客体进程。手机 Enforcing、普通 untrusted_app / Linux UID10227，应用无 su；所有写入只在 `/data`，绝不碰 system。输入 ready 与实际呈现同时满足才移除遮罩；当前关闭客体任务快照和转场特效，缺少的 SystemServer HWUI 不再阻断基本切页。唯一宿主 `io.androidcontainer.localsf` 的首页提供“启动 Android 桌面”；系统 ZIP 为 `files/local-system.zip`，系统工作树 `files/b` 每次重建。假根线未改，不依赖 Debian。仍依赖兼容镜像 framework/ART/socket Binder，仍共享 Linux UID，没有完整 SystemUI/通用 HWUI。**下一主线是在相同真实系统路径运行原版第三方 APK。** 详见[本轮里程碑](2026-12-29-m5-system-desktop.md)、[真机结果](../gfxprobe/evidence/2026-12-29-marble-system-desktop.txt)与[可复跑脚本](../gfxprobe/tests/local_sf/system_ui.py)。以下记录保留其各自时间点的事实。

> **2026-12-29 HOME 最新（优先于下文旧服务快照）**：手机恢复后已完成两轮真机。首次 HOME 由真实 Zygote 派生，但 AMS 的 Process.getUidForPid=Linux UID10227 与 ProcessRecord.guest UID1000 不一致，误判系统 SettingsProvider 死亡，HOME 超时崩溃。已在客体 Process.readProcLines 调用原平台解析器后，仅将已登记 PID+starttime、原值为本应用 Linux UID 的 /proc/PID/status 的 Uid: 结果映射到客体 UID；真实进程状态、未知/失效PID、错误和其他字段不变，未改 framework/JAR 或 /proc 内容。**第二轮普通 untrusted_app 域 60秒 exit0：真实 PMS/AMS/Zygote/WMS 启动自研 HOME PID6460（guest UID10005，父6172），完成480×800首次绘制，SF/宿主GPU产生19个离屏帧，阶段1000返回并收到真实 BOOT_COMPLETED。** PMS14包；PermissionController PID6368、guestUID10009，权限/角色/定位回归通过；无FATAL/应用ANR，13个客体PID结束后均回收。见 [HOME真机记录](../gfxprobe/evidence/2026-12-29-marble-system-home.txt)。当前仍是无界面仪器、latch=0，未验可见桌面/触摸/从HOME启动计算器；**下一主攻点为真实系统HOME接宿主显示和真实输入分发**，不要重跑定位/Provider问题。SystemUI未包含，KeyChain/contacts/downloads/libicing等缺失，Shell因uid>=10000策略启动被拒，未宣称完整组件兼容。自研HOME不使用TwoyiLauncher；framework与socketBinder仍来自兼容镜像。复现：gfxprobe下 `python3 -u tests/local_sf/system.py 192.168.31.124:5555 --home --seconds 60`（本轮宿主已完整安装，不用再install）。收紧后阶段1000/广播判据已用同轮原始日志回放并做删除标记的负例，无须为解析重跑手机。所有手机写入仅/data，无su授权、不碰system。

> **2026-12-29 系统服务线（本日最新，优先于旧快照）**：已解除 LocationManager 空指针，真机普通 untrusted_app 域的 --location --seconds 60 完整检查 exit 0。PMS 扫描 12 包，真实 LocationManager 与时区服务正常初始化；独立 Binder 客户端查到 passive/fused 两个 provider、gps=0、guest user0 enabled=1。客体 Zygote PID 26894 派生 PermissionController PID 27082（guest UID10007），权限与 SYSTEM_SHELL 角色落盘，550/600 分别在 4345ms/81ms 返回，60 秒无 FATAL/系统 ANR，十个客体 PID 结束后已回收。修复为切片启用已有 ro.twoyi.hal.gps 服务门控、加入原版 FusedLocation，并从派生 VINTF 移除未提供的 GNSS HAL 声明；源镜像/framework 不改，没有虚构定位数据。**下一主攻点是 HOME 启动与真实桌面帧**：当前切片没有 HOME 或 SystemUI，日志 No home screen found，BOOT_COMPLETED 延后，frames=0，未到阶段1000；60秒存活不等于完整 Android 启动。仍有非致命 KeyChain/contacts/libicing/keystore-authorization 依赖缺失。见 [本轮真机记录](../gfxprobe/evidence/2026-12-29-marble-location-bootstrap.txt)、[此前权限链记录](../gfxprobe/evidence/2026-12-29-marble-permissioncontroller.txt) 与 [检查点命令](../gfxprobe/README.md#android-13-系统服务启动检查点2026-12-29)。框架与定制 socket Binder 仍来自兼容镜像；PID+starttime 身份表和 SO_PEERCRED 认证区分客体UID，但共用宿主LinuxUID，不宣称内核隔离。假根线未改，不依赖Debian。用户保留 shell 临时 root，应用不给 su；手机所有写入仅在 /data，绝不碰系统分区或宿主设置，禁用增量安装。

> **2026-12-28 主线（优先于旧快照）**：真机普通应用域下，`io.androidcontainer.localsf` 的双页计算器已通过 `7 +` → B → 返回原 A → `8 = 15`、返回销毁、7 个客体进程回收与打包版冷启动恢复。原版 Fossify 1.4.0 已在开发模式通过启动别名、三点菜单关闭与重开、[Settings 实际显示](../gfxprobe/evidence/2026-12-28-marble-fossify-settings.webp)、返回原 MainActivity、计算与退出。客体 ViewRoot 使用软件 Canvas，独立弹窗由客体 SF 经宿主 GLES 合成。已继续通过第三级 CustomizationActivity、[字体选择和放弃修改两个 Dialog](../gfxprobe/evidence/2026-12-28-marble-fossify-dialogs.webp)、窗外取消及逐层返回，更新图形库后回归 292 帧、33 个输入事件。打包示例已通过额外五层全屏 Dialog 逐层点击、返回和再开关三次（434 帧、52 个输入事件）。8 个 AHB 输入槽按跨进程 FD 寿命回收，实测借出 17 次、运行中回收 11 次、10 次缓冲分配走共享内存，85 帧复用了已校验的合成结果。后续已将宿主显示与会话分离。HOME → 重接 MainActivity 后，8 个 PID 和客体区域实屏均验证通过；示例在后台实际完成延迟变色（462 帧、52 输入），Fossify 字体框恢复并继续操作（285 帧、33 输入）。桌面图标入口恢复测试因熄屏中断。下一步转向真实系统服务启动边界、应用端 HWUI 和图形调度。参见[图形主线与测试命令](../gfxprobe/README.md#真机本地-android-13-surfaceflinger兼容镜像)。手机只允许写 `/data`，绝不碰 system 分区。

> **状态更新（2026-12-17，优先于下文旧进度快照）**：工作已推进到 M5 图形桥接；M3 的“唯一 blocker”及“Debian 不可达”是旧记录，不能作为当前状态。Debian/QEMU 上，原版 guest 的 gralloc 已分配并注册 1×1 和两个 480×800 backing；1×1 backing 已用 `VK_EXT_external_memory_host` 导入、绑定 Vulkan image 并通过 `vkRegisterImageColorBufferGOOGLE`。独立 17×3 实测中 Vulkan 清屏后，子进程从同一 memfd 读到全部 51 个 RGBA 像素。首帧、present/fence 和手机验证仍未完成。guest 发出 `vkCreateBuffer(size=1<<62, usage=0x19ff)` 并收到诊断端 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；静态反汇编确认该 size 字段由 guest `VkBufferCreateInfo` 序列化而来。ANGLE 随后记录 OOM 警告但继续打印 OpenGL ES 3.1 初始化信息。旧文档把 capture teardown 的 EOF 误写成该错误导致连接关闭，已更正；10 秒 timeout 会终止 QEMU 采集组。ANGLE 为什么构造 4 EiB size 仍未知。system_server `ActivityThread.acquireProvider+364` 崩溃与该事件的因果也未确认。完整状态见 [M5 gralloc/image 导入记录](2026-12-16-m5-gralloc-image-import.md)。手机本轮未操作；设备写入纪律仍为只允许 `/data`，绝不触碰 system 分区。

---

## 0. 你的角色

你现在是**这个项目的技术主导者（lead）**。下面是全部已知事实、已验证结论、硬约束和当前卡点。你的职责是：判断方向、给出具体到可执行的下一步（代码/命令/实验）、以及识别我们可能看不见的结构性风险。

**执行分工**：你只输出决策与代码，不直接接触设备。我（本地执行者）拥有：一台 Android 13 真机的 adb root shell、仓库写权限、APK 构建环境、以及一个当前不可达的 Debian 主机。我会把你的结论变成实验，并**逐字回报原始输出**（不加工、不美化）。

**回报纪律**：你要求的每个实验，我会回传：命令、退出码/信号、原始 stdout/stderr、相关文件内容与哈希。你可以要求任何数据，但不要要求我"顺便看看"——请给出精确命令。

---

## 1. 项目目标（一句话）

在一台**普通、未 root 的手机**上，运行一个**完整的现代 Android 13 用户态**（`/system`、`/apex`、init、zygote、ART、system_server、HAL、SurfaceFlinger 那一套），作为可发行的 App。它是"Agent 原生 OS"的底座：先有完整 Android 沙箱，再谈 agent 能力。

## 2. 硬约束（违反即作废，不要建议这些路线）

1. **不做** namespace / chroot / proot / ptrace 作为核心机制（可以引用它们的历史结论，但不能作为方案）。
2. **不要求 root / su**。root 只用于诊断，不是产品前提。
3. **不编译 AOSP**。
4. **共享宿主内核**（不跑自己的内核/虚拟机）。
5. 设备实验**只能写 `/data`**：不碰系统分区、不 remount、不改系统配置。
6. 目标窄：现代 Android 13 guest + agent 原生 + 可发行。不要发散到多版本兼容。
7. 仓库保持干净：上游源码**不入库**（外置在 `/mnt/shared/ref-project/twoyi`）。
8. 证据纪律：
   - 每条结论标注 **已证 / 推断 / 未验证**；
   - **不混版本**（0.5.4 / 0.7.5 / iOS 1.5.1 / Android 13 是四条线，见 §4）；
   - QEMU/root 下的结果**不等于**手机产品证据；
   - 不要把一个具体失败（例如一次 `EBADF`）扩散成"该机制不可用"，先定位具体失败条件。

## 3. 参考对象（两仪 Twoyi）的机制真相

两仪**不是**容器（不走 namespace/chroot/proot/ptrace），它是：

- **ELF 解释器劫持**：把 guest ELF 的 `PT_INTERP` 指到 `dataDir/loader64`（宿主自带的自定义 loader），由 `libloader.so` 完成启动；
- **路径重定向**：loader + 被改过的 guest linker/libc 做 Fakechroot 式的路径改写；
- **exec 劫持**：guest linker 里被注入 `exec` 包装。

三条产品线（**不要混用**，见 §4）：0.5.4 = `TYLOADER` 协议（rootless）；0.7.5 = `__twoyi_ksu_*` / `TWOYI_KSU_DRIVER_V1`（**依赖 KernelSU，等于要 root，不可作为产品基座**）；iOS 1.5.1 = 我们手上唯一一份 Android 13 guest 的来源。

## 4. 资产与版本矩阵（已证，2026-12-13 复核）

| 包 | 大小 | guest | 关键产物 | 备注 |
|---|---:|---|---|---|
| `twoyi_0.5.4.apk` | 209,364,444 | Android 8.1 SDK27 | `libloader.so` 51,040 B / 17 导入；guest linker 含 `TYLOADER=` | rootless 线参考 |
| `twoyi_0.7.5.apk` | 221,241,766 | Android 8.1 SDK27 | `libloader.so` 147,768 B / 88 导入（混淆）；guest linker 含 `__twoyi_ksu_begin_exec` / `TWOYI_KSU_DRIVER_V1` | **依赖 KSU，弃用** |
| `twoyi_1.5.1.ipa`（iOS） | 564 M | **Android 13 / SDK33**（guest） | `Payload/Twoyi.app/rom/system.erofs` 1,074,266,112 B → 解包树 `extract/ios/erofs_out` | 13 guest 的唯一来源 |

- 13 镜像 provenance【已证】：erofs SHA-256 `0685d028a8c316bdb0db4e39477fe308c45c7451f78b8a170c875b76c2947179`；IPA 主二进制是 Mach-O（478,766,736 B），**IPA 内没有任何 Android `.so` / `AndroidManifest.xml`**。→ **资产里没有 Android 13 宿主 loader**；13 的宿主是 iOS 引擎。Android 侧要承接这份 13 guest，宿主/桥接层必须自建。
- 13 入口【已证】：
  - `system/bin/init` → PT_INTERP = `/system/bin/bootstrap/linker64`（1,784,760 B，sha256 `884bfe30…`）
  - `system/bin/toybox`、`app_process64` → `/system/bin/linker64`（38 B 符号链接桩）→ `/apex/com.android.runtime/bin/linker64`（1,784,160 B，`b63e8798…`）
  - 两者是**不同构建**，但都是 **stock AOSP**；两仪对 13 的定制在 framework/HAL（`TwoyiControlService`、`TwoyiDisplayCutout`、`/dev/vbinder`、`/dev/twoyi-display`、gfxstream minor 6），不在 linker。
  - `init.twoyi.rc` 首行注释：`# Independent twoyi userspace. Real guest services; no Android-host broker.`（无宿主 broker，与 0.7.5 的 broker 结构不同）
- 【已证，重要纠错】旧 trace 里的 `library "libc.so" not found` **不是缺失**：`system/lib64/libc.so` 是指向 `/apex/...` 的**绝对符号链接**，内核按宿主根解析才 ENOENT。实体存在（1,024,032 B）。把符号链接相对化后，stock bootstrap linker 执行 `toybox true` **rc=0**。

## 5. 已定稿的架构决策（附依据）

### 5.1 P1 路径层：**进程内 SIGSYS TRAP 优先，USER_NOTIF 降级为补充**

- 依据【已证，设备 3×】：内核 `seccomp_notify_addfd()` 的源 fd 走 `fget()` = `__fget(fd, FMODE_PATH)`，**拒绝 O_PATH fd** → broker 无法注入 linker 首跳需要的 O_PATH fd。将其剥成普通 fd 后符号链接语义丢失（`readlinkat(fd,"")` 失效）。
- guest linker 的首跳是【已证，从 trace 抽取】：`openat(dirfd,"true",O_PATH|O_NOFOLLOW)` → `fstat` → `readlinkat(fd,"") == "toybox"`。这决定了 ADDFD 路线在此处**语义失配**。
- 修复保留：broker 侧注入前 `inject_flags &= ~O_PATH`（普通文件/目录仍可用），但不再作为 linker 路径层主机制。

### 5.2 TRAP 设计约定（已证，设备 3×）

- 只 trap `args[0] == AT_FDCWD` 的 `openat / newfstatat / faccessat / readlinkat`；handler 内部一律用 **dirfd 相对** `openat`（`dirfd != AT_FDCWD`，天然不递归）。
- `seccomp_data.args[0]` 里 `AT_FDCWD` 是**零扩展**的 `0xFFFFFF9C`，比较时必须按 `u32`/`int` 处理，用 `long` 会误判。
- **不能用** `openat2` / `faccessat2`：**更正（2026-12-20 实测）** App 的 zygote seccomp 是**白名单 + SECCOMP_RET_TRAP**（不在白名单的号发 SIGSYS，可被 handler 捕获；不是 ERRNO/ENOSYS）。此前记的“App 上下文 ENOSYS(38)”是测量假象：探针进程装过进程级 SIGSYS handler（sigaction 是进程级，filter 只装在工作线程），未知号被该 handler 默认分支改写为 -ENOSYS。`statx`/`close_range`/`pidfd_open` 在白名单内可用；`execveat` 放行；`openat2`/`faccessat2`/`clone3`/`chroot`/`mount`/`setuid` 等不在白名单 → SIGSYS。
- 路径策略：`/proc`、`/dev`、`/sys` 透传宿主；宿主 root 前缀剥离；其余一律 `guest_root_fd` 相对；拒绝 `..`。
- `readlinkat(AT_FDCWD, "/proc/self/exe")` 需伪造为 guest 侧路径（否则 linker 从 shim 路径推 root 会错）。

### 5.3 exec 语义（已证，设备 3×）

- trap **全部** `execve`（不判断 `args[0]`）；handler：`openat(rootfd, rel, O_RDONLY|O_CLOEXEC)` + `execveat(fd, "", argv, envp, AT_EMPTY_PATH)`。参数布局与 `openat` 不同（`args[0]=path, args[1]=argv, args[2]=envp`）。

### 5.4 终局形态（设计，未验证）

**PT_INTERP loader shim**：每个新进程入口由 loader 自己安装 filter + handler（消除 exec 后 handler 被重置的窗口），`mmap` guest rootfs 里的真实 linker，改写 auxv 后跳转。混合方案：loader 管启动/exec，seccomp TRAP 兜运行期漏网。

## 6. 当前进度与工程状态

### 已完成
- 设备证据：USER_NOTIF ADDFD/EBADF 根因、broker 审计（J1–J21）、O_PATH 符号链接语义、TRAP 保真、App 上下文挂载表、exec 语义（均 3× 通过）。
- linker path/FD 合约 C1–C10（从 trace 抽取，含首跳、dirfd 相对、`readlinkat(fd,"")`、绝对路径探测、`/proc/self/fd` canonicalize）。
- **M1 最小可重定位 13 rootfs**：`path-trap/tools/make_guest13_min.py`（`--flatten` 为 APK asset 形态）；闭包 **23 文件 / 8,726,339 B**（`toybox` 的真实 8 个 NEEDED + 传递依赖 + 两套 linker + `ld.config.txt`），全部符号链接相对化；QEMU `rc=0`。展平版 12 MB。
- **M2a**：shim 映射 guest ELF、构造 auxv/栈、跳入静态 PIE guest → QEMU `GUEST_OK`。
- **M2b**：`--root ROOT EXE_REL` 双镜像 handoff（main + `system/bin/bootstrap/linker64`，`AT_BASE`=linker），QEMU `SHIM_NO_TRAP=1` 下**linker 真的进入了**，打印 `/linkerconfig not found` 后停在 `libcrypto.so not found`（这是路径层未开的**预期**结果，不是失败）。
- **M3 工程链路**：Java 递归提取 assets → `filesDir/guest13-min`；JNI `fork()` → 子进程 `shim_run_root()` **进程内跳转（不 execve，规避 Enforcing 下 app_data_file 执行限制）** → 父进程 `waitpid` + 读报告。链路通。

### 当前卡点（唯一 blocker）

设备上：report 写到 `TRAP_INSTALLED` / `JUMP pc/sp` 后，子进程**被 SIGSEGV 杀死**（`status=0xb`），**0 条 TRAP 记录**，即**第一个被 trap 的 syscall 之前就崩**。当时的 SIGSEGV handler 因装配位置在 seccomp 分支之后而**未生效**，所以没有 pc 数据（已修，未验证）。

**已定位并修复的真实缺陷**：入口 `x0` 必须 = `sp`。linker 第一条指令是 `ldr x10, [x0], #8`（读 `argc`），原 shim 只设了 `sp`，JNI 路径下 `x0` 是残值 → 必崩。修复后**仍然 SIGSEGV**，说明还有第二个原因。

### 已写好的下一步诊断（代码已在仓库，未验证）

- `install_trap()` 一进来先 `sigaction(SIGSEGV)`，再走 seccomp 分支；
- SIGSEGV handler 用**纯 raw `svc` 写**（禁用 `snprintf`/`malloc`）输出 `SEGV pc=0x… addr=0x…`；
- TRAP handler 输出 `TRAP n nr=… path=… -> ret=…`；
- 构建开关 `-DSHIM_NO_TRAP_DEFAULT` 关掉 filter（先只验 handoff）。

→ 重装该 APK 后即可拿到 `SEGV pc`。**这是目前最便宜、信息量最大的一个数据点。**

### 待验证的假设（按可能性排序）

1. **BTI/PAC 进程级强制**：进程由 `app_process64` 启动（AOSP 内核二进制带 `GNU_PROPERTY` BTI/PAC），进程级启用后，`br` 跳到非 `bti` landing pad / PAC 失配会异常。注意：我们查过 stock 13 linker 与我们的 JNI `.so` 都**没有** `GNU_PROPERTY` 节，但进程属性在 exec 时就已确定，不能据此排除。
2. **auxv/栈布局**：`AT_PHDR/AT_PHENT/AT_PHNUM/AT_BASE/AT_RANDOM/AT_EXECFN` 某个值或指针无效。
3. **fork 后继承的进程状态**：TLS、信号栈、malloc 锁、`TPIDR_EL0` 等；对照实验：把 shim 编成独立静态可执行、用 `execve` 跑同一 root（Permissive 下可行），若正常则锁定"继承状态"。
4. 其他。

## 7. 环境（执行者侧）

- 设备：`adb -s 192.168.31.124:5555`；Redmi `marble`，Android 13 / API 33，MIUI V14.0.27.0，kernel `5.10.149-android12-9`，arm64-v8a，**SELinux Permissive**，adb shell 是 root（`u:r:ksu:s0`）；测试 App UID **10450**（`u0_a450`，`untrusted_app`）。
- 测试 App：`com.twoyi.sandboxprobe`（targetSdk 35 / minSdk 29）；报告文件在 `/data/data/com.twoyi.sandboxprobe/files/*.txt`（`shim_report.txt`、`shim_probe_report.txt` 等）。
- 构建：`cd path-trap/android-probe && OUT_APK=xxx.apk ./build.sh`（NDK `28.2.13676358`，build-tools `35.0.1`，SDK 在 `/usr/local/android-sdk`）；`EXTRA_CFLAGS=-D…` 传宏。
- 仓库：`/home/a1/twoyi-selfhost`，HEAD `2f1dd33`。关键路径：
  ```
  docs/2026-12-13-m3-shim-device-handoff.md        ← 当前断点与排查顺序（最新）
  docs/2026-12-13-loader-shim-m2a.md / m2b.md
  docs/2026-12-13-guest13-min-rootfs.md            ← M1 文件清单与生成方式
  docs/2026-12-13-image-provenance-and-13-entry.md ← provenance + 版本矩阵
  docs/2026-12-13-task-c-linker-path-fd-contract.md← C1–C10 合约
  docs/device-evidence/…                            ← 设备证据与审计
  path-trap/loader-shim/loader_shim.c              ← shim（M2b+M3）
  path-trap/loader-shim/guest_ok.c
  path-trap/android-probe/{build.sh,jni/path_trap_jni.c,src/…/MainActivity.java}
  path-trap/android-probe/assets/guest13-flat/     ← 13 最小 rootfs（派生件，gitignored，可由脚本重建）
  path-trap/tools/make_guest13_min.py
  path-trap/guest13-min.manifest
  p0/guest_root.{c,h}                              ← dirfd 相对 rooted open
  ```
- Debian：`ssh debian`（192.168.31.12）**当前不可达**（`No route to host`）。上面有 ~6.9 G 资产（原始 APK/IPA、erofs、解包树、Ghidra 工程、QEMU user、aarch64 gcc）。**不要假设它能用**；需要时我会尝试恢复并告知。

## 8. 关键实现细节（供你审代码）

`loader_shim.c` 的当前逻辑：

1. `elf_load(path)`：ELF64/AArch64；ET_DYN 用 `mmap(NULL, span, PROT_NONE, ANON)` 预留 + `bias = reserve - min_v`，逐 `PT_LOAD` `MAP_FIXED` 映射并按需补 BSS；ET_EXEC 用固定地址；返回 `bias/entry/phdr/phnum/phentsize`。
2. `build_stack()`：自建 1 MB 匿名栈，从高地址向下压 `argv`/`envp` 字符串、`AT_RANDOM`（16 B）、auxv 数组（`AT_PHDR/PHNUM/PHENT/ENTRY/BASE/FLAGS/PAGESZ/CLKTCK/HWCAP/HWCAP2/UID/EUID/GID/EGID/SECURE/RANDOM/EXECFN/PLATFORM/SYSINFO_EHDR/NULL`），再压 `envp[]`、`argv[]`，最后 `sp` 指向 `argc`（16 字节对齐）。
3. `shim_run_root(root, exe_rel, …)`：`realpath(root)`；开 `guest_root_fd`(O_PATH|O_DIRECTORY) 与 `host_root_fd`("/")；`elf_load` main + linker；`install_trap()`；`jump_to(sp, linker.entry)`。
4. `jump_to(sp, entry)`：`mov x0, sp; mov sp, sp; br entry`（**`x0=sp` 是刚修的关键点**）。
5. seccomp filter：arch 校验 → 4 类 syscall 各判断 `args[0]==AT_FDCWD` → `SECCOMP_RET_TRAP`，其余 `ALLOW`；`PR_SET_NO_NEW_PRIVS` + `PR_SET_SECCOMP`。

JNI 侧：`nativeRunShim(root, report)`：`fork()`；子进程 `setenv("SHIM_REPORT", report)` + `shim_run_root(root,"system/bin/true")`（不返回，返回则 `_exit(2)`）；父进程 `waitpid` + 读报告 + 拼 `SUMMARY PASS/FAIL`。

已知 QEMU 对照事实：同一 shim 在 QEMU `SHIM_NO_TRAP=1` 下能进入 linker（打印 `/linkerconfig` 警告与 `libcrypto.so not found`）。**QEMU user 无法验证 guest seccomp**（filter 在宿主内核按宿主 arch 判定），TRAP 只能在真机验。

## 9. 我需要你（lead）现在做什么

请按以下顺序输出，**具体到可执行**：

1. **判断**：基于以上证据，最先该做的 1–3 件事是什么（如果不同意"先拿 SEGV pc"，说明理由和你想要的替代实验）。
2. **诊断计划**：给出对 SIGSEGV 的**排序假设 + 每个假设的判别实验**（每个实验应 ≤30 分钟，且明确"什么结果支持/否定该假设"）。请特别说明：
   - bionic 13 `__dl___linker_init` 的**启动不变量清单**（`x0/sp/auxv/TLS/AT_*/BTI/PAC`），我们哪里可能违约；
   - 若 pc 落在 linker 入口附近 vs 更深处，分别意味着什么；
   - `br` 与 `blr` 在 BTI 语境下的差异，以及如何用 `readelf`/`objdump` 在我们环境里确认（注意：本地 x86 objdump 不能反汇编 aarch64，可用 `readelf` 或要求我在 Debian/NDK 侧用 `llvm-objdump`）。
3. **代码**：需要改哪几行，给出**完整替换函数或最小 diff**（不要伪代码）。若需要新实验程序，给出完整单文件源码。
4. **验证与判据**：每个实验的成功/失败判据，以及失败后的分叉。
5. **风险**：你认为这个路线还有哪些**结构性风险**是我们没列出的（例如 Enforcing 下的 W^X/execmem、ART 预编译镜像、HAL/显示桥、`/dev/vbinder` 契约缺失、iOS 1.5.1 宿主契约需逆向）。

**输出纪律**：
- 用"已证 / 推断 / 未验证"标注你自己的每条断言；
- 不要建议违反 §2 的路线；
- 不要假设 Debian 可用、不要假设我可以 root 或改系统；
- 需要我回报数据时，给出**精确命令**和你要看的**字段**；
- 若某个结论取决于 Android/内核版本差异，明说版本前提。

## 10. 如果你认为"这个项目应该换更本质的路线"

你可以挑战上面的架构决策（§5），但必须：给出替代路线、说明它如何满足 §2 的硬约束、并指出我们现有证据中哪一条会被推翻。**不要在没有新证据的情况下推翻已 3× 验证的设备结论。**

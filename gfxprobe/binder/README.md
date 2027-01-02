# Android 13 客体 Binder / HIDL 传输

系统桌面和 `SystemBoot` 默认使用 `libcontainer_binder.so`。库只进入客体，宿主
APK 不链接它。自研 Registry 在自己的工作线程中启动一个 broker，分别服务
`binder`、`hwbinder`、`vndbinder` 三个上下文。目录 `/dev/container-binder`
位于容器私有根下。这里没有使用手机内核 Binder 代办客体事务。

## 来源与边界

[Wayondroid / tawcroot](https://github.com/yoro1836/wayondroid/tree/99f64b19a62500f03ee3b82175fe06ebcf54299c/tawcroot)
的 MIT 用户态 Binder 提供 BC/BR 事务、引用、死亡通知、FD 和共享内存等核心实现。
`build.py` 固定提交和五个文件的 SHA-256，只取客户端、broker、两个头文件和许可。
不取其镜像、启动器、根目录实现或图形栈。生成文件在 `out/binder/generated/`，
打包保留 `system/etc/licenses/LICENSE.container-binder`。本项目负责 ABI 适配、
启动与回退、身份映射、打包和回归。上游没有实现内核优先级继承、冻结、oneway
滥发检测和异步空间记账。共享宿主 Linux UID，不提供独立的内核隔离。

系统包由 [vndk.py](vndk.py) 取固定的 AOSP VNDK 33 arm64 运行库，按 SHA-256 核验。
系统和 VNDK 的 `libhidlbase.so`、VNDK 的 `libbinder.so` 均走公开实现。只在输出副本中
原位修改驱动导入，保留 Android 打包重定位的符号索引，`guest.c` 提供短名适配。
系统 `libbinder.so` 由 [build_platform.py](build_platform.py) 单独编译 AOSP 13 平台源码，保留权限、Parcel 和稳定性语义，直接调用驱动适配。
普通 Binder 依据
`SO_PEERCRED` 和启动器 PID/启动时间表解析已登记的客体 UID；未登记者保留
Linux UID。HIDL 保留经校验的同应用 Linux UID，发布还须匹配启动器指定的 PID。
系统 ZIP 已移除镜像 hwservicemanager。[自研目录](../../docs/2026-12-31-m5-hwregistry.md)
在默认传输下检查握手和上下文注册结果后才发布 ready。`AC_BINDER_DIR` 只对本机
测试有效。显式 `nativeBinder=false` 从 APK 已附带的非系统演示包恢复四个旧库到当次客体目录，
通过 `RTLD_NEXT` 使用原入口。新模式失败不静默回退。
[真机检查和 ABI 边界](../../docs/2026-12-31-m5-platform-binder.md)。

## 受限 renderer 复制（2027-01-01）

[原因与真机回归](../../docs/2027-01-01-m5-renderer-binder-copy.md)：renderer启动后的
syscall限制会使process_vm返回ENOSYS，旧适配将其误报EFAULT并触发libbinder中止。
compat.h在ENOSYS/EPERM后按线程/方向使用本次调用私有的非阻塞pipe，write/read
仍由内核检查两端地址；真实坏地址、跨保护页和只读目的地仍失败，不修改信号或seccomp。
每次关闭两端，不缓存FD。75秒真机实际命中ENOSYS回退，本地JS/中文、HTTPS及
既有检查通过，无Binder中止。test.py在正常、ENOSYS、EPERM三种条件下分别
运行原有完整三进程事务，并先跑复制/故障夹具；ASan/UBSan保留。

## FDA 生命周期修复（2027-01-01）

[窗口耗尽修复与真机结果](../../docs/2027-01-01-m5-binder-fda-lifetime.md)：HIDL
PTR+FDA 的借用 FD 随 BC_FREE_BUFFER 自动关闭，消费者 clone 和普通 Binder FD
继续由各自所有者持有。fda_lifetime.h 按实际收到的 FD 记账，处理部分消费及多线程
复用事务地址；broker 在 FDA 释放后确保空闲读返回。该改动使用私有 fixup 的 pad
传递 buffer-offset+1，broker 和客户端必须同步更新，两份系统/厂商库不得混版。
32槽/64MiB 窗口限制不变，完整 Fossify HWUI、弹窗、Settings、SQLite计算、返回及
18个客体进程回收已通过。本机测试不再手动关闭借用 FDA 来掩盖泄漏，改为验证
96次自动关闭、独立 clone 保留、普通 FD 保留，以及无待处理工作的 free+read。

## 普通调用直接等待回复（2027-01-01）

[启动分段与真机结果](../../docs/2027-01-01-m5-browser-desktop-stability.md#binder-等待分段与直接接收)：
无陷阱上下文的普通ABI调用直接阻塞recvmsg，收到BW_DONE前遇EINTR重试，
每次往返不再先ppoll。提供ucontext时保留原signalfd/BW_CANCEL路径；
FD/fixup、FDA关闭、身份认证和回复校验不变。两上下文各通过普通复制、
ENOSYS/EPERM复制回退、禁止ppoll四种完整事务，以及无SA_RESTART信号中断；
ASan/UBSan同样通过。旧库在禁止ppoll时失败，新库通过。普通桌面浏览器
完整联测通过，尚未证明明显冷启动提速。诊断计时未入生产库。

## 在 gfxprobe 目录构建

```sh
python3 binder/build.py all
python3 binder/vndk.py
python3 tests/fetch_vndk.py
python3 binder/build_platform.py
python3 binder/test.py
python3 binder/test.py --hidl
python3 binder/build.py host --sanitize
python3 binder/test.py --sanitize
python3 binder/test.py --sanitize --hidl
```

缺省从本地参考目录或固定 GitHub raw URL 取输入，也可传 `--source /path/to/tawcroot`。
平台 Binder 的链接输入固定来自公开 SDK/QPR3 运行库，无需两仪样本 root；
旧版可选 root 参数已弃用且会被忽略。
缓存：`~/.cache/android-container/binder/<commit>/`。本机需要 Linux Binder UAPI
头文件，无需驱动；Android 使用 NDK 28.2、arm64 API 33。ASan/UBSan 排除
alignment 检查。三进程测试使用真实的 `BINDER_WRITE_READ` 命令，分别检查
两域发送 UID、同步返回、双向 FD、远端对象、PTR/FDA、oneway、死亡和 EFAULT。
服务注册、权限和实际显示由[真机回归](../../docs/2026-12-30-m5-public-binder.md)检查。

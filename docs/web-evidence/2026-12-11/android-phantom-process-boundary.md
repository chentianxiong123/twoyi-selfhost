# Android 12/13 phantom 子进程回收：驻留快返回的系统边界

核对日期：2026-12-11。只核 AOSP Android 12/13 frameworks/base 源码；用途是判断 App 派生 guest 子进程能否长期驻留。没有在目标设备测量。

## 一手来源

| 来源 | 源码结论 |
|---|---|
| [Android 12 PhantomProcessList.java](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android12-release/services/core/java/com/android/server/am/PhantomProcessList.java) | trimPhantomProcessesIfNecessary 在 phantom 总列表超过 MAX_PHANTOM_PROCESSES 时按父 App 的 getCurAdj 排序，再杀掉超额项。 |
| [Android 13 PhantomProcessList.java](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android13-release/services/core/java/com/android/server/am/PhantomProcessList.java) | 保留上述超额裁剪路径；执行前额外检查系统已 ready 及 SETTINGS_ENABLE_MONITOR_PHANTOM_PROCS feature flag。 |
| [Android 13 ActivityManagerConstants.java](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android13-release/services/core/java/com/android/server/am/ActivityManagerConstants.java) | DEFAULT_MAX_PHANTOM_PROCESSES = 32；当前值由 Activity Manager 的 DeviceConfig 参数更新。 |
| [Google Issue 205156966](https://issuetracker.google.com/issues/205156966) | 补充记录实际应用受全局 phantom 数上限影响的案例；它是问题报告，不替代上游源码。 |

## 代码所能证明的事实

- 【已证，AOSP Android 12/13 静态源码】裁剪检查的是系统进程管理器持有的 mPhantomProcesses 列表总数；超过上限时，按关联父 App 的当前 OOM adjustment 排序并杀掉超额 phantom 进程。Android 13 还以 feature flag 控制这段监测/裁剪是否运行。
- 【已证，AOSP Android 13 静态源码】默认 MAX_PHANTOM_PROCESSES 为 32，且通过 Activity Manager 的 DeviceConfig 参数更新；这是系统级参数，不是本 App 可以依赖的 per-app 配额 API。
- 【已证，源码范围】裁剪函数没有“父进程是 foreground service 就排除”的豁免分支。父进程的 OOM 排序会影响先后，但不能据此承诺 guest 子进程免于上限裁剪。

## 对两仪与自研路径的意义

- 【已证，固定旧 App 源码】旧版 Surface 销毁只移除窗口，切换到宿主 HOME 不发送 guest shutdown；同一 Rust 进程再次创建 Surface 会重绑窗口而不重新 spawn guest init。这是一个真实的驻留态热返回机制。
- 【推断】这个快路径的前提是宿主与 guest 进程仍存活。Android 12/13 的 phantom 子进程裁剪、常规后台进程回收以及目标设备的 ActivityManager 配置都会影响命中率；旧壳源码与当前 AOSP 源码均不能给出命中率/保活时长。
- 【已证，0.7.5 DEX 静态反编译】RomManager.bootTwoyi() 函数体会先调用 killOrphanProcess；该函数在当前 App UID 下按 rootfs/loader 范围查找并校验 stale guest PID 后清理。它是启动准备时的残留进程清理候选，不是保活措施；具体调用点和与 phantom 修复更新说明的因果尚未闭环，详见 twoyi075-startup-speed-evidence.md。
- 【未验证】0.7.5 在各 Android 版本/厂商上的 guest 子进程数、后台存活时长、触发裁剪条件，以及 stale guest cleanup 对 phantom 进程问题的实际效果；本项目没有目标设备日志。
- 【设计候选，不是保证】产品可保留“guest 仍驻留时快速恢复”的机会型路径，同时必须有 host/guest 已被回收后的完整冷启动路径。前台服务不按 phantom cap 视为豁免；其持续运行的产品策略与当前发行要求仍需单独核实。

## 可复现核验步骤（恢复设备后）

1. 记录宿主 App PID、runner PID、guest init/system_server PID 与父子关系，并定时采样到宿主 HOME、屏灭和前后台切换后。
2. 在不调高全局 phantom 上限的默认环境下，分别测短时离开、长时离开、受控内存压力以及 guest CPU 活跃/空闲场景；记录被系统杀死的 PID 与退出原因。
3. 冷启和热返分别记录宿主单调时钟到 Surface 首帧、guest 默认 display、Launcher 可交互、Agent 完成一次操作的耗时；不得仅以自定义 BOOT_COMPLETED 消息判“可用”。
4. 若评估前台服务，单独核对对应 Android 版本的前台服务 API/发行合规和实际 OOM 行为；不要用 ADB 修改全局配置替代产品测试。

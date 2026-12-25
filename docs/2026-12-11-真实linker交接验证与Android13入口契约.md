# 真实 linker 交接验证与 Android13 入口契约

> 2026-12-11。本轮解决“runner 是否需要自己实现通用重定位和 TLS”这一项具体未知。没有 Debian、Android 13 实物运行或目标手机结果。

## 结论和纠正

【已证，本机】自有 mapper 可以把控制权交给真实 ARM64 Linux glibc linker，随后由后者加载 libc、执行 constructor、建立线程独立 TLS 并创建/回收 pthread。runner 不做预先重定位、不构造 toy TCB 时测试通过。

【已证，AOSP13 源码】Bionic linker 同样自行初始化早期 TLS、自身重定位、依赖与最终静态 TLS。因此，自研 runner 的默认职责是映射、启动栈/auxv、入口交接，以及建立 guest 所需的运行环境；不用把全部动态链接逻辑重新写进 runner。

【已纠正】早前真实 linker 被 runner 的 relocation 1025 检查拒绝，是把手写 fixture 的受控 ABI 当成了真实 linker 的启动流程。拒绝并不证明真实 linker 不会处理该 relocation，更不证明 runner 必须扩展符号解析器。手写 fixture 仍保留，但仅在 `P0_FIXTURE_ABI=1` 下运行。

## 实验和可复现证据

原型目录：`/home/a1/twoyi-selfhost/p0`。

    make clean
    make
    make check

| 实验 | 观察 | 等级与适用范围 |
|---|---|---|
| 7 项手工 fixture | 静态/解释器入口、受控 RELA/RELR、toy TLS、rootfd 打开均符合预期 | 已证，host/qemu，ABI fixture |
| 真实 glibc linker + RELA guest | exit 42 | 已证，Linux AArch64/glibc |
| 真实 glibc linker + RELR guest | exit 42 | 已证，Linux AArch64/glibc |
| 真实 linker + DT_NEEDED libc 的普通 PIE | constructor、malloc/free、pthread_create/join、线程初始化 TLS 和 errno 独立；exit 0 | 已证，Linux AArch64/glibc |
| 真实 Android13 Bionic | 未运行 | 未验证 |
| Android App SELinux/target SDK/exec 入口 | 未运行 | 未验证 |
| guest 路径/身份/exec、Binder、图形、framework、速度 | 本组实验不覆盖 | 未验证 |

`p1_real` 的库用 host fixture RUNPATH `/usr/aarch64-linux-gnu/lib` 寻找；不能把找到 libc 写成 guest rootfs 路径层已完成。线程测试也没有检验宿主/guest 两套 libc 交叉调用。

日志：`web-evidence/2026-12-11/p1-real-interpreter-check.log`。结果与四个源码文件哈希：`p1-real-interpreter-result.json`。固定公开源码 URL/tag/hash：`runner-linker-responsibility-sources.json`。

## Android13 源码对应点

固定 tag：`android-13.0.0_r1`，本机文件均在 `web-evidence/2026-12-11/`。

- 【已证，静态】`aosp13-bionic-linker_main.cpp:698–737`：`__linker_init` 收初始栈，early TLS → 读取 AT_BASE → 自身 prelink/link → post relocation。
- 【已证，静态】同文件 `:464–503`：主程序静态 TLS、DT_NEEDED 依赖、最终 TLS 与主线程初始化由 linker 完成。
- 【已证，静态】`aosp13-bionic-libc_init_main_thread.cpp`：`__libc_init_main_thread_early` 设置 TCB/DTV 和 TP；final 阶段迁移为完整 TLS。早期代码刻意不依赖普通 stack protector/尚未重定位的全局。
- 【已证，既有实物静态摘录】`loader-evidence/linker13-init.dis` 的 b3078/b32e8/b3310 分别是 early TLS/prelink/link；`linker13-post-relocation.dis` 的 b41c8/b43cc/b43d0 是 setup/finalize TLS/main-thread final。这只核对所选函数，不代表整个 Twoyi13 与 AOSP 字节一致。

## 两个可选 guest 入口

| 模式 | 源码行为 | 自研所需 | 当前状态 |
|---|---|---|---|
| 映射主 ELF + PT_INTERP | AT_BASE 为解释器基址，AT_ENTRY 为主程序入口，走 get_executable_info | 两份映射、主程序 auxv、guest /proc/self/exe/路径一致性 | glibc 交接已证；Bionic 未验证 |
| 只映射 guest linker，以直接执行模式接收目标 | AT_BASE=0，AT_PHDR/PHNUM/ENTRY 描述 linker；argv 带绝对 guest 目标，走 load_executable | 完整 argv、正确 linker auxv、早期路径层；主程序映射由 linker 完成 | AOSP13 源码已证；本项目未运行 |

【已证，AOSP13 静态】`:780` 起根据 `AT_ENTRY == &_start` 判定直接模式，并处理 `linker64 PROGRAM ARGS...`；`:281` 起 `load_executable` 要求绝对路径并用 ElfReader 加载。

【推断】直接 guest-linker 模式可降低自有 mapper 的职责，也能避开正常模式读取 `/proc/self/exe` 来识别主程序的这一个分支；但它仍要初始化 properties、访问配置/库路径，不能消除整个 proc/path/exec 需求。必须先用实际 guest linker 验证。这里说的是映射并运行 guest linker，自身不等于 Termux 的宿主 system-linker 启动技巧。

## 下一个真正的门槛

【已证，AOSP13 静态】正常解释器模式 `get_executable_info():204–239` 读取 `/proc/self/exe` 的 stat/readlink；first-stage init 则读 `/init`。`linker_main` 在加载主程序依赖前还初始化系统 properties，并按程序路径建立动态库 namespace。仅提供 AT_EXECFN 不会替换这些访问。

【推断】自有运行层必须在进入 guest linker 之前建立早期路径视图，至少让主文件身份、绝对/相对软链、库/APEX/config/properties 路径彼此一致。rootfd + 去掉开头斜线只控制首个文件打开，不会接管后续 raw syscalls。

【推断】固定 guest 的窄适配（linker/libc 的已知入口）与仅作用于自有 guest 进程的 syscall trap 是可比较候选。其余计算指令可继续原生执行；前者必须证明 raw syscall 覆盖面，后者必须证明 Android 继承 seccomp、SIGSYS/信号重入、exec/clone 和内部 FD 语义。不能把抽象“兼容层”三个字当实现已经确定。

【未验证】在不编译 AOSP 的约束下，现有 Twoyi13 可作为实验资产；最终可独立发行的 guest 组成和替换集合仍未闭合。没有理由要求复刻全部 Twoyi 私有 ABI，但每个替换能力都需真实 guest 验收。

## 工程决策

【推断】停止扩展 toy relocation/TLS 功能。下一轮围绕真实 guest linker 的早期路径和 exec-state 连续性，随后才进入用户态 Binder 和 display。现有 10 项 Linux 检查作为回归；不为扩大测试数量而添加不改变判断的 fixture。

【未验证】不能据此宣称 P1/P2 Android 验收通过，更不能报告一秒冷启动。速度仍需分别测镜像准备、runner、framework 冷启、驻留 Surface 返回。

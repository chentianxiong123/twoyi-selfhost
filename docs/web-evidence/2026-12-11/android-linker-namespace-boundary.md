# Android linker namespace 与 guest linker 边界

核对日期：2026-12-11

## 【已证】它是动态链接器内部概念，不是 Linux namespace

AOSP 的 linker namespace 文档描述的是每个动态链接器 namespace 的 search paths、permitted paths、isolated/visible 属性和 namespace links。它控制共享库解析和符号可见性，不创建 mount、PID、网络或用户命名空间，也不改变进程的 Linux 身份。

来源：

- <https://source.android.com/docs/core/architecture/vndk/linker-namespace>
- <https://android.googlesource.com/platform/bionic/+/refs/heads/main/linker/ld.config.format.md>

## 【已证，AOSP】Android App 的 classloader namespace 由系统建立

AOSP Android 13 的 libnativeloader 文档说明，APK 加载时 ART 为其 classloader 创建 linker namespace；普通未捆绑 APK 通常只能访问 APK 自己的 JNI 库以及 platform public.libraries.txt 列出的公共库。APEX 还拥有自己的 linker namespace。

来源：<https://android.googlesource.com/platform/art/+/refs/tags/android-13.0.0_r78/libnativeloader/>

## 【推断】对加载另一套 Android 13 用户态的影响

把 guest ELF 路径交给宿主 /system/bin/linker64 时，首先得到的是宿主 linker 的 namespace 和宿主 Bionic 依赖解析。它不会自动切换到 guest 的 /system/lib64、/apex 或 guest linker 配置；若 guest 的 DT_NEEDED、符号版本、APEX 路径和宿主配置不一致，就会在 linker 阶段失败或错误混链。

因此，Termux system-linker exec 可作为“能否越过 direct-exec W^X”的实验，但不能代替自有 loader。自有 loader 仍须明确：

- 主 ELF 和 PT_INTERP 是由谁解析；
- guest linker 的映射和入口栈如何建立；
- guest DT_NEEDED 如何只在 guest 路径视图解析；
- guest linker/libc 的 TLS、auxv、/proc/self/exe 和后续 exec 如何维持；
- 哪些宿主库可以显式桥接，哪些绝不能让宿主 namespace 隐式混入。

## 【已证/未验证边界】

AOSP 文档证明了宿主 linker namespace 的配置和限制；它没有证明本项目目标设备的具体 /linkerconfig 内容，也没有证明两仪 0.7.5 loader 如何完整替代或扩展宿主 namespace。现有 loader bridge 的 AT_FLAGS=8 和 guest 13 入口初核只能作为静态线索，不能升级成兼容性结论。

## 对实验设计的要求

P0 必须把以下两种实验分开：

1. 宿主 linker 实验：宿主 Bionic ELF，经 /system/bin/linker64 启动；记录实际 namespace、DT_NEEDED 和失败原因。
2. guest loader 实验：自有 mapper 打开 guest linker/ELF，禁止依赖宿主 linker 自动搜索 guest 绝对路径；单独记录 guest TLS/auxv 和库解析结果。

只有第二个实验通过，才有资格继续 Android 13 init；不能用第一个实验的成功证明 guest linker 已承接。

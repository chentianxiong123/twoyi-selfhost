# 两仪

本仓库原为 **HomeSense**（本地优先的智能家居 Agent 系统，2026-04 开发，216 文件 / 9 提交）。

原代码已完整归档至 `archive/v0-2026-04` 分支，随时可 `git checkout` 查看，一条提交不丢。

## 现在这里放什么

**两仪**：在 Android 上不 root、不改系统分区，运行标准 Linux 用户态程序。

技术路线：musl Alpine rootfs + `loader_shim`（ELF 解释器劫持 + 路径重定向 + seccomp SIGSYS handler）。

## 为什么换内容

HomeSense 的后续开发已迁移至 HomeSense-Studio（v7 主线），本仓库不再承载该项目的开发。
本仓库位置改用于两仪项目。

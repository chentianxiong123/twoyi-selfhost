## 背景

先说声谢谢——`janux` 用 `seccomp-bpf + SIGSYS + PC 区间豁免` 把用户态 exec 做到 ~1.4 MB APK，`gcc -O2` 只慢 1%，是这条路上最干净的实现之一。

读 `janux/src/jx_dispatch_fs.c` 时看到这段：

```c
/* Android untrusted_app SELinux denies hard links (linkat -> EACCES/EPERM); fall back to copy. */
static long host_linkat_or_copy(const char *src, const char *dst, long flags) {
    long r = sc5(__NR_linkat, AT_FDCWD, (long)src, AT_FDCWD, (long)dst, flags);
    if (r == 0 || (r != -EACCES && r != -EPERM)) return r;
    ...
```

## 观察到的情况

Oronix 的发行版层走 Nix，`/nix/store` 以软链接引用为主，**天然避开了 `app_data_file` 禁硬链接这个坑——这是绕开，不是解决**。而 `host_linkat_or_copy` 还在，说明仍有 `linkat` 落到宿主。

## 问题：语言级包管理器不可选

Nix 可以由发行版决定，但**项目自带的包管理器不能**：

| 包管理器 | 硬链接是否核心机制 |
| --- | --- |
| **pnpm** | ✅ content-addressable store，硬链接进 `node_modules` |
| **bun** | ✅ 默认 hardlink 全局缓存 |
| npm / yarn | ❌ 复制为主 |
| pip / cargo | ❌ 复制为主 |

一次 `pnpm install` 在中等项目上会产生**数万次 `linkat`**（`node_modules` 通常 2–5 万文件）。落到 `host_linkat_or_copy` 就是同样次数的 4 KiB 循环拷贝。

## 三个具体问题

**1. copy 兜底的代价，你们接受吗？**

- 体积 ×N：pnpm 的设计前提是「同一份内容挂很多路径」，copy 把这个前提打破了
- `st_nlink` 恒为 1：任何检查链接数的逻辑都会看到假象
- 硬链接语义丢失：改一处不再全部可见

**2. 有没有考虑过「不落地」的方案？**

`jx_overlay.c` 已经有 96 KB 的路径映射能力。理论上可以在路径层做「虚拟 link」——记录 `src → dst` 关系，访问 `dst` 时重定向到 `src`，而不是在 `host_linkat_or_copy` 里做物理 I/O。这样：

- 不占额外空间
- `st_nlink` 可以由 `fstat` 合成（`jx_dispatch_fs.c` 已经在合成 stat）
- 代价是路径解析多一层查表

我在另一个同类方案里试过 proot 的 `link2symlink`（`.l2s.<name><pid>.<count>` + 计数），结果是**半成品**：软链接建了，最终 syscall 仍被 SELinux 拒，留下悬空链接。所以我认为「文件名藏计数」这条不可靠，但「路径层虚拟化」可能是另一条路。

**3. 或者明确声明边界？**

如果 pnpm / bun 不在支持范围内，写进 `security-and-limitations.md` 会省掉很多用户的困惑——现在文档只说「不支持跨层硬链接与设备节点」，没提语言包管理器。

## 我这边的情况

我在做一个同类的 seccomp 方案（不是 proot、不是 Nix），也被同一个点卡住：Nix 那条路能绕，但用户项目的 lockfile 是 `pnpm-lock.yaml` 或 `bun.lockb`，没法要求他换包管理器。

所以很想知道 Oronix 在这块的取舍：**是接受 copy，还是打算在 overlay 层解决，还是明确不支持？**


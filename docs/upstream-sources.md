# 上游源码（不在本仓库）

GLES codec 构建使用完整外部 gfxstream `/mnt/shared/gfxstream/`，固定 `f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5`；外部 Mesa guest IOStream 头 `/mnt/shared/mesa-iostream/include/` 固定文件 SHA；真实 protobuf v21.12 在 `~/.cache/android-container/codec/`。源码包 SHA、构建方法及边界见 [codec README](../gfxprobe/codec/README.md)，实际结果见[构建与往返记录](android-container/2026-12-29-gles-codec.md)。上游及生成代码、二进制均不入库。

2026-12-29 路径更新：下文历史路径 `/mnt/shared/ref-project/twoyi/source-evidence/` 在当前环境已迁到 `/mnt/shared/ref-project/virtualization/twoyi/source-evidence/`。Oronix 在 `/mnt/shared/ref-project/oronix/`；本轮 gfxstream/libhybris 选段在 `/home/a1/android-container-reference/graphics/`。版本、阅读结论与待办见 [HWUI 参考记录](android-container/2026-12-29-hwui-reference.md)。

按用户要求，**上游项目源码不纳入本仓库**。包括两类，均在仓库外：

```
/mnt/shared/ref-project/twoyi/
├── source-evidence/     # 整树/稀疏 checkout（twoyi、wayondroid、chroot-ng、waydroid、haven 等）
└── docs-excerpts/       # 文档里保存的单文件源码摘录（AOSP13、反编译类、elfloader/cosmic/bifrost/idroid 等）
```

仓库内只保留：

- 本说明（指针 + 固定版本信息）
- `docs/upstream-provenance/*.git-provenance.txt`：两个完整 checkout 的 remote / HEAD / 逐文件 sha256
- 我们自己的分析文档、截图、JSON 元数据与探针/工具源码

## 目录与来源

| 目录（外部） | 上游 | 固定点 |
|---|---|---|
| `twoyi-upstream-dd052a07a812/` | https://github.com/twoyi/twoyi.git | commit `dd052a07a812e742ec7583da393466ccc066a8b1`（84 文件，blob:none 稀疏检出） |
| `wayondroid-99f64b19/` | https://github.com/yoro1836/wayondroid.git | commit `99f64b19a62500f03ee3b82175fe06ebcf54299c`（540 文件） |
| `twoyi-dd052a07a812/` | twoyi 精选原文 | 见目录内 `pinned-commit.json` / `review-manifest.json` |
| `fake-chroot-ng-869c42b7/` | chroot-ng 1.6.0 | 见 `selected-source-index.json` |
| `haven-1eebeb74/` | Haven 相关选段 | 见 `selected-source-index.json` |
| `waydroid-device-2234f4b7/`、`waydroid-hardware-a575cfcc/`、`waydroid-vendor-4dced17d/` | Waydroid device/hardware/vendor | 见各自 `commit.json` / `tree.json` |

## 文档里的旧路径怎么读

旧文档中的相对路径现在映射为：

| 旧路径 | 现位置 |
|---|---|
| `source-evidence/<dir>/...` | `/mnt/shared/ref-project/twoyi/source-evidence/<dir>/...` |
| `web-evidence/2026-12-11/<上游文件>` | `/mnt/shared/ref-project/twoyi/docs-excerpts/web-evidence/2026-12-11/<上游文件>` |
| `a0-evidence/*.java` | `/mnt/shared/ref-project/twoyi/docs-excerpts/a0-evidence/*.java` |
| `loader-evidence/graphics-control/TwoyiControlService13.java` | `/mnt/shared/ref-project/twoyi/docs-excerpts/loader-evidence/graphics-control/TwoyiControlService13.java` |

已移出的单文件摘录共 **101 个**、约 3.8 MB，前缀类别：
`aosp13-*`、`art-*`、`baseline-*`、`bifrost-*`、`cosmic-*`、`elfloader-*`、`idroid-*`、
`waydroid-ota-images.py`、`gfxstream-*`、`a0-evidence/**/*.java`、`TwoyiControlService13.java`。
其余 `web-evidence` 下的 JSON/MD 是我们的抽取与审查记录（可能含引用片段），留在仓库。

## 需要重新获取时

```sh
# twoyi 上游（GitHub 直连常断，走 gh-proxy）
git clone --filter=blob:none --no-checkout https://gh-proxy.com/https://github.com/twoyi/twoyi.git
cd twoyi
git sparse-checkout init --cone
# 按 review-manifest / 需要补的路径设置后 checkout
git checkout dd052a07a812e742ec7583da393466ccc066a8b1

# wayondroid
git clone --filter=blob:none https://gh-proxy.com/https://github.com/yoro1836/wayondroid.git
git checkout 99f64b19a62500f03ee3b82175fe06ebcf54299c
```

## 为什么不入库

- 体积与许可边界：第三方整树不是本项目产物，没必要随仓库分发。
- 可复现性由“remote + commit + 逐文件 sha256”保证（见 provenance），不依赖 vendoring。
- 本项目文档与证据（分析、截图、探针、APK、报告）仍全部在 `docs/` 内。

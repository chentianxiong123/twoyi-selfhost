# Android 13 ART / Zygote 运行文件清单（2026-12-13，并行任务）

## 0. 范围与纪律

- 对象：`ssh debian:~/twoyi-work/extract/ios/erofs_out/`（即 `twoyi_1.5.1.ipa` 的 `rom/system.erofs` 解包树，Android 13 / SDK33）。
- 只读遍历；不改原镜像、不启动 guest、不动手机、不引入其他 ROM、不编译 AOSP。
- 复用已有清点：`docs/a0-tools/inventory_guest13.py` + `docs/web-evidence/2026-12-11/twoyi13-image-inventory.json`（169 ART 文件/242M，15 个文件与原 erofs 一致）。本任务新增独立脚本，不改主线生成器、shim 或 loader。
- 脚本：`path-trap/tools/make_guest13_art.py`；产出清单：`path-trap/guest13-art-manifest.tsv`（417 行，SHA-256 `75722f50…3ae89`）。

## 1. 如何确定「loaded vs inferred」

| 判定 | 依据 |
|---|---|
| `loaded` | 有显式引用证据：zygote 条目的 `DT_INTERP`、`DT_NEEDED` 递归闭包（`app_process64` + `dalvikvm64` 出发）、`classpath.pb` 内嵌路径、`ld.config.txt`（存在即显式）、或符号链接实体存在且被引用 |
| `inferred` | 文件在树中存在且角色合理，但本次运行内无显式引用证据。包括：boot image 组（根因见 §3）、`libart.so` 的 `dlopen` 闭包（触发方式为 AOSP 源码事实，未重验）、apex javalib 猜测项、全部非 boot 的 `.oat/.odex/...`（无配置引用） |
| `missing` | 字面路径不存在：`/system/etc/ld.config.arm64.txt`、`/system/framework/boot.art`、`/system/framework/boot-framework.art` |

清单列格式：`guest_path	size	sha256	role	status`。同一路径多角色时优先 `loaded`。

## 2. 汇总计数

- 总行数 **417**；`loaded` **221**、`inferred` **193**、`missing` **3**；总字节 387,347,822（含 symlink 目标重复计数；唯一 sha 字节约 383.9M）。
- Zygote 入口：`system/bin/app_process64` → `system/bin/linker64`（→ APEX runtime linker）；`apex/com.android.art/bin/dalvikvm64`。`app_process64` 的 `DT_NEEDED` 首项即 `libandroid_runtime.so`；两个入口共导出 **203** 个 `dep:` 行的动态闭包（205 个不重复库文件被独立核对过，无未解析 NEEDED）。
- `libandroid_runtime.so`（2,241,096 B，`04ada015…`）位于 `/system/lib64/`；它的 `DT_NEEDED` 不含 `libart.so`（经 `dlopen`，AOSP 源码事实），故 `libart.so` + 其 6 项闭包标为 `inferred`（真实库存在，触发未重验）。
- Classpath JAR（`loaded`，9）：`framework`、`framework-graphics`、`ext`、`telephony-common`、`voip-common`、`ims-common`、`com.android.location.provider`、`services`（位于 `/system/framework/`），以及 `/apex/com.android.i18n/javalib/core-icu4j.jar`。
- ART 工件（`.art/.oat/.odex/.vdex/.prof/.bprof`）：**182 条现存路径**（13 art / 12 oat / 66 odex / 85 vdex / 4 prof / 2 bprof），字节 243,311,295。含 2 条字面 missing 的 property 路径则为 184 行。
  - 注：`.vdex` 85 中含 `system/framework/arm64/*.vdex` 的软链行（→ `../*.vdex`），清单中标注 `-> 实体`；与 `twoyi13-image-inventory.json` 的 78 vdex 口径不同（对方只数普通文件、不跟随软链）。

## 3. boot image 的「missing」与 36 个 arm64 文件

- `system/build.prop:99` 写 `dalvik.vm.boot-image=/system/framework/boot.art:/system/framework/boot-framework.art`，但该字面路径**不存在**——`.art` 实体在 `system/framework/arm64/`（AOSP 运行时按 `framework/<arch>/boot.art` 解析）。清单如实标注：字面行 `missing`，arm64 实体行 `inferred`。
- `arm64/` 目录 36 个文件构成 12 组（art/oat/vdex）：
  `boot`、`boot-framework`、`boot-framework-graphics`、`boot-ext`、`boot-core-libart`、`boot-core-icu4j`、`boot-okhttp`、`boot-bouncycastle`、`boot-apache-xml`、`boot-ims-common`、`boot-telephony-common`、`boot-voip-common`。
- 其中 `arm64/boot-*.vdex` 多为软链到 `framework/*.vdex`（清单标注实体路径；hash 相同）。boot 期加载的必然项是 `boot.art` + `boot-framework.art`；其余 boot 组件是否存在、被 bootclasspath 全量加载，属于 `inferred`，需运行时 trace 才能升格。

### `already_loaded` 边界（诚实标注）
以下在逻辑上被 boot 期必然引用，但本次未追引用链，故标 `inferred`
- apex javalib 4 项（`core-libart`/`okhttp`/`bouncycastle`/`apache-xml`，由 boot 组件名猜）；`core-icu4j.jar` 已被 classpath 引用 → `loaded`。
- `libart.so` 的 `dlopen` 闭包（6 项 dep）；它们的库本身存在。

## 4. 复现命令（Debian）

```sh
ssh debian 'python3 ~/twoyi-work/selfhost-research/loader-shim/make_guest13_art.py \
  ~/twoyi-work/extract/ios/erofs_out'
# 或本地仓库副本：
python3 path-trap/tools/make_guest13_art.py ~/twoyi-work/extract/ios/erofs_out
```

脚本只读遍历；输出到 stdout 与 `/tmp/guest13-art-list.tsv`（临时目录）。

## 5. 验收结论（哪些确实会被加载，哪些只是候选）

- **确实链路（loaded）**：zygote 入口二进制 + 它的 linker + 203 项动态库闭包，classpaths 2 个 `.pb` 和 9 个 JAR，`libandroid_runtime.so`、`libartbase.so`、bionic libc/libm/libdl 别名。这一集合由配置/linker 显式引用，启动时必然被打开（运行时是否全部被访问仍需 trace 确认，属 `loaded` 的语义边界）。
- **强候选（inferred）**：boot image arm64 组（由 property 解析到这里的推断）、`libart.so` 闭包、apex javalib 猜测项、其余 146 个 `.oat/.odex/.vdex/.prof/.bprof`（许多 App/apex 的 dex2oat 产物；只有被对应 App 安装/启动后才会被加载，本清单只是「存在」）。
- **确实缺失（missing）**：3 个字面路径（见 §1）。`ld.config.arm64.txt` 不存在是正常的——13 用 `/linkerconfig/ld.config.txt`。

## 6. 已知不足（需要时再追）

1. 未解析 `ld.config.txt` 的 namespace 搜索路径来反推每个库的实际命中位置；`find_lib` 只查了固定几个目录。
2. 未建模 `path-trap/android13-true.strace` 里已出现的 linker 实际打开序列；`loaded` 仅限静态引用证据，未用 trace 校验。
3. 未追 `init.twoyi.rc` 里 zygote 的实际参数（`-Ximage` 等），boot image 绑定可能与 `build.prop` 或 rc 里的拼写不同。
4. 未包含 `/data` 运行时生成物（dexopt 缓存、apexd 挂载后路径等）。

# A-0 · 0.7.5 ROM artifact 协议规格与验证

状态：A-0 已完成。封装可复现，标准 0.7.5 APK 要求可信 ROM 签名。经用户追问修正：这只证明入口信任限制，不能据此决定换到 0.5.4；自控宿主信任配置和 Android 13 运行兼容性仍需分别验证。

## 范围与证据纪律

- 目标：从原始 APK 的 dex 还原第三方 ROM 导入链路，给出最小合法 artifact 的字段、封装与可执行验证。
- 既有机制结论沿用交接书，不重复调研。本文新增结论分【已证】【推断】【未验证】；静态代码验证与真机验证分别记录。
- 本机仅保存文档和小型脚本；所有解包、反编译和 artifact 验证在 Debian 的磁盘目录进行。

## 现场恢复（2026-12-09）

- 【已证】`ssh -o BatchMode=yes debian` 成功；远端用户 a1。
- 【已证】APK：`/home/a1/twoyi-work/dl/twoyi_0.7.5.apk`，221241766 字节。ZIP 清单中只有一个 `classes.dex`（4501160 字节）。
- 【已证】现有资产：`extract/075/rootfs/`、`extract/ios/erofs_out/` 均存在；工作盘约 50G 可用。
- 【已证】Java 21.0.13、javac、zstd 可用；初次检查未发现 jadx、apktool、baksmali。
- 初次检查时 manifest 字段与签名要求尚未知；最终结果见下文。0.7.5 与 Android 13 的运行兼容性仍【未验证】。

## 验收记录

| 项目 | 结果 | 证据 |
|---|---|---|
| SSH 与资产核对 | PASS | 远端文件属性、ZIP 清单、Java 版本、df |
| 协议还原 | PASS | w7.d/w7.f 静态代码、原包 manifest/signature/trust store |
| 官方样本签名、单帧及摘要 | PASS | a0/evidence/verify-original.json |
| 最小 API 33 格式样例/对照 | PASS | a0/evidence/conformance.jsonl，14 项检查 |
| 实验样例通过官方 trust store | FAIL（预期） | keyId 不受信任；离线复现拒绝，非真机运行 |
| Android JNI 原生解包 | NOT_RUN | 参考实现不加载 APK JNI |
| Android 13 真机启动 | NOT_RUN | A-1，非本阶段验收 |

## 下一步

2026-12-09 用户进一步提出“能不能自己做一套”。以下为此前候选路线，保留供比较；不把修改 0.7.5 导入口默认设为主线。后续优先评估自主宿主/运行层的具体部件与依赖，先补齐 loader 契约。A-0 证据仍有效，但它不是自研运行层的验收。

路线建议【推断】，尚未实施：

1. 优先评估 0.7.5 自控宿主：通过 APK 公钥资源或已有 `io.twoyi.ROM_PUBLIC_KEY` 元数据路径设置信任公钥，保留验签，用自有密钥签 ROM。先用现有 8.1 对照验证更换信任后的导入与启动，再验证现有 13 的引导及宿主接口。APK 修改、重签和真机运行均【未验证】。
2. 备选：0.5.4 开源壳 + 现有 13。壳启动链已读通，但旧 loader、binder、图形与 13 的兼容性仍【未验证】，不能因没有同一签名入口就推断更容易启动。
3. 后续方向：逐步自建中性宿主，按已查明契约复用可用组件；现有 13 不重编译 AOSP。组件独立复用和整体启动仍【未验证】，不立即从零重写。

判断切换路线应依据实际引擎障碍；入口签名不足以独立支持该决定。

## 阶段发现：封装与签名（已完成离线交叉验证）

- 【已证，静态代码+实物】文件顺序是 `0x184d2a53 + LE32(manifest长度) + canonical JSON manifest`，接 `0x184d2a54 + LE32(signature长度) + canonical JSON signature`，最后才是一个带 checksum、Frame_Content_Size 的普通 zstd frame。两个开头都是 skippable frame。
- 【已证】内置样本 manifest 9953 字节、signature 244 字节；普通 zstd 数据起点 10213；decodedSize=626176000。原包 schema=1、API=27、channel=release。
- 【已证，dex】`w7.d.f()` 验签：`SHA256withECDSA`，P-256，输入 `ASCII("Twoyi ROM manifest vN\0") + LE32(manifest长度) + 原始manifest字节`；签名是 DER 后无 padding 的 base64url。
- 【已证，dex】`w7.f.c(Context)` 优先读 App manifest 的 `io.twoyi.ROM_PUBLIC_KEY`（角色固定 release），否则读 raw 资源 `0x7f0f0003`；资源表映射 `rom_trust_v1`，ZIP 路径 `res/wy.json`，内含 release/debug 两个公钥。当前 APK manifest 不含该覆盖项。
- 【已证，调用链】第三方 `extract3rdRootfs → extractOpenedFile → w7.d.d → w7.d.f`，没有跳过签名。启动修复仍调用 `w7.d.f`。debug channel 同样要求可信签名。
- 【已证，dex】schema v2 接受 API 33；实际导入 profile 另要求 `runtime=direct`、`type=ustar`。这仅证明 Java 格式接受范围，不证明 13 能启动。
- 【未验证】官方私钥是否存在于既有项目之外；本阶段没有取得它。只持有公钥不能据此宣称能签自建 ROM。
- jadx 默认反编译出现控制流反转，不能直接当源码执行；关键分支已另存 fallback 指令视图 `evidence/d-bytecode.java`。例如 release bomVersion 的有效分支确实继续处理 rootfs，默认 Java 视图却显示必抛错。

当前工具：jadx 1.5.7，位于 Debian `~/twoyi-work/tools/jadx-1.5.7/`。反编译输出 `~/twoyi-work/a0/jadx/sources/`；默认整包完成但报告 133 个反编译错误，相关关键分支以 fallback 指令核对，不把整包输出视为可编译源码。

## 可执行协议规格

完整可复跑工具：本机 a0-tools/rom_artifact.py、RomCrypto.java、conformance.py、api33-manifest.template.json；Debian 镜像在 ~/twoyi-work/a0/tools/。源证据在 ~/twoyi-work/a0/jadx/sources/w7/{d,f,b}.java 和 io/twoyi/utils/RomManager.java。JADX 输出行号用于定位，重要分支另以 fallback 指令和原样本实测互证。

### 1. 复跑

Debian 上执行：

```bash
cd ~/twoyi-work/a0/tools
javac RomCrypto.java
python3 rom_artifact.py verify ~/twoyi-work/dl/rootfs075.tar.zst \
  ~/twoyi-work/a0/evidence/trust-store.json
python3 conformance.py ~/twoyi-work/dl/rootfs075.tar.zst \
  ~/twoyi-work/a0/evidence/trust-store.json ~/twoyi-work/a0/lab
```

首条应为 PASS；第二条应显示 14 checks PASS，其中拒绝测试必须按预期拒绝才算通过。工具是依据 dex 编写的离线参考实现，**没有执行 Android 的 dex、JNI 或 boot**。

### 2. 二进制布局【已证：代码+原始字节】

```text
0x184d2a53 | u32 manifest 长度  | canonical ASCII JSON manifest
0x184d2a54 | u32 signature 长度 | canonical ASCII JSON signature
28 b5 2f fd | 恰好一个普通 Zstandard frame
```

多字节整数均 LE，magic 在文件里分别为 `53 2a 4d 18`、`54 2a 4d 18`。前两段都是 zstd skippable frame；“恰好一个 frame”只约束 JSON 后面的数据帧，故 CLI 显示 1 个普通 frame + 2 个 skippable frame 是正确的。

manifest 1..16384 字节；signature 记录 1..1024 字节；签名帧之后必须有数据帧。原样本 manifest 9953 字节、signature 244 字节，签名帧起点 9961、普通 zstd 起点 10213。

### 3. Manifest【已证：w7.d.f，fallback 指令核对】

以下是 **schema v2/API 33/direct 的字段模板**。摘要和 decodedSize 由 pack 命令按实际数据帧填入；展示格式有空白，写入 artifact 时必须转为 canonical JSON：

```json
{
  "bomVersion": null,
  "channel": "debug",
  "loaderAbi": "at-flags-v1",
  "romVersion": "a0-api33-format-only",
  "rootfs": {
    "artifacts": [],
    "decodedSha256": "<64 lowercase hex>",
    "decodedSize": 1,
    "type": "ustar",
    "zstdFrameSha256": "<64 lowercase hex>"
  },
  "runtime": "direct",
  "schemaVersion": 2,
  "target": {
    "abi": "arm64-v8a",
    "apiLevel": 33,
    "buildFingerprint": "a0/format-only/api33"
  }
}
```

| 字段 | 约束 |
|---|---|
| schemaVersion | 整数 1 或 2。v1 精确七键：`bomVersion,channel,loaderAbi,romVersion,rootfs,schemaVersion,target`；v2 额外且必须有 `runtime`。不能增删字段。 |
| loaderAbi | 必须是 `at-flags-v1`。 |
| runtime | v1 隐含 direct；v2 可为 direct 或 appzygote。实际导入另调用 `d.i()`，只允许 direct/ustar。 |
| channel / bomVersion | debug 配 null；release 配 `[A-Za-z0-9][A-Za-z0-9._+\-]{0,127}` 字符串。此处正则连字符按字面匹配，脚本中已正确转义。 |
| romVersion | `[A-Za-z0-9._+\-]{1,255}`（连字符按字面匹配）。 |
| rootfs | 精确五键；type 仅 ustar；decodedSize 正 int64 且 ≤3221225472（3 GiB）；两个摘要是小写 SHA-256 hex。 |
| artifacts | 字符串数组，可为空；路径是 `(?:system|vendor|product|system_ext|odm|oem)/[\x20-\x7e]+\.(?:odex|vdex|art|oat)`，长度 ≤249，不含空/点/双点组件；按 Java 字符串严格升序且唯一。修复调用另加 rootfs/ 前缀。 |
| target | 精确三键；abi `[A-Za-z0-9._-]{1,32}`；apiLevel 整数 1..999；buildFingerprint `[!-~]{1,255}`。 |

profile 矩阵：

| schema | API | manifest parser 允许 runtime | 第三方导入允许 |
|---|---|---|---|
| 1 | 27 或 37 | 隐含 direct | 是（仍需签名及后续原生检查） |
| 2 | 33 | direct 或 appzygote | 仅 direct |
| 2 | 27 | 仅 appzygote | 否，导入 profile 要 direct |

数字 37 是 dex 中的实际常量，仅记录，不据此推断对应 guest OS 已可运行。API 33/direct 是已证格式入口，Android 13 运行能力仍未验证。

Canonical JSON 规则来自 `o4.a.V/L/g0/d0` 和 `ba.n`：只允许 ASCII 编码字节；对象键按字符串排序，无结构空白、无尾随换行、无重复键；整数为 signed int64，拒绝浮点和指数；字符串对双引号、反斜线、标准控制字符转义，其他不在 U+0020..007E 的 BMP 字符用小写四位 Unicode escape；拒绝 surrogate escape。schema 字段不接受未知 key。此任务的字段值均可选择 ASCII，因此模板用 Python `json.dumps(sort_keys=True,separators=(",",":"),ensure_ascii=True)` 即能生成需要的字节形式。

### 4. 签名和信任【已证】

signature 对象精确四键：

```json
{"algorithm":"ecdsa-p256-sha256","keyId":"sha256:<SPKI DER SHA-256>","schemaVersion":1,"signature":"<unpadded base64url DER>"}
```

签名算法为 JCA `SHA256withECDSA`，曲线 P-256。记录的 schemaVersion 固定 1，跟 manifest schema 是两回事。keyId 后面是 64 位小写 hex；DER 签名长度 8..80 字节，再编码为无等号 padding 的 base64url。签名消息：

```text
ASCII("Twoyi ROM manifest v" + manifest.schemaVersion + NUL)
|| little-endian-u32(manifest 原始字节长度)
|| manifest 原始 canonical JSON 字节
```

trust store 加载顺序：

1. 读 **App 自身 AndroidManifest 元数据** `io.twoyi.ROM_PUBLIC_KEY`，若存在则作为唯一 release 公钥；不是 artifact 的字段，不是用户偏好设置。
2. 当前 APK 没有这个元数据项，实际读 `res/raw/rom_trust_v1.json`（资源 ID `0x7f0f0003`，APK ZIP 混淆路径 `res/wy.json`）。
3. trust store 顶层精确 `keys,schemaVersion`，schema=1；key 每项精确 `channel,keyId,spki`，按 keyId 严格升序。spki 是无 padding base64url 的 X.509 SPKI DER，必须是 P-256；keyId 必须等于 SPKI DER SHA-256；角色必须匹配 manifest channel。

当前 APK 两个公钥 ID：

- release：`sha256:6fe84bf0439d4000d7ec17ba1dc58fe4b48fce353d350ab850351fd964622d0e`。
- debug：`sha256:7455cb98e9a4e5797e3c204ede295da1e2c32067170354d0ccaac69b6839728f`。

这些是公钥材料。**debug channel 同样需要对应可信私钥签名。** 第三方导入链 `extract3rdRootfs → extractOpenedFile → w7.d.d → w7.d.f` 不能跳过验签；开机 `repairRomArtifacts` 仍读同一来源并验签，不能只在安装时生成一个假的 identity marker 就解决后续修复。

### 5. Zstd / tar / 摘要边界【已证与未验证分列】

- 【已证，dex】数据 magic `28 b5 2f fd`；descriptor 不能用 reserved/unused bit（`&0x18`）；必须带 Frame_Content_Size、checksum flag。内容大小 1..3 GiB，窗口 ≤128 MiB；FCS 必须等于 manifest decodedSize。block type 3 拒绝；按 raw/compressed/RLE 长度计算末尾，4 字节 checksum 后必须恰好 EOF，无第二数据帧或尾随字节。
- 【已证，代码+样本摘要实测】`decodedSize` / `decodedSha256` 是解压得到的完整 tar 字节流大小/摘要（包括 tar padding）；`zstdFrameSha256` 只覆盖普通 zstd frame，从 magic 到 checksum，**不包含前两个 skippable frames**。
- 【已证，JNI 调用参数】Java 将已验签 manifest 的数据帧 offset、数据帧 size、decodedSize、压缩帧摘要传给 `nativeExtractRootfs`；启动 repair 还传入 artifacts 列表。Java 此处没有把 decodedSha256 直接传入 native；不能把离线参考实现的解压 SHA 校验宣称为已确认的 JNI 实现。
- 【已证，原样本+工具】USTAR 归档含顶层 rootfs/；小样采用标准 ustar，包含 rootfs/ 和 rootfs/A0-FORMAT-ONLY，可以被 tar --zstd 读取。
- 【未验证】native extractor 的完整条目规则（链接、设备节点、具体路径安全检查）、最小 tar 是否能通过 JNI；仍需在 0.7.5 后续验证中检查。本阶段不把参考实现通过包装为“官方导入已通过”。

### 6. 构造一个最小格式样例

`conformance.py` 自动生成临时 P-256 实验密钥、只有两个条目的 ustar、带 FCS/checksum 的 zstd，填充真实大小和两层 SHA-256、签名并写入两个 skippable frame。临时私钥结束后删除，仅保留公共 lab 证据和约 1 KiB 的格式样例。

已有普通单帧 rootfs.tar.zst 和自有密钥时：

```bash
python3 rom_artifact.py pack api33-manifest.template.json rootfs.tar.zst \
  own-private.pk8 own-public.der rootfs_3rd.zst
```

pack 只新建输出，不覆盖已存在文件；自有公钥必须被接收端 App 信任。本次没有修改、重签、安装或发布 APK，也没有下载新 ROM。13 rootfs 未重打包。

### 7. 验收结果和路线判定

- 【已证，离线 PASS】官方原 ROM：schema 1/API27、数据偏移 10213、decodedSize 626176000、64 MiB 窗口、18997 blocks。官方签名、FCS、单帧边界、zstd checksum、压缩帧 SHA-256 和解压后 SHA-256 都通过。
- 【已证，离线 PASS】14 项对照：官方原包通过、manifest 改动验签失败、v2/API33/direct lab 构造通过、lab 信任通过、官方信任拒绝 lab key，以及错误角色、尾随字节、第二数据帧、frame hash 篡改、未知字段、appzygote 导入、v1/API33、非法路径、非 canonical JSON 均按预期拒绝。
- 【推断，路线建议，已修正】目前没有官方 release/debug ROM 私钥，也没有标准 APK 用户侧信任配置的证据；只凭手头公钥不能签出未修改 0.7.5 所信任的新 ROM。但已知宿主从 APK 读取公钥，并支持 manifest 元数据覆盖，因此“发现签名就必须退回 0.5.4”的判断过早。建议先验证自控宿主的信任配置；不据此预判 JNI 或 Android 13 的运行能力。
- 【未验证】Android JNI 安装与 Android 13 启动；没有真机，实验样例不是可启动 ROM。A-0 不以此否定 0.7.5 native 引擎运行 13 的潜在能力，也不自动启动新的底座实现任务。

原始哈希：APK `86ed3afaa447104f131d906c42ed8a07e207959c7869fda54bd245f62db14f4e`；dex `05fde6b0abe42b5841cacecb6dccd01bf9496c82a7198a34bc4246b941757b3d`。

证据文件（Debian）：`~/twoyi-work/a0/evidence/{input-sha256.txt,manifest.json,signature.json,trust-store.json,verify-original.json,conformance.jsonl,d-bytecode.java}`。实验样例与实验信任库：`~/twoyi-work/a0/lab/{rootfs_3rd.zst,lab-trust.json,public.der}`。

本机已保存精选小型证据在 [a0-evidence](a0-evidence/)，不含 APK、ROM、so 或任何私钥。定位表：

| 结论 | 本机证据 | 位置 |
|---|---|---|
| 原包通过/篡改拒绝/自签不受信任 | [conformance.jsonl](a0-evidence/conformance.jsonl) | 14 项记录及末尾汇总 |
| 实物 manifest、signature、信任库 | [manifest.json](a0-evidence/manifest.json)、[signature.json](a0-evidence/signature.json)、[trust-store.json](a0-evidence/trust-store.json) | 从原始 APK/内置 ROM 直接读取 |
| Manifest 字段及版本/API 条件 | [w7/d.java](a0-evidence/w7/d.java) | f()，第 319 行起 |
| 官方公钥加载位置 | [w7/f.java](a0-evidence/w7/f.java) | c()，第 68 行起 |
| 必须验签且匹配角色 | [w7/d.java](a0-evidence/w7/d.java) | 第 446 行起，尤其第 475..490 行 |
| 实际第三方导入路径 | [RomManager.java](a0-evidence/RomManager.java) | extract3rdRootfs 第 162 行；extractOpenedFile 第 1025 行 |
| jadx 控制流误还原的核对依据 | [d-bytecode.java](a0-evidence/d-bytecode.java) | fallback 指令视图，第 665..689 行证明 release bomVersion 有效时继续 |

离线参考实现额外检查 payload 的 decoded SHA-256，并用标准 zstd CLI 验证解压/checksum；这有助于构造可核对的 artifact，但不是 APK dex/JNI 的等价执行器。原始 Android native 行为以未运行标识保留。

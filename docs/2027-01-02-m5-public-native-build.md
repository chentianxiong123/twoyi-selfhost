# 原生组件构建退出两仪样本链接目录

默认系统打包的样本输入已是 0，本轮进一步移除了平台 Binder、InputReader 和
图形原生组件构建时的样本链接目录。`build_hidl.sh` 不传 root 参数实际构建通过，
不需要编译完整 AOSP 镜像，也没有调用 Debian。

## 改动

- `gfxprobe/tests/local_sf/native_link_inputs.py` 统一准备公开链接输入：固定
  Google API33 SDK、公开 QPR3 GSI 和公开 VNDK33 运行库，共 469 个 `.so` 路径。
  沿用各来源的 SHA256 验证；生成目录只含缓存软链，另写
  `out/public-native/inputs.json` 记录来源与摘要。发现未选中的残留库直接拒绝。
- `tests/build_hidl.sh`、`binder/build_platform.py`、`tests/local_sf/build_reader.py`
  默认都使用上述公开目录。为旧命令保留的可选 root 参数明确忽略，不解析、不读取。
- `tests/build_public_hals.sh` 复用同一输入提供器，删除重复组装链接目录的代码。
- 平台 Binder 始终优先链接本项目从 AOSP 源码构建的版本；VNDK Binder 独立保留。
  公开链接目录不把厂商 libbinder 冒充平台库。适配过的 HIDL/Binder 由对应
  构建命令显式选择；其他公共链接输入使用适配前的公开 ABI。

## 验证与手机写入

以下命令均未传样本 root，实际执行成功：

```sh
# 在仓库根目录运行
bash gfxprobe/tests/build_hidl.sh
bash gfxprobe/tests/build_public_hals.sh
```

第一条完成平台 Binder、InputReader、注册器、configstore、SystemServer JNI、
Zygote、图形客户端、gralloc/HWC 和 GLES 桥的构建。已有 GLES codec 构建检查
显示 `ninja: no work to do`，本轮没有重编 codec。并发仍限制为 2。

保存的 19 个原生产物与修改前逐字节一致，动态符号与 DT_NEEDED 同样一致。
再按打包器原有规则为可执行文件注入传输依赖，核对包括四个公开 HAL 在内的
**24 个实际入包原生路径，全部与手机当前已通过的系统 ZIP 逐字节相同**。
因此没有重打完整系统包、上传、安装 APK 或运行手机回归；本轮没有手机写入。
继续使用上一轮的网页/桌面/计算器/最近任务实测结果，不冒称新增真机验收。

本机记录位于 `gfxprobe/out/public-native/`：

- `build.log`、`hals-build.log`：实际构建日志。
- `inputs.json`：469 项公开链接输入。
- `native-comparison.json`：19 个修改前后产物比较。
- `archive-comparison.json`：24 个入包路径与当前系统 ZIP 比较。

手机系统仍为 `out/public-profile/independent-system.zip`，SHA256
`5ab74d817ed6cca5029f011f769dc9ce2089e9de45a5e063080bf2f49d820705`；
宿主仍为 `out/public-equivalent/host/container.apk`。

## 独立范围与后续

默认系统的负载选择、配置生成及本轮原生构建入口均不再需要两仪样本 root。
这次使用已有且通过摘要验证的公开缓存，不是空缓存、空输出目录的整条构建
验收。公开 Android 组件、NDK、gfxstream/protobuf 和已记录的开源 Binder
后端仍是项目明确的上游依赖，不表示全部代码自行编写。旧非 system 演示
打包模式仍需样本，独立构建与默认系统不要混算。

后续重点转向默认系统的完整构建入口与冷启动效率，尤其避免不变 Java 服务
每次重新生成。通用应用兼容、声音和硬件能力不因清掉来源依赖而自动完成；
电脑窗口诊断的 HIDL 注册失败仍未解决，也不计作本轮通过项。

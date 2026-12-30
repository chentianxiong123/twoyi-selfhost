# 系统桌面移除镜像 hwservicemanager（2026-12-31）

`local-system.zip` 已不含 `system/bin/hwservicemanager`。系统启动器的角色 1 直接执行
[container-hwregistry](../gfxprobe/tests/local_sf/hwregistry.cpp)，显式回退旧 Binder
传输时也使用同一个目录。非系统图形样例的独立包仍使用旧程序。没有改原镜像、宿主分区或 loader。

## 目录与权限

- 用 Android 13 VNDK HIDL `IServiceManager` 1.2 接口实现固定服务目录。新传输先完成
  broker 握手，再核对 `BINDER_SET_CONTEXT_MGR[_EXT]` 的返回结果，成功才发布 ready。
  `becomeContextManager()` 本身返回 void，单靠它不能判断成功。
- 启动器通过继承的专用 socketpair 交付四个子 PID，单线程目录收到后才开始处理请求。
  同 Linux UID 允许查已声明接口；发布还要匹配指定角色、实例和继承链，不可覆盖。
  Allocator 2.0、Composer 2.1、ConfigStore 1.1 各有独立进程，ConfigStore 1.0 共用
  同一对象。SystemServer 发布 ISensors 1.0 和 ISensorManager 1.0。Mapper 2.0/2.1
  只允许 passthrough，未知版本或实例返回 EMPTY。
- [独立观察进程](../gfxprobe/tests/local_sf/hwobserver.cpp)核对远端对象、继承、transport、
  同 UID 错误 PID 抢注被拒、服务仍可 ping、已有服务的通知和取消订阅。脚本对照真实启动 PID
  检查六条注册和拒绝记录。实现了死亡清理；本机 HIDL 传输死亡通知通过，未单独在手机杀 HAL 测试，
  启动器仍会在关键角色退出时结束会话。
- 固定清单仅涵盖这个切片，不是通用 VINTF 解析器；无 lazy HAL、客户端计数与 TokenManager。
  还依赖客体 `libhidlbase`、`libbinder`、部分 HAL 服务、定制 Bionic、Framework、ART。
  下一步核对上层库的公开替代与实际 ABI 差异，逐项切换，不编译整套 AOSP 镜像。

## 真机验收（marble，普通应用域，自家 files/b-test）

旧离屏路径关闭 HWUI 后，HOME 虽能收到 BOOT_COMPLETED，SystemUI 却因 `EGL_BAD_CONFIG`
反复崩溃重启。此前仅凭 HOME 验收不能推断 SystemUI 稳定。现离屏也开启 app GPU 通道，
并拒绝 ART abort、ANR 或 SystemUI 重启。最终 35 秒 51 帧、2512 条命令，权限八项、HOME、
SurfaceFlinger、phase 1000、BOOT_COMPLETED 通过，SystemUI 只启动一次。

| 真机浏览器 | 实屏 | HWC 帧 | 窗口峰值 | 本地 out/local/resolver-20261230- 后缀 |
|---|---|---:|---:|---|
| 默认传输 HTTPS | example.org 正文 | 81 | 22 | 235620 |
| 旧 Binder + DNS 传输 | example.org 正文 | 86 | 15 | 235719 |
| 默认传输 .invalid | ERR_NAME_NOT_RESOLVED | 91 | 27 | 235914 |

三轮各跟踪 20 个客体 PID，退出后零残留，SystemUI 各启动一次。短程结果不代表长期稳定。
在 `gfxprobe` 中按下列顺序复跑，需已有构建依赖、`out/local-activity.zip` 和私有 WebMonkey 导入：

```sh
root=/home/a1/android-container-reference/guest13/erofs_out
bash tests/build_hidl.sh "$root"
bash tests/local_sf/build.sh --bundle
python3 tests/local_sf/pack.py "$root" --system
python3 tests/local_sf/system.py 192.168.31.124:5555 --install --home --window --seconds 35
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --legacy
python3 tests/local_sf/resolver_ui.py 192.168.31.124:5555 --negative
```

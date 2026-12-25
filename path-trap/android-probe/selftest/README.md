# sandboxprobe shim selftest

`shim_selftest.cases` is a script for the `selftest.apk` driver
(`com.twoyi.sandboxprobe`). Each block starts with `@@ <name> <exe-rel-under-root>`,
followed by argv lines.

## Run

```sh
cd path-trap/android-probe
OUT_APK=selftest.apk ./build.sh
adb -s <device>:5555 install -r build/selftest.apk

P=/data/user/0/com.twoyi.sandboxprobe/files
adb push selftest/shim_selftest.cases /data/local/tmp/shim_selftest.cases
adb shell "cp /data/local/tmp/shim_selftest.cases $P/cases/ && chown 10450:10450 $P/cases/shim_selftest.cases"
adb shell "am force-stop com.twoyi.sandboxprobe; rm -f $P/selftest_done $P/selftest_result.txt; \
  am start -n com.twoyi.sandboxprobe/.MainActivity \
  --es selftest_script $P/cases/shim_selftest.cases --es selftest_root $P/rt"
adb shell "cat $P/selftest_result.txt"
```

The guest image lives at `$P/rt` (musl Alpine rootfs copy). Because the test
runner copies the rootfs as root, symlinks under `$P/rt` must carry the app's
MCS categories to be readable by `readlinkat`; an app that unpacks its own
rootfs gets this automatically.

`acceptance.cases` additionally needs:
- `android.permission.INTERNET` in the test APK for `npm install` / TCP;
- `$P/rt/etc/ssl/cert.pem` (copy of `certs/ca-certificates.crt`) for node TLS;
- the device awake (`input keyevent KEYCODE_WAKEUP`), otherwise the app freezes.

#!/bin/sh
set -eu
SDK=/usr/local/android-sdk
NDK="$SDK/ndk/28.2.13676358"
BT="$SDK/build-tools/35.0.1"
PLATFORM="$SDK/platforms/android-35/android.jar"
APP="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$APP/.."
P0="$ROOT/../p0"
OUT="$APP/build"
mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/gen" "$OUT/stage/lib/arm64-v8a"

CLANG="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang"
FIXTURE_OUT="$OUT/guest-fixtures"
mkdir -p "$FIXTURE_OUT" "$APP/assets/guest13-flat/system/bin"
"$CLANG" -fPIE -pie -O2 -Wall -Wextra -Werror -o "$FIXTURE_OUT/exec_launcher" \
  "$APP/guest-fixtures/exec_launcher.c"
"$CLANG" -nostdlib -static -Wl,-e,_start -Wl,--build-id=none \
  -o "$FIXTURE_OUT/exec-exit" "$APP/guest-fixtures/exec_exit.S"
"$CLANG" -nostdlib -static -Wl,-e,_start -Wl,--build-id=none \
  -o "$FIXTURE_OUT/exec-path-trap" "$APP/guest-fixtures/exec-path-trap.S"
"$CLANG" -fPIE -pie -O2 -Wall -Wextra -Werror \
  -o "$FIXTURE_OUT/exec-dynamic-return" "$APP/guest-fixtures/exec_dynamic_return.c"
"$CLANG" -fPIE -pie -O2 -Wall -Wextra -Werror \
  -o "$FIXTURE_OUT/exec-dynamic-launcher" "$APP/guest-fixtures/exec_dynamic_launcher.c"
cp "$FIXTURE_OUT/exec_launcher" "$APP/assets/guest13-flat/system/bin/exec-launcher"
cp "$FIXTURE_OUT/exec-exit" "$APP/assets/guest13-flat/system/bin/exec-exit"
cp "$FIXTURE_OUT/exec-path-trap" "$APP/assets/guest13-flat/system/bin/exec-path-trap"
cp "$FIXTURE_OUT/exec-dynamic-return" "$APP/assets/guest13-flat/system/bin/exec-dynamic-return"
cp "$FIXTURE_OUT/exec-dynamic-launcher" "$APP/assets/guest13-flat/system/bin/exec-dynamic-launcher"

"$CLANG" \
  -fPIC -shared -O2 -Wall -Wextra -Werror -std=c11 ${EXTRA_CFLAGS:-} \
  -DSHIM_LIB \
  -I"$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include" \
  -o "$OUT/stage/lib/arm64-v8a/libpathtrap_probe.so" \
  "$APP/jni/path_trap_jni.c" "$P0/guest_root.c" "$ROOT/loader-shim/loader_shim.c"

"$BT/aapt2" link -o "$OUT/base.apk" --manifest "$APP/AndroidManifest.xml" \
  -I "$PLATFORM" --min-sdk-version 29 --target-sdk-version 35 \
  -A "$APP/assets" \
  --java "$OUT/gen"

javac -source 8 -target 8 -classpath "$PLATFORM" -d "$OUT/classes" \
  "$APP/src/com/twoyi/sandboxprobe/MainActivity.java"
"$BT/d8" --lib "$PLATFORM" --output "$OUT/dex" "$OUT/classes/com/twoyi/sandboxprobe/MainActivity.class"
cp "$OUT/dex/classes.dex" "$OUT/stage/classes.dex"
(cd "$OUT/stage" && zip -q -u "$OUT/base.apk" classes.dex lib/arm64-v8a/libpathtrap_probe.so)
"$BT/zipalign" -f 4 "$OUT/base.apk" "$OUT/aligned.apk"
if [ ! -f "$OUT/debug.keystore" ]; then
  keytool -genkeypair -noprompt -keystore "$OUT/debug.keystore" -storepass android \
    -keypass android -alias androiddebugkey -dname CN=AndroidDebug -keyalg RSA \
    -keysize 2048 -validity 10000
fi
"$BT/apksigner" sign --ks "$OUT/debug.keystore" --ks-pass pass:android \
  --key-pass pass:android --out "$OUT/${OUT_APK:-guest-path-probe.apk}" "$OUT/aligned.apk"
"$BT/apksigner" verify --verbose "$OUT/${OUT_APK:-guest-path-probe.apk}"

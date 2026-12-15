#!/bin/sh
set -eu
SDK=/usr/local/android-sdk
NDK="$SDK/ndk/28.2.13676358"
BT="$SDK/build-tools/35.0.1"
PLATFORM="$SDK/platforms/android-35/android.jar"
APP="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
OUT="$APP/out"
mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/stage/lib/arm64-v8a"

CLANG="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android35-clang"
SYSROOT="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot"

# Native lib: link directly against the API-35 stub libs (they're all
# ordinary shared objects at runtime on the phone; the JNI runs in app
# process, so no .so signature issues).
"$CLANG" -fPIC -shared -O2 -Wall -Wextra -Werror -std=c11 \
  -I"$SYSROOT/usr/include" \
  -o "$OUT/stage/lib/arm64-v8a/libgfxprobe.so" \
  "$APP/jni/gfx_probe.c" \
  -L"$SYSROOT/usr/lib/aarch64-linux-android/35" \
  -landroid -lnativewindow -lEGL -lGLESv2 -lvulkan -llog -lsync -ldl

"$BT/aapt2" link -o "$OUT/base.apk" --manifest "$APP/AndroidManifest.xml" \
  -I "$PLATFORM" --min-sdk-version 29 --target-sdk-version 35

javac -source 8 -target 8 -classpath "$PLATFORM" -d "$OUT/classes" \
  "$APP/src/com/twoyi/gfxprobe/MainActivity.java"
"$BT/d8" --lib "$PLATFORM" --output "$OUT/dex" "$OUT"/classes/com/twoyi/gfxprobe/*.class
cp "$OUT/dex/classes.dex" "$OUT/stage/classes.dex"
(cd "$OUT/stage" && zip -q -r "$OUT/base.apk" classes.dex lib/arm64-v8a/libgfxprobe.so)
"$BT/zipalign" -f 4 "$OUT/base.apk" "$OUT/aligned.apk"
if [ ! -f "$OUT/debug.keystore" ]; then
  keytool -genkeypair -noprompt -keystore "$OUT/debug.keystore" -storepass android \
    -keypass android -alias androiddebugkey -dname CN=AndroidDebug -keyalg RSA \
    -keysize 2048 -validity 10000
fi
"$BT/apksigner" sign --ks "$OUT/debug.keystore" --ks-pass pass:android \
  --key-pass pass:android --out "$OUT/gfxprobe.apk" "$OUT/aligned.apk"
"$BT/apksigner" verify --verbose "$OUT/gfxprobe.apk"
echo "BUILT $OUT/gfxprobe.apk"

#!/bin/sh
set -eu
SDK=/usr/local/android-sdk
NDK="$SDK/ndk/28.2.13676358"
BT="$SDK/build-tools/35.0.1"
PLATFORM="$SDK/platforms/android-35/android.jar"
APP="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
OUT="$APP/out"
mode=${1:-standalone}
case "$mode" in
  standalone) set -- -static -DAC_FRAME_ALLOCATOR -DAC_STATIC_GRALLOC "$APP/guest/gralloc.c" "$APP/guest/composer.c" "$APP/guest/client_target.c" ;;
  guest13) set -- -fPIE -pie -DAC_DYNAMIC_HWC -ldl ;;
  *) echo 'usage: ./build.sh [standalone|guest13]' >&2; exit 2 ;;
esac
# Never mix assets from a previous build, even when switching modes.
rm -rf "$OUT/stage" "$OUT/classes" "$OUT/dex"
mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/stage/lib/arm64-v8a" "$OUT/stage/assets/guest13/system/bin"

CLANG="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android35-clang"
SYSROOT="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot"

HWC_INCLUDE=$(sh "$APP/hwc-headers.sh")
GUEST="$OUT/stage/assets/guest13/system"
guest_cc() {
  "$CLANG" -std=c11 -O2 -Wall -Wextra -Werror -Wl,--build-id=none \
    -I"$APP/guest/platform" -isystem "$HWC_INCLUDE" "$@"
}
guest_cc -o "$GUEST/bin/frame_guest" "$APP/guest/frame_guest.c" "$APP/guest/frame_protocol.c" \
    -DAC_DIRECT_GLES "$APP/guest/render_driver.c" "$@"
guest_cc -fPIC -shared -fvisibility=hidden -Wl,-z,defs -Wl,-soname,hwcomposer.container.so \
    -o "$OUT/hwcomposer.container.so" "$APP/guest/composer.c" \
    "$APP/guest/client_target.c" "$APP/guest/frame_protocol.c"
if [ "$mode" = guest13 ]; then
  mkdir -p "$OUT/stage/assets/guest13/system/lib64" "$OUT/stage/assets/guest13/linkerconfig"
  mkdir -p "$GUEST/lib64/hw"
  cp "$OUT/hwcomposer.container.so" "$GUEST/lib64/hw/"
  guest_cc -DAC_FRAME_ALLOCATOR -fPIC -shared -fvisibility=hidden -Wl,-z,defs \
    -o "$GUEST/lib64/hw/gralloc.container.so" "$APP/guest/gralloc.c" "$APP/guest/frame_protocol.c"
  GUEST_ASSETS="$APP/../path-trap/android-probe/assets/guest13-flat"
  cp "$GUEST_ASSETS/system/bin/linker64" "$OUT/stage/assets/guest13/system/bin/"
  cp "$GUEST_ASSETS/system/lib64/ld-android.so" "$OUT/stage/assets/guest13/system/lib64/"
  cp "$GUEST_ASSETS/system/lib64/libdl.so" "$OUT/stage/assets/guest13/system/lib64/"
  cp "$GUEST_ASSETS/system/lib64/libc.so" "$OUT/stage/assets/guest13/system/lib64/"
  cp "$GUEST_ASSETS/linkerconfig/ld.config.txt" "$OUT/stage/assets/guest13/linkerconfig/"
fi

"$CLANG" -fPIC -shared -O2 -Wall -Wextra -Werror -std=c11 \
  -I"$SYSROOT/usr/include" \
  -o "$OUT/stage/lib/arm64-v8a/libgfxprobe.so" \
  "$APP/jni/linear_buffer.c" "$APP/guest/frame_protocol.c" \
  "$APP/jni/guest_display.c" "$APP/jni/overlay_gpu.c" "$APP/jni/render_executor.c" \
  "$APP/jni/gfx_probe.c" \
  "$APP/../path-trap/loader-shim/loader_shim.c" \
  -DSHIM_LIB \
  -L"$SYSROOT/usr/lib/aarch64-linux-android/35" \
  -landroid -lnativewindow -lEGL -lGLESv2 -lvulkan -llog -lsync -ldl

"$BT/aapt2" link -o "$OUT/base.apk" --manifest "$APP/AndroidManifest.xml" \
  -I "$PLATFORM" --min-sdk-version 29 --target-sdk-version 35

javac -source 8 -target 8 -classpath "$PLATFORM" -d "$OUT/classes" \
  "$APP/src/com/twoyi/gfxprobe/MainActivity.java"
"$BT/d8" --lib "$PLATFORM" --output "$OUT/dex" "$OUT"/classes/com/twoyi/gfxprobe/*.class
cp "$OUT/dex/classes.dex" "$OUT/stage/classes.dex"
(cd "$OUT/stage" && zip -q -r "$OUT/base.apk" classes.dex lib/arm64-v8a/libgfxprobe.so assets/guest13)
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

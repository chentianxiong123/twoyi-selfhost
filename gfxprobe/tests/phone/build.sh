#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
sdk=${ANDROID_HOME:-/usr/local/android-sdk}
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/28.2.13676358}
bt=$sdk/build-tools/35.0.1
jar=$sdk/platforms/android-35/android.jar
out=$PWD/out/phone
mkdir -p "$out"/{classes,lib/arm64-v8a}
"$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android35-clang" \
    -std=c11 -O2 -Wall -Wextra -Werror -Iguest -fPIC -shared -Wl,-z,defs tests/render_host.c tests/phone/direct.c guest/frame_protocol.c jni/render_executor.c \
    -landroid -llog -lEGL -lGLESv2 -o "$out/lib/arm64-v8a/librender.so"
"$bt/aapt2" link -o "$out/base.apk" --manifest tests/phone/AndroidManifest.xml -I "$jar"
javac -source 8 -target 8 -classpath "$jar" -d "$out/classes" tests/phone/MainActivity.java
"$bt/d8" --lib "$jar" --output "$out" "$out"/classes/com/twoyi/gfxprobe/*.class
(cd "$out" && zip -q base.apk classes.dex lib/arm64-v8a/librender.so)
"$bt/zipalign" -f 4 "$out/base.apk" "$out/aligned.apk"
if [ ! -f out/debug.keystore ]; then
    keytool -genkeypair -noprompt -keystore out/debug.keystore -storepass android \
        -keypass android -alias androiddebugkey -dname CN=AndroidDebug -keyalg RSA -validity 10000
fi
"$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
    --out "$out/render.apk" "$out/aligned.apk"
"$bt/apksigner" verify "$out/render.apk"

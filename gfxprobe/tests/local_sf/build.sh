#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
sdk=${ANDROID_HOME:-/usr/local/android-sdk}
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/28.2.13676358}
bt=$sdk/build-tools/35.0.1
jar=$sdk/platforms/android-35/android.jar
out=$PWD/out/local
rm -rf "$out/classes"
mkdir -p "$out"/{classes,lib/arm64-v8a}
python3 codec/build.py ndk
cp out/codec/ndk/libcontainer_gles2_host.so "$out/lib/arm64-v8a/"
cp "$ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$out/lib/arm64-v8a/"
"$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android35-clang" \
    -std=c11 -O2 -Wall -Wextra -Werror -Iguest -fPIC -shared -Wl,-z,defs \
    -DAC_LOCAL_SF -DSHIM_LIB -DSHIM_PRIVATE_DEV ../path-trap/loader-shim/loader_shim.c \
    tests/local_sf/launch.c tests/local_sf/inherited_art.c tests/local_sf/app_render.c tests/local_sf/host_dns.c tests/local_sf/properties.c tests/render_host.c tests/phone/direct.c guest/frame_protocol.c jni/linear_buffer.c jni/render_executor.c \
    -L"$out/lib/arm64-v8a" -lcontainer_gles2_host -landroid -llog -lEGL -lGLESv2 -o "$out/lib/arm64-v8a/liblocalsf.so"
"$bt/aapt2" link -o "$out/base.apk" --manifest tests/local_sf/AndroidManifest.xml -I "$jar"
javac --release 11 -classpath "$jar" -d "$out/classes" tests/local_sf/{HomeActivity,MainActivity,GuestSession,GuestInputView,GuestFiles,SystemBoot,ImeCheck,HostNetwork}.java tests/local_sf/input/ImeProtocol.java tests/local_sf/network/NetworkSnapshot.java
"$bt/d8" -JXmx384m --min-api 30 --lib "$jar" --output "$out" "$out"/classes/io/androidcontainer/{localsf,input,network}/*.class
(cd "$out" && zip -q base.apk classes.dex lib/arm64-v8a/*.so)
"$bt/zipalign" -f 4 "$out/base.apk" "$out/aligned.apk"
if [ ! -f out/debug.keystore ]; then
    keytool -genkeypair -noprompt -keystore out/debug.keystore -storepass android \
        -keypass android -alias androiddebugkey -dname CN=AndroidDebug -keyalg RSA -validity 10000
fi
"$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
    --out "$out/localsf.apk" "$out/aligned.apk"
"$bt/apksigner" verify "$out/localsf.apk"
# Compile and sign the guest separately. Its DEX never enters the host APK.
sketch=$out/sketch
mkdir -p "$sketch/classes"
"$bt/aapt2" link -o "$sketch/base.apk" --manifest tests/local_sf/sketch/AndroidManifest.xml -I "$jar"
javac --release 11 -classpath "$jar" -d "$sketch/classes" tests/local_sf/sketch/Sketch.java
"$bt/d8" -JXmx384m --min-api 30 --lib "$jar" --output "$sketch" "$sketch"/classes/io/androidcontainer/sketch/*.class
(cd "$sketch" && zip -q -0 base.apk classes.dex)
"$bt/zipalign" -f 4 "$sketch/base.apk" "$sketch/aligned.apk"
"$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
    --out "$out/sketch.apk" "$sketch/aligned.apk"
"$bt/apksigner" verify "$out/sketch.apk"
bash tests/local_sf/build_activity.sh

# Bundle only our example APKs. The system is staged separately; never ship
# the obsolete reference-image demo as a second hidden runtime.
if [ "${1:-}" = --bundle ]; then
    mkdir -p "$out/assets"
    cp "$out/runner.apk" "$out/calculator.apk" "$out/assets/"
    (cd "$out" && zip -q -0 base.apk assets/{runner.apk,calculator.apk})
    "$bt/zipalign" -f 4 "$out/base.apk" "$out/aligned.apk"
    "$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
        --out "$out/container.apk" "$out/aligned.apk"
    "$bt/apksigner" verify "$out/container.apk"
fi

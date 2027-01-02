#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
sdk=${ANDROID_HOME:-/usr/local/android-sdk}
bt=$sdk/build-tools/35.0.1
jar=$sdk/platforms/android-35/android.jar
out=$PWD/out/local
build() {
    local src=tests/local_sf/$1 dir=$out/$1
    rm -rf "$dir/classes"
    mkdir -p "$dir/classes"
    local res=() java=() dex=()
    if [ -d "$src/res" ]; then
        "$bt/aapt2" compile --dir "$src/res" -o "$dir/res.zip"
        res=(--java "$dir" "$dir/res.zip")
        java=("$dir/io/androidcontainer/$1/R.java")
    fi
    if [ "$1" = ime ]; then java+=(tests/local_sf/input/ImeProtocol.java); fi
    if [ "$1" = recents ]; then
        mkdir -p "$dir/generated"
        "$bt/aidl" -p"$sdk/platforms/android-35/framework.aidl" -I"$src/aidl" -o"$dir/generated" \
            "$src/aidl/com/android/systemui/shared/recents/IOverviewProxy.aidl"
        java+=("$dir/generated/com/android/systemui/shared/recents/IOverviewProxy.java")
    fi
    "$bt/aapt2" link -o "$dir/base.apk" --manifest "$src/AndroidManifest.xml" -I "$jar" "${res[@]}"
    javac --release 11 -classpath "$jar" -d "$dir/classes" "$src"/*.java "${java[@]}"
    if [ "$1" = recents ]; then
        dex=("$dir"/classes/com/android/systemui/shared/recents/*.class "$dir"/classes/com/android/quickstep/*.class)
    fi
    "$bt/d8" -JXmx384m --min-api 30 --lib "$jar" --output "$dir" "$dir"/classes/io/androidcontainer/*/*.class "${dex[@]}"
    (cd "$dir" && zip -q -0 base.apk classes.dex)
    "$bt/zipalign" -f 4 "$dir/base.apk" "$dir/aligned.apk"
    "$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
        --out "$out/$2.apk" "$dir/aligned.apk"
    "$bt/apksigner" verify "$out/$2.apk"
}
case ${1:-all} in
    all) build calculator calculator; build activity runner; build home home; build ime ime; build recents recents ;;
    runner) build activity runner ;;
    calculator) build calculator calculator ;;
    home) build home home ;;
    ime) build ime ime ;;
    recents) build recents recents ;;
    *) exit 2 ;;
esac

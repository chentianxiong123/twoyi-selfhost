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
    local res=() java=()
    if [ -d "$src/res" ]; then
        "$bt/aapt2" compile --dir "$src/res" -o "$dir/res.zip"
        res=(--java "$dir" "$dir/res.zip")
        java=("$dir/io/androidcontainer/$1/R.java")
    fi
    if [ "$1" = ime ]; then java+=(tests/local_sf/input/ImeProtocol.java); fi
    "$bt/aapt2" link -o "$dir/base.apk" --manifest "$src/AndroidManifest.xml" -I "$jar" "${res[@]}"
    javac --release 11 -classpath "$jar" -d "$dir/classes" "$src"/*.java "${java[@]}"
    "$bt/d8" --min-api 30 --lib "$jar" --output "$dir" "$dir"/classes/io/androidcontainer/*/*.class
    (cd "$dir" && zip -q -0 base.apk classes.dex)
    "$bt/zipalign" -f 4 "$dir/base.apk" "$dir/aligned.apk"
    "$bt/apksigner" sign --ks out/debug.keystore --ks-pass pass:android --key-pass pass:android \
        --out "$out/$2.apk" "$dir/aligned.apk"
    "$bt/apksigner" verify "$out/$2.apk"
}
case ${1:-all} in
    all) build calculator calculator; build activity runner; build home home; build ime ime ;;
    runner) build activity runner ;;
    calculator) build calculator calculator ;;
    home) build home home ;;
    ime) build ime ime ;;
    *) exit 2 ;;
esac

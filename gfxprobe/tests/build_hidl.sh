#!/bin/bash
# Build only the offline Android 13 client, never linked into the APK.
set -eu
root=$(realpath "${1:?pass the extracted Android 13 root}")
cd "$(dirname "$0")/.."
python3 tests/fetch_vndk.py
cache=${XDG_CACHE_HOME:-$HOME/.cache}/android-container
inc=$cache/vndk33/arm64/include
ndk=${ANDROID_NDK_HOME:-/usr/local/android-sdk/ndk/28.2.13676358}
cc=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang
mkdir -p out
headers=()
for dir in "$inc"/{system/{core/{libutils,libcutils,libsystem},libbase,libhidl/{base,transport},libhwbinder,libfmq},hardware/libhardware,frameworks/native/libs/{nativebase,nativewindow}}/include \
    "$inc"/system/logging/liblog/include_vndk \
    "$inc"/generated-headers/system/libhidl/transport/{base,manager}/1.0/*/gen \
    "$inc"/generated-headers/hardware/interfaces/graphics/{common/1.0,mapper/2.0,allocator/2.0}/*/gen \
    "$cache"/vndk30/arm64/include/generated-headers/hardware/interfaces/graphics/composer/2.1/*/gen; do
    test -d "$dir" || { echo "Missing VNDK headers: $dir" >&2; exit 1; }
    headers+=(-isystem "$dir")
done
flags=(-O2 -Wall -Wextra -Werror -Iguest "${headers[@]}")
"$cc" -std=c11 -O2 -Wall -Wextra -Werror -Iguest/platform -isystem "$(sh hwc-headers.sh)" \
    -fPIC -shared -fvisibility=hidden -Wl,-z,defs -Wl,-soname,hwcomposer.container.so \
    guest/composer.c guest/client_target.c guest/frame_protocol.c -o out/hwcomposer.container.so
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    -isystem "$inc/system/libfmq/base" "${flags[@]}" tests/hidl_client.cpp \
    -L"$root/system/lib64" -l:android.hardware.graphics.composer@2.1.so \
    -l:android.hardware.graphics.allocator@2.0.so -l:android.hardware.graphics.mapper@2.0.so \
    -lhidlbase -lfmq -lutils -lcutils -llog -lbase -lc++ -o out/hidl-client
for mode in container offline; do
    extra=()
    if [ "$mode" = offline ]; then extra=(-DAC_OFFLINE_SHM); fi
    "$cc" -std=c11 "${flags[@]}" "${extra[@]}" -fvisibility=hidden -fPIC -shared -Wl,-z,defs \
        guest/gralloc.c guest/frame_protocol.c -L"$root/system/lib64" -lcutils -o "out/gralloc.$mode.so"
done
cc -std=c11 -Wall -Wextra -Werror -Iguest tests/hidl_peer.c guest/frame_protocol.c -o out/hidl-peer

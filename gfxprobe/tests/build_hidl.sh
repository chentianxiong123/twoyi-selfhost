#!/bin/bash
# Build Android 13 container native components against pinned public libraries.
set -eu
if [ "$#" -gt 1 ]; then echo "usage: $0 [ignored-legacy-root]" >&2; exit 2; fi
if [ "$#" -eq 1 ]; then echo 'Ignoring legacy sample root; using pinned public link inputs' >&2; fi
cd "$(dirname "$0")/.."
python3 tests/local_sf/native_link_inputs.py
root=$PWD/out/public-native/link-root
python3 tests/fetch_vndk.py
cache=${XDG_CACHE_HOME:-$HOME/.cache}/android-container
inc=$cache/vndk33/arm64/include
ndk=${ANDROID_NDK_HOME:-/usr/local/android-sdk/ndk/28.2.13676358}
cc=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang
mkdir -p out
# Android 13's InlineStdAllocator predates libc++'s mandatory allocator rebind.
# Add the nested type to an out-of-tree header without changing its object layout.
mkdir -p out/compat/ui
sed '/typedef T value_type;/a\    template<class U> struct rebind { using other = InlineStdAllocator<U, SIZE>; };' \
    "$inc/frameworks/native/libs/ui/include/ui/FatVector.h" > out/compat/ui/FatVector.h
headers=(-isystem out/compat -isystem "$cache/native13")
for dir in "$inc"/{system/{core/{libutils,libcutils,libsystem},libbase,libhidl/{base,transport,transport/token/1.0/utils},libhwbinder,libfmq},hardware/libhardware,frameworks/native/libs/{nativebase,nativewindow,gui,ui,math,binder,arect}}/include \
    "$inc"/generated-headers/frameworks/native/libs/gui/libgui/android_vendor.33_arm64_armv8-a_shared/gen/aidl \
    "$inc"/generated-headers/frameworks/native/libs/gui/libgui_window_info_static/android_vendor.33_arm64*/gen/aidl \
    "$inc"/generated-headers/frameworks/native/libs/gui/libgui_aidl_static/android_vendor.33_arm64_armv8-a_static/gen/aidl \
    "$inc"/generated-headers/hardware/interfaces/media/1.0/*/gen \
    "$inc"/generated-headers/hardware/interfaces/configstore/1.{0,1}/*/gen \
    "$inc"/generated-headers/hardware/interfaces/graphics/common/aidl/*-V3-ndk-source/gen/include \
    "$inc"/frameworks/native/libs/binder/ndk/include_cpp \
    "$inc"/system/logging/liblog/include_vndk \
    "$inc"/generated-headers/system/libhidl/transport/manager/1.{1,2}/*/gen \
    "$inc"/generated-headers/system/libhidl/transport/{base,manager,token}/1.0/*/gen \
    "$inc"/generated-headers/hardware/interfaces/graphics/{common/1.{0,1,2},bufferqueue/{1,2}.0,mapper/2.0,allocator/2.0}/*/gen \
    "$cache"/vndk30/arm64/include/generated-headers/hardware/interfaces/graphics/composer/2.1/*/gen \
    "$cache"/vndk30/arm64/include/generated-headers/hardware/interfaces/sensors/1.0/*/gen; do
    test -d "$dir" || { echo "Missing VNDK headers: $dir" >&2; exit 1; }
    headers+=(-isystem "$dir")
done
flags=(-isystem "$inc/system/libfmq/base" -O2 -Wall -Wextra -Werror -Iguest "${headers[@]}")
python3 binder/build.py ndk
python3 binder/vndk.py
python3 binder/build_platform.py
python3 tests/local_sf/build_reader.py
"$cc" -std=c11 -O2 -Wall -Wextra -Werror -fPIC -shared -Wl,-z,defs -Wl,-z,global \
    -Wl,-soname,libcontainer_dns.so -Wl,--version-script=tests/local_sf/dns_exports.map \
    tests/local_sf/dns_guest.c tests/local_sf/dns_exports.c -ldl -o out/libcontainer_dns.so
"$cc" -std=c11 -O2 -Wall -Wextra -Werror -fPIC -shared -fvisibility=hidden -Wl,-z,defs \
    -Wl,-soname,libalarm_jni.so tests/local_sf/server/alarm.c -o out/libalarm_jni.so
"$cc" -std=c11 -O2 -Wall -Wextra -Werror -Iguest/platform -isystem "$(sh hwc-headers.sh)" \
    -fPIC -shared -fvisibility=hidden -Wl,-z,defs -Wl,-soname,hwcomposer.container.so \
    guest/composer.c guest/client_target.c guest/frame_protocol.c -o out/hwcomposer.hidl.so
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    "${flags[@]}" tests/local_sf/hwregistry.cpp -Lout/binder/ndk -lcontainer_binder -Lout/binder/vndk33 -L"$root/system/lib64" -lhidlbase -lutils -lc++ -o out/container-hwregistry
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    "${flags[@]}" tests/local_sf/configstore.cpp -Lout/binder/vndk33 -L"$root/apex/com.android.vndk.v33/lib64" \
    -l:android.hardware.configstore@1.1.so -l:android.hardware.configstore@1.0.so -lhidlbase -lutils -lc++ -o out/container-configstore
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    "${flags[@]}" -isystem "$inc/generated-headers/frameworks/native/libs/binder/libbinder/android_vendor.33_arm64_armv8-a_shared/gen/aidl" \
    tests/local_sf/registry.cpp tests/local_sf/hwobserver.cpp tests/local_sf/binder_identity.cpp -Wl,--export-dynamic-symbol=recvmsg -Wl,--export-dynamic-symbol=recvmmsg -Lout/binder/ndk -Wl,--no-as-needed -lcontainer_binder -Wl,--as-needed -Lout/binder/platform33 -L"$root/system/lib64" -lbinder out/binder/vndk33/libhidlbase.so -l:android.hardware.configstore@1.1.so -lutils -lc++ -o out/sf-registry
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    "${flags[@]}" -isystem "$inc/system/libfmq/base" -fPIC -shared -Wl,-z,defs -Wl,-soname,libcontainer_server.so \
    tests/local_sf/server/identity.cpp tests/local_sf/server/zygote.cpp tests/local_sf/server/input.cpp \
    tests/local_sf/server/power.cpp -Lout/binder/platform33 -L"$root/system/lib64" -lbinder out/binder/vndk33/libhidlbase.so \
    -l:android.hardware.sensors@1.0.so -landroid_runtime -lutils -llog -lc++ -o out/libcontainer_server.so
"$cc++" -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    "${flags[@]}" tests/local_sf/server/zygote_main.cpp -Lout -Wl,--no-as-needed -lcontainer_dns -Wl,--as-needed -Lout/binder/platform33 -L"$root/system/lib64" \
    -landroid_runtime -lbinder -lutils -lc++ -o out/container-zygote
for client in hidl_client sf_scene; do
"$cc++" -include ui/FatVector.h -std=c++17 -fno-exceptions -fno-rtti -DPAGE_SIZE=4096 -D__ndk1=__1 '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' -nostdlib++ \
    -isystem "$inc/system/libfmq/base" "${flags[@]}" "tests/$client.cpp" \
    -Lout/binder/platform33 -L"$root/system/lib64" -l:android.hardware.graphics.composer@2.1.so \
    -l:android.hardware.graphics.allocator@2.0.so -l:android.hardware.graphics.mapper@2.0.so \
    -lgui -lbinder -lui -lmediandk -lnativewindow -lhidlbase -lfmq -lutils -lcutils -llog -lbase -lc++ -o "out/${client/_/-}"
done
for mode in container offline window; do
    extra=()
    if [ "$mode" = offline ]; then extra=(-DAC_OFFLINE_SHM); fi
    if [ "$mode" = window ]; then extra=(-DAC_OFFLINE_SHM -DAC_LOCAL_WINDOW); fi
    "$cc" -std=c11 "${flags[@]}" "${extra[@]}" -fvisibility=hidden -fPIC -shared -Wl,-z,defs \
        guest/gralloc.c guest/frame_protocol.c -L"$root/system/lib64" -lcutils -o "out/gralloc.$mode.so"
done
cc -std=c11 -Wall -Wextra -Werror -Iguest tests/hidl_peer.c guest/frame_protocol.c -o out/hidl-peer

"$cc" -std=c11 "${flags[@]}" -fPIC -shared -Wl,-z,defs -Wl,-Bsymbolic \
    guest/render_driver.c guest/frame_protocol.c -o out/libGLES_sf.so
python3 codec/build.py ndk
python3 codec/tools/gen_vendor_dispatch.py "$ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include" out/egl_dispatch.c
"$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -fPIC -shared -Wl,-z,defs -Wl,-Bsymbolic \
    out/egl_dispatch.c -ldl -o out/libGLES_container.so
cc -std=c11 -Wall -Wextra -Werror -Iguest tests/render_host.c jni/render_executor.c -lEGL -lGLESv2 -o out/render-host

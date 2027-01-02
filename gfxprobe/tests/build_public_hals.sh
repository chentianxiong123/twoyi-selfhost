#!/bin/bash
# Build the four Android 13 graphics HIDL passthrough entry points from the
# public hardware/interfaces tree.  The wrappers load this project's gralloc
# and HWC modules at runtime; they do not contain a vendor graphics backend.
set -euo pipefail

APP=$(cd "$(dirname "$0")/.." && pwd)
OUT="$APP/out/public-hals"
ROOT="$OUT/link-root"
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/android-container
COMMIT=91fa300c9e17925cd9e6a422f2590eb475d695a0
SRC="$CACHE/hardware-interfaces-$COMMIT"
NDK=${ANDROID_NDK_HOME:-/usr/local/android-sdk/ndk/28.2.13676358}
BIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
BASE="$CACHE/vndk33/arm64/include"
BASE30="$CACHE/vndk30/arm64/include"

if [ ! -d "$SRC/.git" ]; then
    mkdir -p "$CACHE"
    git clone --filter=blob:none --no-checkout --branch lineage-20.0 \
        https://github.com/LineageOS/android_hardware_interfaces.git "$SRC"
    git -C "$SRC" sparse-checkout set \
        graphics/allocator/2.0 graphics/mapper/2.0 graphics/composer/2.1
    git -C "$SRC" checkout --detach "$COMMIT"
fi
test "$(git -C "$SRC" rev-parse HEAD)" = "$COMMIT"
python3 "$APP/tests/fetch_vndk.py"
mkdir -p "$OUT"
# Use the same pinned public native inputs selected by the system packer.
# No reference-image directory participates in linking these wrappers.
python3 - "$APP" "$ROOT" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0, str(Path(sys.argv[1]) / 'tests/local_sf'))
sys.path.insert(0, str(Path(sys.argv[1]) / 'binder'))
import framework33
import runtime33
import vndk
root = Path(sys.argv[2])
framework, runtime = framework33.prepare(), runtime33.prepare()
files = {path: framework / path for path in framework33.PATHS}
files.update({path: runtime / source for path, source in runtime33.PATHS.items()})
# Link against the pinned public ABI, before the packer's driver-import
# adaptation (which adds project symbols resolved by libcontainer_binder).
files.update({
    'apex/com.android.vndk.v33/lib64/' + Path(name).name: vndk.fetch(name)
    for name in vndk.INPUTS if name.endswith('.so')
})
for name, source in files.items():
    if not name.endswith('.so'):
        continue
    target = root / name
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_symlink():
        target.unlink()
    target.symlink_to(source)
PY

inc=(
    -isystem "$SRC/graphics/allocator/2.0/utils/hal/include"
    -isystem "$SRC/graphics/allocator/2.0/utils/passthrough/include"
    -isystem "$SRC/graphics/mapper/2.0/utils/hal/include"
    -isystem "$SRC/graphics/mapper/2.0/utils/passthrough/include"
    -isystem "$SRC/graphics/composer/2.1/utils/hal/include"
    -isystem "$SRC/graphics/composer/2.1/utils/passthrough/include"
    -isystem "$SRC/graphics/composer/2.1/utils/command-buffer/include"
    -isystem "$SRC/graphics/composer/2.1/utils/resources/include"
    -isystem "$SRC/graphics/composer/2.1/utils/hwc2on1adapter/include"
    -isystem "$SRC/graphics/composer/2.1/utils/hwc2onfbadapter/include"
)
for d in \
    system/core/libutils/include system/core/libcutils/include system/core/libsystem/include \
    system/libbase/include system/libhidl/base/include system/libhidl/transport/include \
    system/libhwbinder/include system/libfmq/base system/libfmq/include \
    hardware/libhardware/include system/logging/liblog/include_vndk system/core/libsync/include \
    frameworks/native/libs/binder/include; do
    inc+=( -isystem "$BASE/$d" )
done
for sub in \
    system/libhidl/transport/base/1.0 system/libhidl/transport/manager/1.0 \
    hardware/interfaces/graphics/common/1.0 hardware/interfaces/graphics/common/1.1 \
    hardware/interfaces/graphics/common/1.2 hardware/interfaces/graphics/mapper/2.0 \
    hardware/interfaces/graphics/mapper/3.0 hardware/interfaces/graphics/mapper/4.0 \
    hardware/interfaces/graphics/allocator/2.0; do
    generated=$(find "$BASE/generated-headers/$sub" -mindepth 1 -maxdepth 1 -type d | head -1)
    test -d "$generated/gen"
    inc+=( -isystem "$generated/gen" )
done
generated=$(find "$BASE30/generated-headers/hardware/interfaces/graphics/composer/2.1" \
    -mindepth 1 -maxdepth 1 -type d | head -1)
test -d "$generated/gen"
inc+=( -isystem "$generated/gen" )

common=(--target=aarch64-linux-android33 -std=c++17 -O2 -fno-rtti -fno-exceptions
    -D__ndk1=__1 -nostdlib++ -DPAGE_SIZE=4096
    '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()' "${inc[@]}" -fPIC -Wl,-z,defs)
libs=( -L"$ROOT/system/lib64" -L"$ROOT/vendor/lib64"
    -L"$ROOT/apex/com.android.vndk.v33/lib64" )

"$BIN/clang++" "${common[@]}" -shared \
    "$SRC/graphics/allocator/2.0/default/passthrough.cpp" "${libs[@]}" \
    -l:android.hardware.graphics.allocator@2.0.so -l:libhidlbase.so -l:libutils.so \
    -l:liblog.so -l:libcutils.so -l:libhardware.so -l:libc++.so \
    -o "$OUT/android.hardware.graphics.allocator@2.0-impl.so"

"$BIN/clang++" "${common[@]}" -shared \
    "$SRC/graphics/mapper/2.0/default/passthrough.cpp" "${libs[@]}" \
    -l:android.hardware.graphics.mapper@2.0.so -l:libhidlbase.so -l:libutils.so \
    -l:liblog.so -l:libcutils.so -l:libhardware.so -l:libsync.so -l:libc++.so \
    -o "$OUT/android.hardware.graphics.mapper@2.0-impl-2.1.so"

"$BIN/clang++" "${common[@]}" \
    "$SRC/graphics/allocator/2.0/default/service.cpp" "${libs[@]}" \
    -l:android.hardware.graphics.allocator@2.0.so -l:libhidlbase.so -l:libutils.so \
    -l:liblog.so -l:libc++.so -o "$OUT/android.hardware.graphics.allocator@2.0-service"

"$BIN/clang++" "${common[@]}" \
    "$SRC/graphics/composer/2.1/default/service.cpp" \
    "$SRC/graphics/composer/2.1/utils/hwc2on1adapter/HWC2On1Adapter.cpp" \
    "$SRC/graphics/composer/2.1/utils/hwc2on1adapter/MiniFence.cpp" \
    "$SRC/graphics/composer/2.1/utils/hwc2onfbadapter/HWC2OnFbAdapter.cpp" "${libs[@]}" \
    -Wl,--no-as-needed -l:android.hardware.graphics.composer@2.1.so \
    -l:android.hardware.graphics.composer@2.1-resources.so \
    -l:android.hardware.graphics.mapper@2.0.so -l:android.hardware.graphics.mapper@3.0.so \
    -l:android.hardware.graphics.mapper@4.0.so -Wl,--as-needed \
    -l:libbase.so -l:libbinder.so -l:libcutils.so -l:libfmq.so -l:libhardware.so \
    -l:libhidlbase.so -l:liblog.so -l:libsync.so -l:libutils.so -l:libc++.so \
    -o "$OUT/android.hardware.graphics.composer@2.1-service"

outputs=(
    "$OUT/android.hardware.graphics.allocator@2.0-service"
    "$OUT/android.hardware.graphics.composer@2.1-service"
    "$OUT/android.hardware.graphics.allocator@2.0-impl.so"
    "$OUT/android.hardware.graphics.mapper@2.0-impl-2.1.so"
)
"$BIN/llvm-strip" "${outputs[@]}"
for f in "${outputs[@]}"; do
    readelf -hW "$f" | grep -q 'Machine:.*AArch64'
    readelf -lW "$f" | grep -q 'Requesting program interpreter: /system/bin/linker64' || true
done
sha256sum "${outputs[@]}" > "$OUT/SHA256SUMS"
printf 'public HALs built from %s\n' "$COMMIT"
ls -l "$OUT"

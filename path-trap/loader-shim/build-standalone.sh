#!/bin/sh
# Build the standalone musl-static loader_shim: an ET_EXEC binary that can be
# invoked directly as `./loader_shim --root $R <cmd>` from inside the app data
# dir. This is NOT the APK build: there the shim is a .so loaded at an address
# picked by the dynamic loader, so it never collides with guests.
#
# -Ttext-segment=0x10000000 is mandatory here. elf_load() maps ET_EXEC guests
# with MAP_FIXED at their min_v; musl-static guests use 0x400000, and a shim
# linked there gets overwritten by its own guest -> SIGSEGV 139, empty report.
#
# Usage: MUSL_ROOT=/tmp/musl ./build-standalone.sh [output]
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
MUSL_ROOT=${MUSL_ROOT:-/tmp/musl}
OUT=${1:-$here/loader_shim_standalone_aarch64}
CC=${CC:-clang}
LD=${LD:-/usr/bin/aarch64-linux-gnu-ld}

if [ ! -f "$MUSL_ROOT/usr/lib/libc.a" ]; then
    echo "build-standalone: $MUSL_ROOT/usr/lib/libc.a not found; set MUSL_ROOT" >&2
    exit 1
fi
M=$MUSL_ROOT/usr/lib
RES=$($CC -print-resource-dir)
LIBGCC=$(aarch64-linux-gnu-gcc -print-libgcc-file-name)
OBJ=$(mktemp /tmp/loader_shim_XXXXXX.o)
trap 'rm -f "$OBJ"' EXIT

$CC --target=aarch64-linux-musl --sysroot="$MUSL_ROOT" \
    -nostdinc -isystem "$MUSL_ROOT/usr/include" -isystem "$RES/include" \
    -idirafter /usr/aarch64-linux-gnu/include \
    -static -O2 -fPIE -c "$here/loader_shim.c" -o "$OBJ"

$CC --target=aarch64-linux-musl -nostdlib -static --ld-path="$LD" \
    -Wl,-e,_start -Wl,-Ttext-segment=0x10000000 \
    "$M/crt1.o" "$M/crti.o" "$OBJ" "$M/libc.a" "$LIBGCC" "$M/crtn.o" -o "$OUT"
chmod 755 "$OUT"

# Guard: a PIE/ET_DYN or a 0x400000 image here means the guest will stomp us.
if command -v readelf >/dev/null 2>&1; then
    type=$(LC_ALL=C readelf -h "$OUT" | sed -n 's/^ *Type: *//p')
    first=$(LC_ALL=C readelf -l "$OUT" | sed -n '/^ *LOAD/{p;q;}')
    echo "  type=$type"
    echo "  $first"
    case "$type" in
    EXEC*) ;;
    *) echo "build-standalone: ERROR type=$type, guests need an EXEC image" >&2; exit 1 ;;
    esac
    case "$first" in
    *10000000*) ;;
    *) echo "build-standalone: ERROR first LOAD not at 0x10000000: $first" >&2; exit 1 ;;
    esac
fi
echo "build-standalone: $OUT"

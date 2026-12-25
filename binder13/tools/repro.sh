#!/bin/sh
# binder13/tools/repro.sh -- rebuild and re-run every probe; prints to stdout.
# Requires: aarch64-linux-gnu-gcc-14 (or aarch64-linux-gnu-gcc), qemu-aarch64-static,
#           bwrap, python3, and (optional) a kernel UAPI header for the ABI check.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SRC=${SRC:-$HERE/../diagnostic/binder_probe.c}
UAPI_SRC=${UAPI_SRC:-$HERE/uapi_check.c}
WORK=${BINDER13_WORK:-/tmp/binder13-repro.$$}
mkdir -p "$WORK"
ARM_CC=${ARM_CC:-aarch64-linux-gnu-gcc-14}
QEMU=${QEMU:-qemu-aarch64-static}
if ! command -v "$QEMU" >/dev/null && [ -x "$HOME/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64" ]; then
    QEMU="$HOME/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64"
fi
echo "qemu=$QEMU (version: $("$QEMU" --version 2>/dev/null | head -1))"
if [ -n "${PREBUILT:-}" ]; then
    cp "$PREBUILT" "$WORK/binder_probe.arm64"
    echo "using PREBUILT=$PREBUILT"
    echo "prebuilt sha256: $(sha256sum "$WORK/binder_probe.arm64")"
else
    command -v "$ARM_CC" >/dev/null || ARM_CC=aarch64-linux-gnu-gcc
    echo "workdir=$WORK"
    echo "arm-cc=$ARM_CC"
    "$ARM_CC" -O2 -static -Wall -Wextra -Wno-comment -o "$WORK/binder_probe.arm64" "$SRC"
fi
if [ -n "${X86PREBUILT:-}" ]; then
    cp "$X86PREBUILT" "$WORK/binder_probe.x86_64"
    echo "using X86PREBUILT=$X86PREBUILT"
    echo "prebuilt sha256: $(sha256sum "$WORK/binder_probe.x86_64")"
else
    gcc -O2 -Wall -Wextra -o "$WORK/binder_probe.x86_64" "$SRC"
fi
gcc -O2 -Wall -Wextra -o "$WORK/uapi_check" "$UAPI_SRC"
echo "== ELF =="
file "$WORK/binder_probe.arm64" || true
echo "sha256=$(sha256sum "$WORK/binder_probe.arm64")"
echo
echo "== ABI constants: probe (arm64, qemu) vs kernel uapi (x86_64 host) =="
"$QEMU" "$WORK/binder_probe.arm64" --consts | tee "$WORK/abi.arm64"
"$WORK/uapi_check" | tee "$WORK/abi.host"
diff "$WORK/abi.arm64" "$WORK/abi.host" && echo "ABI_MATCH=yes" || echo "ABI_MATCH=no"
echo
echo "== host view (x86_64 native) =="
for p in /dev/binder /dev/vndbinder /dev/hwbinder /dev/vbinder \
         /dev/binderfs/binder /dev/anbox-binder /dev/anbox-hwbinder /dev/anbox-vndbinder; do
    "$WORK/binder_probe.x86_64" "$p" open-only || true
done
echo
echo "== host view (arm64 binary under qemu-user, syscalls pass through) =="
for p in /dev/binder /dev/vndbinder /dev/hwbinder /dev/vbinder \
         /dev/binderfs/binder /dev/anbox-binder /dev/anbox-hwbinder /dev/anbox-vndbinder; do
    "$QEMU" "$WORK/binder_probe.arm64" "$p" open-only || true
done
echo
echo "== minimal-/dev bwrap view (mirrors QEMU/bwrap slice: no binder anywhere; /dev is empty tmpfs) =="
for p in /dev/binder /dev/vndbinder /dev/hwbinder /dev/vbinder; do
    bwrap --unshare-all --uid 0 --gid 0 --tmpfs /dev --proc /proc \
          --ro-bind / / \
          "$QEMU" "$WORK/binder_probe.arm64" "$p" open-only || true
done
echo
echo "== guest-image view: erofs_out has EMPTY dev/vbinder and dev/hwbinder DIRECTORIES =="
EROFS=${EROFS:-$HOME/twoyi-work/extract/ios/erofs_out}
if [ -d "$EROFS/dev" ]; then
    Q="$QEMU"
    for p in vbinder hwbinder; do
        echo "-- $p (direct open of the path in the extracted guest image) --"
        ls -ld "$EROFS/dev/$p" || true
        "$Q" "$WORK/binder_probe.arm64" "$EROFS/dev/$p" open-only || true
    done
else
    echo "erofs dev dir not found at $EROFS/dev (set EROFS=...); skipped"
fi
echo
echo "== exit codes: 3=open failed, 4=BINDER_VERSION failed, 6=mmap failed, 0=reached payload =="

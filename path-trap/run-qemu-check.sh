#!/bin/sh
set -eu
root="$(mktemp -d "$(pwd)/fixture.XXXXXX")"
trap 'rm -rf "$root"' EXIT HUP INT TERM
mkdir -p "$root/system/etc"
printf 'guest-root\n' > "$root/system/etc/marker"
ln -s /system/etc/marker "$root/absolute-link"
qemu-aarch64 -strace ./path_trap.aarch64 "$root"

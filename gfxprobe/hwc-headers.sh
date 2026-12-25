#!/bin/sh
# Android 13 libhardware is a platform API, absent from the NDK. Keep the
# original headers outside the checkout. HWC_INCLUDE can point at an offline tree.
set -eu
revision=0eb202d7ebd7d2410eb2f62c908c0341964a4829
inc=${HWC_INCLUDE:-${XDG_CACHE_HOME:-$HOME/.cache}/android-container/libhardware-$revision/include}
mkdir -p "$inc/hardware"
fetch() {
    path="$inc/hardware/$1"
    if [ ! -f "$path" ]; then
        tmp=$(mktemp "$inc/hardware/.header.XXXXXX")
        trap 'rm -f "$tmp"' EXIT
        curl -fsSL --max-time 30 "https://raw.githubusercontent.com/LineageOS/android_hardware_libhardware/$revision/include/hardware/$1" -o "$tmp"
        printf '%s  %s\n' "$2" "$tmp" | sha256sum -c --quiet
        mv "$tmp" "$path"
        trap - EXIT
    fi
    printf '%s  %s\n' "$2" "$path" | sha256sum -c --quiet
}
fetch hardware.h 05cc2f0108d6c87e36384380559943d34acd104e3c2ade9aeba4415cfb23aee8
fetch fb.h 2b23a40596f20c85d59dda0bd68869be87019043f99f6360a0bcc2814353870f
fetch gralloc.h bd4610235a828b30c8d850be07e51375744ba2f6133f16cd7e10d7fe618806e6
fetch hwcomposer_defs.h 208a16a9c4ab9e7b2dd9afe85c27cdd86d59ec01d3cec4180cbd6fb7135a5df3
fetch hwcomposer2.h b9692465ab7cf6991841a60b90cccbd32fe534ca93f48721d665f8a0f3d47260
printf '%s\n' "$inc"

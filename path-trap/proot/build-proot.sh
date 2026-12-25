#!/bin/sh
# build-proot.sh — 交叉编译 proot (musl static, aarch64) 供 Android app 域直跑
#
#   MUSL_ROOT=/tmp/musl ./build-proot.sh [输出路径, 默认 /tmp/build/proot]
#
# 为什么这么写（三条都是实测踩出来的）：
#  1) talloc 2.4.3 的 waf 需要 config.h。我们**不做**交叉 waf（要 cross-answers 文件），
#     而是用本机 gcc 跑一次 `./configure --disable-python` 生成 config.h，
#     再用它交叉编译 talloc.c。talloc 只用到少量 feature 宏，x86 探测结果对 aarch64 成立。
#  2) proot 必须内嵌 loader（loader/loader.c + assembly.S），否则 get_loader_path()
#     指向空 blob → 内核 exec 时 ENOEXEC（Exec format error），连静态 ELF 都起不来。
#     aarch64 的 LOADER_ADDRESS = 0x2000000000（见 src/arch.h），必须显式 -Ttext。
#  3) 链接必须 --ld-path=aarch64-linux-gnu-ld，否则 clang 选 x86 ld →
#     "无法辨认的仿真模式: aarch64linux"。
set -eu
OUT=${1:-/tmp/build/proot}
MUSL_ROOT=${MUSL_ROOT:-/tmp/musl}
SRC=/tmp/proot
TALLOC=/tmp/talloc-2.4.3
LD=/usr/bin/aarch64-linux-gnu-ld
BUILD=/tmp/build
mkdir -p "$BUILD"

CCBASE="clang --target=aarch64-linux-musl --sysroot=$MUSL_ROOT -nostdinc -isystem $MUSL_ROOT/usr/include -isystem $(clang -print-resource-dir)/include -idirafter /usr/aarch64-linux-gnu/include -static -O2 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -D__STDC_WANT_LIB_EXT1__=1"

# ---- 1. 源码 ----
[ -d "$SRC" ] || git clone --depth 1 https://github.com/proot-me/proot.git "$SRC"
if [ ! -d "$TALLOC" ]; then
    curl -sL -o /tmp/talloc.tgz https://download.samba.org/pub/talloc/talloc-2.4.3.tar.gz
    tar -xzf /tmp/talloc.tgz -C /tmp
    ( cd "$TALLOC" && ./configure --prefix=/tmp/talloc-x86 --disable-python >/dev/null 2>&1 )
fi

# ---- 2. build.h（GNUmakefile 由探测结果生成；这里手写）----
cat > "$SRC/src/build.h" <<'EOF'
/* hand-written for the musl aarch64 standalone build */
#ifndef BUILD_H
#define BUILD_H
#define HAVE_PROCESS_VM 1
#define HAVE_SECCOMP_FILTER 1
#endif /* BUILD_H */
EOF

# ---- 3. talloc ----
INC="-I$TALLOC -I$TALLOC/lib/replace -I$TALLOC/bin/default"
$CCBASE $INC -c "$TALLOC/talloc.c" -o "$BUILD/talloc.o"

# ---- 4. loader（内嵌 ELF blob）----
cd "$BUILD"
$CCBASE -I"$SRC/src" -w -fPIC -ffreestanding -nostdlib --ld-path=$LD \
    -Wl,-Ttext=0x2000000000,-z,noexecstack \
    -o loader.elf "$SRC/src/loader/loader.c" "$SRC/src/loader/assembly.S"
$LD -r -b binary loader.elf -o loader_blob.o

# ---- 5. proot 本体 ----
cd "$SRC/src"
OUTD="$BUILD/pobj"; rm -rf "$OUTD"; mkdir -p "$OUTD"
LIST=""
for f in cli/*.c execve/*.c extension/extension.c extension/fake_id0/*.c \
         extension/kompat/*.c extension/link2symlink/*.c extension/portmap/*.c \
         path/*.c ptrace/*.c syscall/*.c tracee/*.c; do
    [ -f "$f" ] || continue
    case "$f" in cli/care.c|loader/*|*/care/*|*/python/*) continue ;; esac
    o="$OUTD/$(echo "$f" | tr '/' '_').o"
    $CCBASE -I. -I"$SRC/src" -I"$SRC/lib/uthash/include" $INC -c "$f" -o "$o"
    LIST="$LIST $o"
done

M="$MUSL_ROOT/usr/lib"
$CCBASE -nostdlib -Wl,-e,_start --ld-path=$LD \
    "$M/crt1.o" "$M/crti.o" $LIST "$BUILD/loader_blob.o" "$BUILD/talloc.o" \
    "$M/libc.a" "$(aarch64-linux-gnu-gcc -print-libgcc-file-name)" "$M/crtn.o" \
    -o "$OUT"

# ---- 6. 自检：必须 EXEC、无 INTERP ----
if ! LC_ALL=C readelf -h "$OUT" | grep -q 'Type:.*EXEC'; then
    echo "ERROR: $OUT is not ET_EXEC (dynamic loader will not be able to run it on device)" >&2
    exit 1
fi
if LC_ALL=C readelf -l "$OUT" | grep -q INTERP; then
    echo "ERROR: $OUT has PT_INTERP; missing -static?" >&2
    exit 1
fi
ls -l "$OUT"

#!/usr/bin/env python3
"""Build a minimal, relocatable Android 13 guest rootfs from the extracted
twoyi 1.5.1 (iOS) system image.

- Starts from toybox + both stock AOSP linkers.
- Recursively follows DT_NEEDED (readelf -d) and resolves guest-absolute
  symlinks *inside* the guest root, never on the host.
- Copies the real files and replaces absolute symlinks with relative ones.
- Emits a manifest (type/size/sha256/link target) and optionally runs QEMU.

Usage (on Debian):
  python3 make_guest13_min.py <extract/ios/erofs_out> <out_dir> [--qemu PATH]
  python3 make_guest13_min.py <extract/ios/erofs_out> <out_dir> --flatten

--flatten materializes every symlink as a real file copy, so the tree can be
shipped as Android APK assets (assets do not preserve symlinks).
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys

DEFAULT_QEMU = os.path.expanduser("~/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64")

# Guest paths we always want.
SEEDS = [
    "/system/bin/toybox",
    "/system/bin/bootstrap/linker64",
    "/apex/com.android.runtime/bin/linker64",
    "/linkerconfig/ld.config.txt",
]
# Guest-absolute symlink aliases we want to keep as aliases, not copies.
ALIASES = [
    ("/system/bin/true", "toybox"),
    ("/system/bin/linker64", "../../apex/com.android.runtime/bin/linker64"),
]


def norm_guest(path):
    """Normalize a guest-absolute path without touching the host."""
    parts = []
    for p in path.split("/"):
        if p in ("", "."):
            continue
        if p == "..":
            if parts:
                parts.pop()
            continue
        parts.append(p)
    return "/" + "/".join(parts)


def resolve_guest(root, guest_path, depth=0):
    """Resolve a guest path within `root`. Return (real_guest_path, chain).

    Absolute symlink targets are re-rooted at the guest root. Returns None if
    the path does not exist or a loop is detected.
    """
    if depth > 40:
        return None
    cur = norm_guest(guest_path)
    chain = [cur]
    seen = set()
    while True:
        if cur in seen:
            return None
        seen.add(cur)
        host = os.path.join(root, cur.lstrip("/"))
        if not os.path.lexists(host):
            return None
        if not os.path.islink(host):
            return cur, chain
        target = os.readlink(host)
        if target.startswith("/"):
            cur = norm_guest(target)
        else:
            cur = norm_guest(os.path.join(os.path.dirname(cur), target))
        chain.append(cur)
        if cur in seen:
            return None
        # loop again


def needed_guest(root, guest_path):
    host = os.path.join(root, guest_path.lstrip("/"))
    try:
        out = subprocess.run(
            ["readelf", "-d", host], capture_output=True, text=True, check=False
        ).stdout
    except FileNotFoundError:
        sys.exit("readelf not found (install binutils)")
    return re.findall(r"\(NEEDED\).*?\[(.*?)\]", out)


def find_needed(root, name):
    candidates = [
        "/system/lib64/" + name,
        "/apex/com.android.runtime/lib64/bionic/" + name,
        "/system/system_ext/lib64/" + name,
        "/system/lib64/" + name,
        "/apex/com.android.i18n/lib64/" + name,
        "/system/lib/" + name,
    ]
    for c in candidates:
        r = resolve_guest(root, c)
        if r:
            return c, r[0]
    return None


def copy_real(root, out, guest_path):
    src = os.path.join(root, guest_path.lstrip("/"))
    dst = os.path.join(out, guest_path.lstrip("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if os.path.exists(dst) and not os.path.islink(dst):
        return
    shutil.copy2(src, dst)


def make_alias(out, alias, target):
    dst = os.path.join(out, alias.lstrip("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if os.path.lexists(dst):
        os.unlink(dst)
    os.symlink(target, dst)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    argv = sys.argv[1:]
    qemu = DEFAULT_QEMU
    flatten = "--flatten" in argv
    argv = [a for a in argv if a != "--flatten"]
    if "--qemu" in argv:
        i = argv.index("--qemu")
        qemu = argv[i + 1]
        del argv[i : i + 2]
    if len(argv) != 2:
        sys.exit(__doc__)
    root, out = os.path.abspath(argv[0]), os.path.abspath(argv[1])
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)

    # last component -> (requested guest path, real guest path)
    requested = {}
    queue = []
    for seed in SEEDS:
        r = resolve_guest(root, seed)
        if not r:
            sys.exit("missing seed: " + seed)
        requested[seed] = r[0]
        queue.append(r[0])
        copy_real(root, out, r[0])

    # Resolve recursively.
    while queue:
        real = queue.pop()
        for name in needed_guest(root, real):
            found = find_needed(root, name)
            if not found:
                sys.exit("missing NEEDED %s for %s" % (name, real))
            req, real2 = found
            if req not in requested:
                requested[req] = real2
                copy_real(root, out, real2)
                queue.append(real2)

    # Turn every requested path into a relative symlink to its real path.
    for req, real in requested.items():
        if req == real:
            continue
        dst = os.path.join(out, req.lstrip("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.lexists(dst):
            os.unlink(dst)
        rel = os.path.relpath(os.path.join(out, real.lstrip("/")), os.path.dirname(dst))
        os.symlink(rel, dst)

    for alias, target in ALIASES:
        make_alias(out, alias, target)

    if flatten:
        total = 0
        for dirpath, dirnames, filenames in os.walk(out):
            for name in filenames:
                p = os.path.join(dirpath, name)
                if os.path.islink(p):
                    tgt = os.path.realpath(p)
                    if not os.path.exists(tgt):
                        sys.exit("dangling symlink in flatten: %s -> %s" % (p, tgt))
                    os.unlink(p)
                    shutil.copy2(tgt, p)
                    total += 1
        print("FLATTENED %d symlinks" % total)

    # Manifest.
    manifest = os.path.join(out + ".manifest")
    lines = []
    total = 0
    for dirpath, dirnames, filenames in os.walk(out):
        dirnames.sort()
        for name in sorted(filenames):
            p = os.path.join(dirpath, name)
            rel = "/" + os.path.relpath(p, out)
            st = os.lstat(p)
            if os.path.islink(p):
                lines.append("L %s -> %s" % (rel, os.readlink(p)))
            else:
                total += st.st_size
                lines.append("F %s %d %s" % (rel, st.st_size, sha256(p)))
    with open(manifest, "w") as f:
        f.write("\n".join(lines) + "\n")

    kind = "F"
    if flatten:
        lines = [l.replace("L ", "F ") for l in lines]
    print("SUMMARY files=%d bytes=%d manifest=%s flatten=%d" % (len(lines), total, manifest, 1 if flatten else 0))
    for line in lines:
        print(line)

    # QEMU smoke test (stock bootstrap linker + toybox true).
    linker = os.path.join(out, "system/bin/bootstrap/linker64")
    true = os.path.join(out, "system/bin/true")
    if os.path.exists(qemu):
        r = subprocess.run([qemu, "-L", out, linker, true])
        print("QEMU_RC=%d" % r.returncode)
        sys.exit(0 if r.returncode == 0 else 1)
    print("QEMU_MISSING=%s" % qemu)


if __name__ == "__main__":
    main()

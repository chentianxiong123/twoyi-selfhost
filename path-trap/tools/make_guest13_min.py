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

--early-init includes init and the services through classpath generation.
With QEMU it only lists their dependencies, never runs init or its services.
--flatten materializes every symlink as a real file copy, so the tree can be
shipped as Android APK assets (assets do not preserve symlinks).
"""
import argparse
import hashlib
import os
from pathlib import Path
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
]
PARTITIONS = ('vendor', 'product', 'system_ext')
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


def resolve_guest(root, guest_path):
    """Follow each component inside the extracted tree, including /vendor."""
    pending = guest_path.split("/")
    parts = []
    chain = [guest_path]
    while pending:
        part = pending.pop(0)
        if part in ("", "."):
            continue
        if part == "..":
            if parts:
                parts.pop()
            continue
        host = os.path.join(root, *parts, part)
        if os.path.islink(host):
            if len(chain) > 40:
                return None
            target = os.readlink(host)
            if target.startswith("/"):
                parts.clear()
            pending = target.split("/") + pending
            chain.append(norm_guest("/".join(parts + pending)))
        elif not os.path.exists(host) or (pending and not os.path.isdir(host)):
            return None
        else:
            parts.append(part)
    return "/" + "/".join(parts), chain


def elf_info(root, guest_path):
    host = os.path.join(root, guest_path.lstrip("/"))
    out = subprocess.check_output(["readelf", "-lWd", host], text=True,
                                  env=dict(os.environ, LC_ALL="C"))
    interp = re.search(r"Requesting program interpreter: ([^\]]+)", out)
    return (interp.group(1) if interp else None,
            re.findall(r"\(NEEDED\).*?\[(.*?)\]", out))


EARLY_BINS = ["/system/bin/" + name for name in
              ("init", "logd", "sh", "cmd", "servicemanager")]
EARLY_BINS.append("/apex/com.android.sdkext/bin/derive_classpath")


def early_configs(root):
    """Read Twoyi's ro.boot.init_rc and its literal imports, plus property inputs."""
    configs = ["/system/build.prop", "/vendor/build.prop", "/product/etc/build.prop",
               "/system_ext/etc/build.prop", "/system/etc/selinux/plat_property_contexts",
               "/vendor/etc/selinux/vendor_property_contexts",
               "/system_ext/etc/selinux/system_ext_property_contexts"]

    def read(path):
        resolved = resolve_guest(root, path)
        if not resolved:
            sys.exit("missing config: " + path)
        with open(os.path.join(root, resolved[0].lstrip("/"))) as f:
            return f.read()

    rc = re.search(r"^ro\.boot\.init_rc=(/\S+)", read(configs[0]), re.M)
    if not rc:
        sys.exit("missing ro.boot.init_rc")
    pending = [rc.group(1)]
    while pending:
        path = pending.pop()
        if path in configs:
            continue
        if not path.startswith("/") or "$" in path or norm_guest(path) != path:
            sys.exit("unsupported rc import: " + path)
        configs.append(path)
        pending.extend(re.findall(r"^import[ \t]+(\S+)", read(path), re.M))
    configs += ["/apex/apex-info-list.xml", "/linkerconfig/com.android.sdkext/ld.config.txt"]
    # Keep the exact set of classpath fragments from the image. APEX modules
    # without a classpath directory are normal.
    for base in ["/system"] + ["/apex/" + name for name in sorted(os.listdir(os.path.join(root, "apex")))]:
        for fragment in ("bootclasspath.pb", "systemserverclasspath.pb"):
            path = base + "/etc/classpaths/" + fragment
            if resolve_guest(root, path):
                configs.append(path)
    return configs


def find_needed(root, name):
    candidates = [
        "/system/lib64/" + name,
        "/apex/com.android.runtime/lib64/bionic/" + name,
        "/system/system_ext/lib64/" + name,
        "/apex/com.android.i18n/lib64/" + name,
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


def extra_files(root, args):
    """Add observed files, plus optional paths from an independent inventory."""
    paths = set()
    if args.extra_manifest:
        for row in args.extra_manifest.read_text().splitlines():
            if not row or row.startswith('#'):
                continue
            if row.startswith(('F /', 'L /')):
                paths.add(row.split()[1])
                continue
            fields = row.split('\t')
            if len(fields) == 5 and fields[-1] == 'missing':
                continue
            paths.add(fields[0])
    if args.zygote_trace:
        capture = args.zygote_trace
        app = list(capture.glob('app_process64.*.trace'))
        if not app:
            sys.exit('no app_process64 trace in ' + str(capture))
        opened = re.compile(r'openat\(-100,"(/(?:apex|system|vendor|product|system_ext|linkerconfig)/[^"]+)",[^)]*\) = [0-9]+$')
        for log in capture.glob('*.trace'):
            with log.open(errors='replace') as stream:
                for line in stream:
                    if line.startswith(('EXE=/system/bin/', 'EXE=/vendor/bin/')):
                        paths.add(line[4:].strip())
                    match = opened.search(line)
                    if match:
                        paths.add(match[1].rstrip('/'))
        paths.add('/system/bin/app_process64')
        for line in (capture / 'classpath').read_text().splitlines():
            op, name, jars = line.split()
            if op != 'export' or not jars:
                sys.exit('invalid classpath export: ' + name)
            paths.update(jars.split(':'))
    for path in sorted(paths):
        if not path.startswith(('/apex/', '/system/', '/vendor/', '/system_ext/', '/product/', '/linkerconfig/')) or norm_guest(path) != path:
            sys.exit('invalid extra guest path: ' + path)
        resolved = resolve_guest(root, path)
        if not resolved:
            sys.exit('missing extra guest path: ' + path)
        if os.path.isfile(root + resolved[0]):
            yield path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=os.path.realpath)
    parser.add_argument("out", type=os.path.abspath)
    parser.add_argument("--qemu", default=DEFAULT_QEMU)
    parser.add_argument("--flatten", action="store_true")
    parser.add_argument("--early-init", action="store_true")
    parser.add_argument('--partition-aliases', action='store_true',
                        help='expose all selected system partition files under their image aliases')
    parser.add_argument('--zygote-trace', type=Path, help='capture directory from a full-tree init run')
    parser.add_argument('--extra-manifest', type=Path, help='additional guest paths, generated manifest, or ART TSV')
    args = parser.parse_args()
    if (args.zygote_trace or args.extra_manifest) and not args.early_init:
        parser.error('additional files require --early-init')
    root, out, qemu, flatten = args.root, args.out, args.qemu, args.flatten
    if os.path.commonpath([root, os.path.realpath(out)]) == root:
        sys.exit("output must be outside the extracted image")
    if os.path.lexists(out) or os.path.lexists(out + ".manifest"):
        sys.exit("choose a fresh output directory and manifest: " + out)
    configs = ["/linkerconfig/ld.config.txt"]
    if args.early_init:
        configs += early_configs(root) + ["/apex/com.android.tzdata/etc/tz/tzdata"]
    extras = set(extra_files(root, args))
    os.makedirs(out)
    interpreters = {}

    # Requested guest path -> real guest path
    requested = {}
    queue = []
    seeds = SEEDS + (EARLY_BINS + ["/system/lib64/libnetd_client.so"] if args.early_init else [])
    for seed in seeds + configs + sorted(extras.difference(seeds, configs)):
        r = resolve_guest(root, seed)
        if not r:
            sys.exit("missing seed: " + seed)
        requested[seed] = r[0]
        if seed in seeds:
            queue.append(r[0])
        copy_real(root, out, r[0])

    # Resolve recursively.
    seen = set()
    while queue:
        real = queue.pop()
        if real in seen:
            continue
        seen.add(real)
        interp, needed = elf_info(root, real)
        if real in EARLY_BINS:
            if interp not in ("/system/bin/bootstrap/linker64", "/system/bin/linker64"):
                sys.exit("unsupported interpreter for " + real + ": " + str(interp))
            interpreters[real] = interp
        for name in needed:
            if "/" in name or name in (".", ".."):
                sys.exit("unsupported DT_NEEDED: " + name)
            found = find_needed(root, name)
            if not found:
                sys.exit("missing NEEDED %s for %s" % (name, real))
            req, real2 = found
            if req not in requested:
                requested[req] = real2
                copy_real(root, out, real2)
                queue.append(real2)

    # The linker can search /vendor for a file observed only under /system/vendor.
    # Materialize both views for assets and manifest replay. Check the source
    # mapping first, so a standalone partition is never merged into /system.
    if args.partition_aliases:
        for name in PARTITIONS:
            alias = '/' + name
            target = '/system' + alias
            resolved = resolve_guest(root, alias)
            if not resolved or resolved[0] != target:
                sys.exit('unexpected partition alias: ' + alias)
            for req, real in list(requested.items()):
                for path in (req, real):
                    if path.startswith(target + '/'):
                        requested[path[len('/system'):]] = real
                    elif path.startswith(alias + '/'):
                        requested['/system' + path] = real

    # Turn every requested path into a relative symlink to its real path.
    for req, real in requested.items():
        if req == real:
            continue
        dst = os.path.join(out, req.lstrip("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.lexists(dst):
            os.unlink(dst)
        # Directory aliases such as /vendor must not become leaf symlinks:
        # init opens property contexts and imported RC files with O_NOFOLLOW.
        if req in configs or (args.partition_aliases and real == '/system' + req and
                              req.split('/')[1] in PARTITIONS):
            os.link(os.path.join(out, real.lstrip("/")), dst)
            continue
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

    print("SUMMARY files=%d bytes=%d manifest=%s flatten=%d" % (len(lines), total, manifest, 1 if flatten else 0))
    for line in lines:
        print(line)

    if args.early_init:
        for exe in EARLY_BINS:
            interp = interpreters[exe]
            print("PT_INTERP", exe, interp)
            if os.path.exists(qemu):
                result = subprocess.run([qemu, "-L", out, out + interp, "--list", exe],
                                        stdout=subprocess.PIPE, text=True, check=True)
                if "libc.so" not in result.stdout:
                    sys.exit("no library list for " + exe)
                print("QEMU_LIST_OK", exe)
        if not os.path.exists(qemu):
            print("QEMU_MISSING=" + qemu)
        return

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

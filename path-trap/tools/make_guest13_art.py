#!/usr/bin/env python3
"""ART/Zygote runtime file清单 (Android 13 guest, twoyi iOS-1.5.1 erofs_out).

Read-only walk of the guest tree. Emits one guest-absolute path per line,
plus size/sha256/role/loaded-status per entry, and a missing/inferred section.

Status tags:
  loaded   - referenced by explicit config (boot-image property, classpath pb,
             DT_NEEDED closure of app_process64/dalvikvm64, or ld.config paths)
  inferred - present in tree and plausibly used at runtime, but no explicit
             config pointer was verified in this run (candidate only)
  missing  - expected path does not exist in the tree

Usage (Debian):
  python3 make_guest13_art.py <extract/ios/erofs_out> [--check-deps]
    prints list to stdout; writes /tmp/guest13-art-list.tsv
"""
import hashlib
import os
import re
import subprocess
import sys

def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def needed(root, guest):
    host = os.path.join(root, guest.lstrip("/"))
    try:
        out = subprocess.run(["readelf", "-d", host], capture_output=True,
                             text=True, check=False).stdout
    except FileNotFoundError:
        return []
    return re.findall(r"\(NEEDED\).*?\[(.*?)\]", out)

def interp(root, guest):
    host = os.path.join(root, guest.lstrip("/"))
    try:
        out = subprocess.run(["readelf", "-p", ".interp", host],
                             capture_output=True, text=True, check=False).stdout
    except FileNotFoundError:
        return ""
    m = re.search(r"\[\s*0\]\s+(\S+)", out)
    return m.group(1) if m else ""

def resolve(root, guest):
    """Resolve guest path to a real guest path (guest-internal only)."""
    cur = guest
    seen = set()
    for _ in range(41):
        if cur in seen:
            return None
        seen.add(cur)
        host = os.path.join(root, cur.lstrip("/"))
        if not os.path.lexists(host):
            return None
        if not os.path.islink(host):
            return cur
        tgt = os.readlink(host)
        if tgt.startswith("/"):
            cur = tgt
        else:
            cur = os.path.normpath(os.path.join(os.path.dirname(cur), tgt))
    return None

def needed_closure(root, real_paths):
    """DT_NEEDED closure from real guest paths; returns [(req, real)] sorted."""
    seen_real = set(real_paths)
    found = {}
    q = list(real_paths)
    while q:
        cur = q.pop(0)
        for n in needed(root, cur):
            f = find_lib(root, n)
            if not f:
                continue
            req, real = f
            if req not in found:
                found[req] = real
            if real not in seen_real:
                seen_real.add(real)
                q.append(real)
    return sorted(found.items())

def parse_classpath_pb(root, guest):
    host = os.path.join(root, guest.lstrip("/"))
    if not os.path.exists(host):
        return []
    data = open(host, "rb").read()
    runs = [x.decode() for x in re.findall(rb"[\x20-\x7e]{5,}", data)]
    jars = []
    for r in runs:
        for j in re.findall(r"(/[^\s\x00-\x1f]*\.jar)", r):
            if j not in jars:
                jars.append(j)
    return jars

def find_lib(root, name):
    for c in ["/system/lib64/" + name,
              "/apex/com.android.runtime/lib64/bionic/" + name,
              "/apex/com.android.art/lib64/" + name,
              "/apex/com.android.i18n/lib64/" + name,
              "/apex/com.android.conscrypt/lib64/" + name,
              "/system/lib64/" + name]:
        r = resolve(root, c)
        if r:
            return c, r
    return None

ART_EXTS = (".art", ".oat", ".odex", ".vdex", ".prof", ".bprof")

def main():
    argv = sys.argv[1:]
    check_deps = "--check-deps" in argv
    argv = [a for a in argv if a != "--check-deps"]
    if len(argv) != 1:
        sys.exit(__doc__)
    root = os.path.abspath(argv[0])
    rows = []  # (guest, size, sha, role, status)

    def add(guest, role, status):
        real = resolve(root, guest)
        if real is None:
            rows.append((guest, 0, "MISSING", role, "missing"))
            return
        host = os.path.join(root, real.lstrip("/"))
        st = os.stat(host)
        role_f = role + (" -> " + real if real != guest else "")
        rows.append((guest, st.st_size, sha256(host), role_f, status))

    # ---- Zygote entry and its explicit DT_INTERP
    for g in ["/system/bin/app_process64", "/apex/com.android.art/bin/dalvikvm64"]:
        add(g, "zygote_entry", "loaded")
    for g in ["/system/bin/app_process64", "/apex/com.android.art/bin/dalvikvm64"]:
        it = interp(root, g)
        if it:
            add(it, "zygote_interp", "loaded")

    # ---- Linker + runtime
    for g, role in [
        ("/system/bin/bootstrap/linker64", "linker_bootstrap"),
        ("/apex/com.android.runtime/bin/linker64", "linker_runtime"),
        ("/linkerconfig/ld.config.txt", "ld_config"),
        ("/system/etc/ld.config.arm64.txt", "ld_config_alt"),
    ]:
        st = "loaded" if os.path.exists(os.path.join(root, g.lstrip("/"))) or resolve(root, g) else "missing"
        add(g, role, st)

    # ---- libandroid_runtime / libart (explicit DT_NEEDED from zygote entries)
    seen = set()
    queue = []
    for entry in ["/system/bin/app_process64", "/apex/com.android.art/bin/dalvikvm64"]:
        real = resolve(root, entry)
        if real:
            for n in needed(root, real):
                f = find_lib(root, n)
                if f and f[0] not in seen:
                    seen.add(f[0]); queue.append(f)
    while queue:
        req, real = queue.pop(0)
        add(req, "dep:" + os.path.basename(real), "loaded")
        for n in needed(root, real):
            f = find_lib(root, n)
            if f and f[0] not in seen:
                seen.add(f[0]); queue.append(f)
    # libart is dlopen'ed by libandroid_runtime (AOSP source fact, not
    # re-verified on device): tag its own DT_NEEDED closure as inferred.
    libart = "/apex/com.android.art/lib64/libart.so"
    if resolve(root, libart):
        add(libart, "libart_dlopen", "inferred")
        for req, real in needed_closure(root, [resolve(root, libart)]):
            add(req, "dep_dlopen:" + os.path.basename(real), "inferred")
    # explicit pins (already covered by the DT_NEEDED closure above except keep
    # the alias paths visible)
    for g, role in [
        ("/apex/com.android.runtime/lib64/bionic/libc.so", "libc"),
        ("/system/lib64/libc.so", "libc_alias"),
    ]:
        add(g, role, "loaded" if resolve(root, g) else "missing")

    # ---- Boot image (property dalvik.vm.boot-image + system/framework/arm64 sets)
    # The literal property path does NOT exist in the image; the files live under
    # system/framework/arm64/. Dalvik resolves per-arch, so those 36 files are
    # marked inferred; the literal property path is missing-evidence.
    try:
        bp = open(os.path.join(root, "system/build.prop")).read()
    except OSError:
        bp = ""
    m = re.search(r"dalvik\.vm\.boot-image=([^\r\n]+)", bp)
    boot_image = m.group(1).strip() if m else ""
    boot_stems = set()
    arm = os.path.join(root, "system/framework/arm64")
    if os.path.isdir(arm):
        for f in sorted(os.listdir(arm)):
            if f.endswith((".art", ".oat", ".vdex")):
                add("/system/framework/arm64/" + f, "boot_image", "inferred")
                boot_stems.add(f.rsplit(".", 1)[0])
    if boot_image:
        for p in boot_image.split(":"):
            p = p.strip()
            # AOSP resolves dalvik.vm.boot-image=/system/framework/boot.art by
            # per-arch search: the real file lives in framework/arm64/. The
            # property path is a logical name, so report it as inferred and
            # point at the arm64/ entity that exists.
            base = os.path.basename(p)
            arm_p = "/system/framework/arm64/" + base
            real = resolve(root, arm_p)
            if real:
                add(arm_p, "boot_image_prop:" + p, "inferred")
            # literal path: kept as missing evidence below
            add(p, "boot_image_prop_literal", "missing" if not resolve(root, p) else "loaded")
    # apex javalib counterparts expected next to boot jars (apex runtime provides core jars)
    for stem in ["boot-core-libart", "boot-core-icu4j", "boot-okhttp", "boot-bouncycastle", "boot-apache-xml"]:
        for suffix in ["jar"]:
            # stem -> apex javalib jar name (best-effort, inferred)
            name = stem.replace("boot-", "") + ".jar"
            g = "/apex/com.android.art/javalib/" + name
            if os.path.exists(os.path.join(root, g.lstrip("/"))):
                add(g, "apex_javalib_for_boot", "inferred")
            else:
                g2 = "/apex/com.android.i18n/javalib/" + name
                if os.path.exists(os.path.join(root, g2.lstrip("/"))):
                    add(g2, "apex_javalib_for_boot", "inferred")

    # ---- Classpaths (pb files are explicit config)
    for pbf in ["/system/etc/classpaths/bootclasspath.pb",
                "/system/etc/classpaths/systemserverclasspath.pb"]:
        exists = os.path.exists(os.path.join(root, pbf.lstrip("/")))
        add(pbf, "classpath_pb", "loaded" if exists else "missing")
        if exists:
            for j in parse_classpath_pb(root, pbf):
                add(j, "classpath_jar", "loaded")

    # ---- OAT dirs (dex2oat products referenced by nothing explicit; inferred)
    for dirpath, dirs, files in os.walk(root, followlinks=False):
        for f in files:
            if f.endswith(ART_EXTS):
                rel = "/" + os.path.relpath(os.path.join(dirpath, f), root)
                if any(r[0] == rel for r in rows):
                    continue
                add(rel, "art_artifact", "inferred")

    # ---- dedup: prefer a 'loaded' row over an 'inferred' one for the same
    # path (e.g. /apex/.../core-icu4j.jar is both classpath_jar and a guessed
    # apex javalib). Keep the first row otherwise.
    pref = {"loaded": 0, "inferred": 1, "missing": 2}
    by_path = {}
    order = []
    for r in rows:
        if r[0] not in by_path:
            by_path[r[0]] = r; order.append(r[0])
        elif pref[r[4]] < pref[by_path[r[0]][4]]:
            by_path[r[0]] = r
    rows = [by_path[k] for k in order]

    out_path = "/tmp/guest13-art-list.tsv"
    with open(out_path, "w") as fo:
        for g, size, sha, role, status in rows:
            fo.write("%s\t%d\t%s\t%s\t%s\n" % (g, size, sha, role, status))
    for g, size, sha, role, status in rows:
        print("%s\t%d\t%s\t%s\t%s" % (g, size, sha, role, status))
    n_missing = sum(1 for r in rows if r[4] == "missing")
    n_loaded = sum(1 for r in rows if r[4] == "loaded")
    n_inf = sum(1 for r in rows if r[4] == "inferred")
    total_bytes = sum(r[1] for r in rows if r[4] != "missing")
    print("SUMMARY total=%d loaded=%d inferred=%d missing=%d bytes=%d tsv=%s" % (
        len(rows), n_loaded, n_inf, n_missing, total_bytes, out_path), file=sys.stderr)

if __name__ == "__main__":
    main()

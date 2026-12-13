#!/usr/bin/env python3
"""Extract the path/FD contract observed in an strace of the AOSP 13 linker.

Input:  path-trap/android13-true.strace (Debian/QEMU trace, not a phone trace)
Output: markdown table + summary on stdout.

The trace is read-only; this script only reports what the linker asked for and
how relative-dirfd operations were chained. It deliberately does not claim the
absolute-path probes succeed on a real device.
"""
import re
import sys
from collections import OrderedDict

CALL_RE = re.compile(r"^(\d+)\s+([a-z0-9_]+)\((.*)\)\s+=\s+(.*)$")
OPENAT_RE = re.compile(r'^(?:(\d+|AT_FDCWD)),"([^"]*)"(?:,(.*))?$')
RET_FD_RE = re.compile(r"^(\d+)$")

TARGET = {
    "openat", "openat2", "faccessat", "faccessat2", "newfstatat", "statx",
    "readlinkat", "execve", "execveat",
}


def split_args(s):
    # strace args contain no nested parens in this trace except fstat structs,
    # which are not in TARGET. A flat split is adequate here.
    return [a.strip() for a in s.split(",")]


def main(path):
    fdmap = OrderedDict()          # fd -> resolved path (best effort)
    rows = []
    counts = {}
    for lineno, line in enumerate(open(path, encoding="utf-8", errors="replace"), 1):
        m = CALL_RE.match(line.rstrip("\n"))
        if not m:
            continue
        pid, name, args, ret = m.groups()
        counts[name] = counts.get(name, 0) + 1
        if name not in TARGET:
            # still track fd lifecycle so later rows resolve correctly
            pass

        if name == "openat":
            am = OPENAT_RE.match(args)
            if am:
                dirfd, rpath, flags = am.groups()
                base = "<cwd>" if dirfd == "AT_FDCWD" else fdmap.get(int(dirfd), f"fd{dirfd}?")
                resolved = rpath if rpath.startswith("/") else f"{base}/{rpath}"
                rm = RET_FD_RE.match(ret)
                if rm and int(rm.group(1)) >= 0:
                    fdmap[int(rm.group(1))] = resolved
                rows.append((lineno, name, dirfd, rpath, flags or "", ret, resolved))
        elif name in ("faccessat", "faccessat2", "newfstatat", "statx"):
            a = split_args(args)
            dirfd = a[0] if a else "?"
            rpath = a[1].strip('"') if len(a) > 1 else "?"
            flags = a[2] if len(a) > 2 else ""
            base = "<cwd>" if dirfd == "AT_FDCWD" else fdmap.get(int(dirfd), f"fd{dirfd}?") if dirfd.isdigit() else "?"
            resolved = rpath if rpath.startswith("/") else f"{base}/{rpath}"
            rows.append((lineno, name, dirfd, rpath, flags, ret, resolved))
        elif name == "readlinkat":
            a = split_args(args)
            dirfd = a[0] if a else "?"
            rpath = a[1].strip('"') if len(a) > 1 else "?"
            if rpath == "" and dirfd.isdigit():
                target = fdmap.get(int(dirfd), f"fd{dirfd}?")
                rows.append((lineno, name, dirfd, '""', "", ret, f"FD-backed: {target}"))
            else:
                base = "<cwd>" if dirfd == "AT_FDCWD" else fdmap.get(int(dirfd), f"fd{dirfd}?") if dirfd.isdigit() else "?"
                resolved = rpath if rpath.startswith("/") else f"{base}/{rpath}"
                rows.append((lineno, name, dirfd, rpath, "", ret, resolved))
        elif name in ("execve", "execveat"):
            rows.append((lineno, name, "", args, "", ret, ""))
        elif name == "fcntl":
            a = split_args(args)
            if len(a) >= 2 and a[1] == "F_DUPFD_CLOEXEC":
                rm = RET_FD_RE.match(ret)
                if rm and a[0].isdigit():
                    fdmap[int(rm.group(1))] = fdmap.get(int(a[0]), f"fd{a[0]}?")
        elif name == "close":
            a = split_args(args)
            if a and a[0].isdigit():
                fdmap.pop(int(a[0]), None)

    print("## syscall counts (all)\n")
    for k, v in sorted(counts.items(), key=lambda kv: -kv[1]):
        print(f"- `{k}`: {v}")
    print(f"\n## path/FD operations ({len(rows)})\n")
    print("| line | syscall | dirfd | path | flags | ret | resolved |")
    print("|---:|---|---:|---|---|---|---|")
    for lineno, name, dirfd, rpath, flags, ret, resolved in rows:
        print(f"| {lineno} | `{name}` | `{dirfd}` | `{rpath}` | `{flags}` | `{ret}` | `{resolved}` |")

    print("\n## fd-relative chains\n")
    for lineno, name, dirfd, rpath, flags, ret, resolved in rows:
        if name == "openat" and dirfd not in ("AT_FDCWD",) and rpath and rpath != "":
            print(f"- L{lineno}: openat(fd {dirfd} = {fdmap.get(int(dirfd), 'closed')!r}, {rpath!r})")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "path-trap/android13-true.strace")

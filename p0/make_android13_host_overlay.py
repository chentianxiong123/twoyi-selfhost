#!/usr/bin/env python3
import os, shutil, sys
from pathlib import Path

src, dst = map(Path, sys.argv[1:3])
if dst.exists(): shutil.rmtree(dst)
shutil.copytree(src, dst, symlinks=True)
for link in (src / "system/lib64").rglob("*"):
    if not link.is_symlink(): continue
    rel = link.relative_to(src)
    target = os.readlink(link)
    if target.startswith("/"):
        actual = src / target[1:]
    else:
        actual = link.parent / target
    out = dst / rel
    out.unlink()
    out.symlink_to(actual)
print(dst)

#!/usr/bin/env python3
from pathlib import Path
import shutil
import sys

root = Path(sys.argv[1])
interp = Path(sys.argv[2])
guest = Path(sys.argv[3])
target = root / "lib" / "ld-linux-aarch64.so.1"
if root.exists():
    shutil.rmtree(root)
target.parent.mkdir(parents=True)
shutil.copyfile(interp, target)
(root / "bin").mkdir(parents=True)
shutil.copyfile(guest, root / "bin" / "p1_dyn")

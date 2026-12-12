#!/usr/bin/env python3
"""Create a diagnostic projection, relocating only fixed root strings."""
import argparse
import hashlib
import json
from pathlib import Path


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--alias", type=Path, required=True)
    args = parser.parse_args()
    root, out = args.root.resolve(), args.out.resolve()
    alias = args.alias.absolute()
    old = b"/data/data/io.twoyi/rootfs"
    new = str(alias).encode()
    if len(old) != len(new):
        raise ValueError(f"root aliases must have equal byte lengths: {len(old)} != {len(new)}")
    overlay = out / "root"
    overlay.mkdir(parents=True, exist_ok=True)
    if alias.is_symlink():
        if alias.resolve() != overlay:
            raise ValueError("alias points somewhere else")
    elif alias.exists():
        raise ValueError("alias destination occupied")
    else:
        alias.symlink_to(overlay, target_is_directory=True)
    patched = {"system/bin/linker64", "system/lib64/libc.so"}
    directories = ("", "system", "system/bin", "system/lib64")
    records = []
    links = []
    for relative in directories:
        (overlay / relative).mkdir(parents=True, exist_ok=True)
        for source in (root / relative).iterdir():
            item = str(source.relative_to(root))
            if item in directories:
                continue
            destination = overlay / item
            if item in patched:
                if destination.is_symlink():
                    raise ValueError("refusing to write through a symlink")
                data = source.read_bytes()
                count = data.count(old)
                if not count:
                    raise ValueError("root prefix not present in " + item)
                changed = data.replace(old, new)
                destination.write_bytes(changed)
                destination.chmod(source.stat().st_mode & 0o777)
                records.append({"source": str(source), "destination": str(destination),
                                "replacement_count": count, "size": len(data),
                                "original_sha256": sha(data), "relocated_sha256": sha(changed)})
            elif not destination.exists() and not destination.is_symlink():
                destination.symlink_to(source, target_is_directory=source.is_dir())
                links.append({"path": str(destination), "target": str(source)})
    manifest = {"root": str(overlay), "root_alias": str(alias), "old_prefix": old.decode(),
                "new_prefix": new.decode(), "same_length": True, "patched": records,
                "purpose": "diagnostic string relocation, not an independent guest build",
                "new_symlinks": links}
    (out / "relocation-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps({k: v for k, v in manifest.items() if k != "new_symlinks"}, indent=2))


if __name__ == "__main__":
    main()

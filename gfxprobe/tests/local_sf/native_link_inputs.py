"""Prepare native link inputs from pinned public runtimes, never a sample root."""
import json
from pathlib import Path
import sys

import framework33
import runtime33

APP = Path(__file__).resolve().parents[2]
OUT = APP / 'out/public-native'
ROOT = OUT / 'link-root'
sys.path.insert(0, str(APP / 'binder'))
import vndk


def prepare():
    framework, runtime = framework33.prepare(), runtime33.prepare()
    files = {path: framework / path for path in framework33.PATHS}
    files.update({path: runtime / source for path, source in runtime33.PATHS.items()})
    # Link against the public ABI before driver import adaptation. The builds
    # explicitly select adapted HIDL and platform/VNDK Binder where required.
    # Do not expose vendor libbinder as a system/platform libbinder.
    for name in vndk.INPUTS:
        if name.endswith('.so'):
            lib = Path(name).name
            files['apex/com.android.vndk.v33/lib64/' + lib] = vndk.fetch(name)
            if lib == 'libhidlbase.so':
                files['system/lib64/' + lib] = files['apex/com.android.vndk.v33/lib64/' + lib]
    files = {name: source for name, source in files.items() if name.endswith('.so')}
    # Reject stale inputs rather than silently allowing an old link directory
    # to supply a library that is absent from the public selection.
    for target in ROOT.rglob('*.so'):
        if target.relative_to(ROOT).as_posix() not in files:
            raise SystemExit('Unexpected native link input; clean link-root: ' + str(target))
    inputs = {}
    for name, source in sorted(files.items()):
        target = ROOT / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.is_symlink() or target.readlink() != source:
            if target.exists() or target.is_symlink():
                if not target.is_symlink():
                    raise SystemExit('Native link input must be a generated symlink: ' + str(target))
                target.unlink()
            target.symlink_to(source)
        inputs[name] = {'source': str(source), 'sha256': runtime33.digest(source)}
    (OUT / 'inputs.json').write_text(json.dumps(inputs, indent=2, sort_keys=True) + '\n')
    return ROOT


if __name__ == '__main__':
    print(prepare())

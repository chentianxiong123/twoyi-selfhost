"""Adapt the pinned AOSP Android 13 runtime (not an SDK stub) for the guest broker."""
import base64
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess

REVISION = 'd79ad875113d34c9665a65b8a33dcf7a4fb7dcf1'
REPO = 'aosp-mirror-neo/platform_prebuilts_vndk_v33'
RUNTIME = 'arm64/arch-arm64-armv8-a/shared/'
INPUTS = {
    RUNTIME + 'vndk-sp/libhidlbase.so': 'c061f7d2fb556676e8c4746355b56b59ee7ac13366ad0c547c6dc9573eec833f',
    RUNTIME + 'vndk-core/libbinder.so': '026d4153494dfa697b7155cfaaed46c5887e3cf6f9521d7f042b0cf165d4d954',
    'common/NOTICE_FILES/libhidlbase.so.txt': 'cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30',
}
CACHE = Path.home() / '.cache/android-container/vndk33/runtime'
OUT = Path(__file__).resolve().parents[1] / 'out/binder/vndk33'


def fetch(name):
    dest = CACHE / Path(name).name
    if dest.exists():
        data = dest.read_bytes()
    else:
        url = f'https://api.github.com/repos/{REPO}/contents/{name}?ref={REVISION}'
        obj = json.loads(subprocess.check_output(['curl', '-fsSL', '--retry', '2', '--max-time', '40', url]))
        data = base64.b64decode(obj['content'])
    if hashlib.sha256(data).hexdigest() != INPUTS[name]:
        raise SystemExit('Bad VNDK input: ' + name)
    if not dest.exists():
        CACHE.mkdir(exist_ok=True, parents=True)
        dest.write_bytes(data)
    return dest


def symbols(path):
    lines = subprocess.check_output(['readelf', '--dyn-syms', '-W', path], text=True).splitlines()
    return {int(f[0][:-1]): (f[6] == 'UND', f[7]) for line in lines
            if len(f := line.split()) >= 8 and f[0].endswith(':') and f[0][:-1].isdigit()}


def prepare():
    OUT.mkdir(parents=True, exist_ok=True)
    for name in INPUTS:
        shutil.copyfile(fetch(name), OUT / Path(name).name)
    adapt(OUT / 'libhidlbase.so', {'__open_2': 'acHo', 'ioctl': 'acHi', 'mmap': 'acHm'})
    # Only the vendor variant. System libbinder requires platform permission APIs.
    adapt(OUT / 'libbinder.so', {'__open_2': 'acBo', 'ioctl': 'acBi', 'mmap': 'acBm', 'access': 'acBa'})


def adapt(lib, mapping):
    # patchelf --rename-dynamic-symbols reorders exported symbols. Android's
    # APS2 packed relocations still refer to the old indices. Keep all indices,
    # sizes and offsets fixed and change only driver import names/versions.
    expected = symbols(lib)
    data = bytearray(lib.read_bytes())
    sections = subprocess.check_output(['readelf', '-SW', lib], text=True)
    def offset(section):
        match = re.search(r'\] ' + re.escape(section) + r'\s+\S+\s+\S+\s+([0-9a-f]+)', sections)
        return int(match[1], 16)
    strings, symtab, versions = map(offset, ('.dynstr', '.dynsym', '.gnu.version'))
    for old, new in mapping.items():
        index, = [i for i, sym in expected.items() if sym == (True, old + '@LIBC')]
        expected[index] = (True, new)
        pos = strings + struct.unpack_from('<I', data, symtab + 24 * index)[0]
        if data[pos-1:pos+len(old)+1] != b'\0' + old.encode() + b'\0' or len(new) > len(old):
            raise SystemExit('Unexpected VNDK string layout: ' + old)
        data[pos:pos+len(old)] = new.encode().ljust(len(old), b'\0')
        struct.pack_into('<H', data, versions + 2 * index, 1)  # VER_NDX_GLOBAL
    lib.write_bytes(data)
    if symbols(lib) != expected:
        raise SystemExit('Unexpected VNDK symbol changes after adaptation: ' + lib.name)
    print('AOSP VNDK 33:', lib, hashlib.sha256(lib.read_bytes()).hexdigest())


if __name__ == '__main__':
    prepare()

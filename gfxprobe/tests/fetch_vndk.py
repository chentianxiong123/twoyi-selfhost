"""Cache pinned platform headers for the Android 13 graphics service test only."""
import hashlib
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile

CACHE = Path(os.environ.get('XDG_CACHE_HOME') or Path.home() / '.cache') / 'android-container'
# VNDK 33 no longer ships the generated Composer 2.1 interface; take only that from 30.
SOURCES = {
    33: ('d79ad875113d34c9665a65b8a33dcf7a4fb7dcf1',
         'ab208549cfe519eb4c3de86c090e0296deed1e60cae06e266e912d7a10bfa927'),
    30: ('5f9884aa352825291757dfd6694b874ad8c1805e',
         '9dfc76a8224d9f78b5c12fe0842d71bd75773cb2f2de00170ffda13b7675abf1'),
}


def fetch(version, revision, digest):
    dest = CACHE / f'vndk{version}'
    if (dest / 'arm64/include').is_dir():
        return
    with tempfile.TemporaryDirectory(dir=CACHE) as tmp:
        local = os.environ.get('VNDK_ARCHIVES')
        if local:
            archive = Path(local) / f'ac-v{version}.tar.gz'
        else:
            archive = Path(tmp) / 'headers.tar.gz'
            url = f'https://codeload.github.com/aosp-mirror-neo/platform_prebuilts_vndk_v{version}/tar.gz/{revision}'
            subprocess.run(['curl', '-fSL', '--max-time', '300', '-o', archive, url], check=True)
        with archive.open('rb') as f:
            if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
                raise SystemExit(f'Invalid VNDK {version} archive: {archive}')
        tree = Path(tmp) / 'headers'
        with tarfile.open(archive, 'r|gz') as ar:
            for member in ar:
                path = member.name.partition('/')[2]
                if not member.isfile() or not path.startswith('arm64/include/'):
                    continue
                if version == 30 and '/graphics/composer/2.1/' not in path:
                    continue
                member.name = path
                ar.extract(member, tree, filter='data')
        tree.rename(dest)


if __name__ == '__main__':
    CACHE.mkdir(parents=True, exist_ok=True)
    for v, source in SOURCES.items():
        fetch(v, *source)

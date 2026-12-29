"""Cache pinned platform headers for the Android 13 guest service builds."""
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


# SurfaceComposerClient includes FTL; these headers are absent from the VNDK snapshot.
FTL = {
    'cast.h': '996acc8021fa5e79dc61a39ac5ba540a5e5e816555ca60b75b61dceafe507316',
    'details/cast.h': '574740e7bf4c91c5c6ea365a18d7e12e8973d505b0fb8e2136de0818cb294eef',
    'enum.h': '0a5014eb5bb2f3bb44d44dce1d889355fa38aebc6a06ef99d47c53a00eb346bd',
    'flags.h': '1cf60b53a2af17f77c60fadd30ea2387376a87bca2673d8036d33872569ab600',
    'string.h': '72bf3bdbdb4b460eb7ca5ef6840595f55a52b63799adf93c09cccdece3da1259',
}


def fetch_ftl():
    for name, digest in FTL.items():
        dest = CACHE / 'native13/ftl' / name
        if not dest.exists():
            dest.parent.mkdir(parents=True, exist_ok=True)
            url = 'https://raw.githubusercontent.com/LineageOS/android_frameworks_native/lineage-20.0/include/ftl/' + name
            data = subprocess.check_output(['curl', '-fsSL', '--retry', '2', '--max-time', '30', url])
            if hashlib.sha256(data).hexdigest() != digest:
                raise SystemExit(f'Invalid FTL header: {name}')
            dest.write_bytes(data)
        if hashlib.sha256(dest.read_bytes()).hexdigest() != digest:
            raise SystemExit(f'Invalid cached header: {dest}')


def fetch_sensors():
    # Only two generated, stable HIDL 1.0 declarations are needed by the
    # empty virtual device. Also fill existing caches made for graphics only.
    base = ('arm64/include/generated-headers/hardware/interfaces/sensors/1.0/'
            'android.hardware.sensors@1.0_genc++_headers/gen/android/hardware/sensors/1.0/')
    revision = SOURCES[30][0]
    for name, digest in {
        'ISensors.h': '21a252ebc07a63eb002bc17fea111e4112077cab2273a5f32c1cefccc419c51c',
        'types.h': 'a5e0858da1716fdb8a13e1d461e377de4491888ce19741886e72740c9dd0a044',
    }.items():
        dest = CACHE / 'vndk30' / base / name
        if not dest.exists():
            url = ('https://raw.githubusercontent.com/aosp-mirror-neo/platform_prebuilts_vndk_v30/'
                   + revision + '/' + base + name)
            data = subprocess.check_output(['curl', '-fsSL', '--retry', '2', '--max-time', '30', url])
            if hashlib.sha256(data).hexdigest() != digest:
                raise SystemExit(f'Invalid Sensors header: {name}')
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        if hashlib.sha256(dest.read_bytes()).hexdigest() != digest:
            raise SystemExit(f'Invalid cached header: {dest}')


def fetch_runtime():
    dest = CACHE / 'native13/android_runtime/AndroidRuntime.h'
    digest = '6d518a63b8a6918f5428b02e7b2e05e252b89e55d3660a32d86813a7f462f714'
    if not dest.exists():
        url = ('https://raw.githubusercontent.com/aosp-mirror/platform_frameworks_base/'
               'android-13.0.0_r1/core/jni/include/android_runtime/AndroidRuntime.h')
        data = subprocess.check_output(['curl', '-fsSL', '--max-time', '30', url])
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit('Invalid AndroidRuntime header')
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    if hashlib.sha256(dest.read_bytes()).hexdigest() != digest:
        raise SystemExit(f'Invalid cached header: {dest}')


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
    fetch_ftl()
    fetch_sensors()
    fetch_runtime()

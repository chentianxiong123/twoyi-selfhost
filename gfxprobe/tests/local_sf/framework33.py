"""Read public QPR3 framework code/resources from a pinned GSI without mounting."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

from runtime33 import CACHE, digest

ARCHIVE = 'aosp_arm64-exp-TQ3A.230805.001.A3-10454027-66e107ed.zip'
URL = 'https://dl.google.com/developers/android/tm/images/gsi/' + ARCHIVE
SHA256 = '66e107edaf84b74ba1572be9a4216bf7ae45b3b7f0b516ba2b7aa365ba763905'
# The QPR3 Binder ABI matches the remaining QPR3 services. SDK r02 does not.
PATHS = {
    'system/framework/framework.jar': ('/system/framework/framework.jar',
        'd61bc927fbbda581c1e9b6dbb0a08acbc42c218b69a7c666f7e3d9231e447a1d'),
    'system/framework/framework-res.apk': ('/system/framework/framework-res.apk',
        '739f673cc72d13f763893551b5849455c898ce82f7f486079f4a052e2808af52'),
    'system/etc/licenses/NOTICE.qpr3.xml.gz': ('/system/etc/NOTICE.xml.gz',
        '475b4139c06a9aac7a6335ffbe981a13fc73f23d551fea21d0ee35f892c9c850'),
}
INPUTS = {**PATHS, 'system/framework/services.jar': ('/system/framework/services.jar',
    '7ee51cbb15b9b3587133f12f53b73247f98aa551547f9943ff3ee496513ef8ef')}


def prepare():
    output = CACHE / 'qpr3-java'
    output.mkdir(parents=True, exist_ok=True)
    if not all((output / name).is_file() for name in INPUTS):
        with tempfile.TemporaryDirectory(prefix='qpr3-', dir=CACHE) as temp:
            work = Path(temp)
            archive = CACHE / ARCHIVE
            if not archive.exists():
                download = work / ARCHIVE
                subprocess.run(['curl', '-fSL', '--retry', '2', '--max-time', '180',
                                '-o', download, URL], check=True)
                if digest(download) != SHA256:
                    raise SystemExit('Invalid QPR3 GSI download')
                download.replace(archive)
            if digest(archive) != SHA256:
                raise SystemExit('Invalid QPR3 GSI archive: ' + str(archive))
            with zipfile.ZipFile(archive) as gsi:
                with gsi.open('system.img') as src, (work / 'system.img').open('wb') as dst:
                    shutil.copyfileobj(src, dst, 1024 * 1024)
            # This fixed archive contains a raw ext4 system image, not sparse.
            with (work / 'system.img').open('rb') as image:
                image.seek(1024 + 56)
                if image.read(2) != b'\x53\xef':
                    raise SystemExit('Unexpected QPR3 system image format')
            for name, (source, expected) in INPUTS.items():
                target = work / name
                target.parent.mkdir(parents=True, exist_ok=True)
                subprocess.run([shutil.which('debugfs') or '/usr/sbin/debugfs',
                                '-R', f'dump {source} {target}', work / 'system.img'], check=True)
                if not target.is_file() or digest(target) != expected:
                    raise SystemExit('Unexpected QPR3 file: ' + source)
            for name in INPUTS:
                (output / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).replace(output / name)
    for name, (_, expected) in INPUTS.items():
        if digest(output / name) != expected:
            raise SystemExit('Corrupt QPR3 cache: ' + str(output / name))
    return output


if __name__ == '__main__':
    print(prepare())

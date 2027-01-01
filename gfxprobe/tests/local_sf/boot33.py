"""Optional public SDK core boot image; never import a framework image extension.

This is an offline packer input. It neither contacts nor compiles on a phone.
The first five BCP JARs and the ART module must match the pinned SDK exactly.
"""
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

import runtime33

BOOT_IMAGE = '/system/framework/boot.art'
CORE = tuple('apex/com.android.art/javalib/' + name + '.jar' for name in
             ('core-oj', 'core-libart', 'okhttp', 'bouncycastle', 'apache-xml'))
INPUTS = {path: sha for path, sha in runtime33.DIGESTS.items()
          if path.startswith('apex/com.android.art/')}
IMAGES = {path: sha for sha, path in
          (line.split() for line in Path(__file__).with_suffix('.sha256').read_text().splitlines())}
MANIFEST = 'system/etc/container/boot33.json'


def validate(files, boot):
    prefix = b'BOOTCLASSPATH='
    if not boot.startswith(prefix):
        raise RuntimeError('Missing BOOTCLASSPATH for SDK core boot image')
    entries = boot[len(prefix):].decode().split(':')
    if entries[:len(CORE)] != ['/' + path for path in CORE]:
        raise RuntimeError('SDK core boot image requires the unchanged five-JAR BCP prefix')
    if len(entries) != len(set(entries)):
        raise RuntimeError('Duplicate boot classpath entry')
    for path, sha in INPUTS.items():
        source = files.get(path)
        if source is None or not source.is_file() or runtime33.digest(source) != sha:
            raise RuntimeError('SDK core boot image runtime mismatch: ' + path)
    if any(path.startswith('system/framework/arm64/boot') and path not in IMAGES
           for path in files):
        raise RuntimeError('Do not mix SDK core images with framework image extensions')


def prepare():
    output = runtime33.CACHE / 'sdk33-core-boot'
    if all((output / path).is_file() for path in IMAGES):
        for path, sha in IMAGES.items():
            if runtime33.digest(output / path) != sha:
                raise RuntimeError('Corrupt SDK core boot image cache: ' + path)
        return output
    # runtime33 owns the download, if needed, and the full SDK archive pin.
    runtime33.prepare()
    archive = runtime33.CACHE / runtime33.ARCHIVE
    if runtime33.digest(archive) != runtime33.SHA256:
        raise RuntimeError('Invalid Android 13 SDK archive for boot image')
    with tempfile.TemporaryDirectory(prefix='sdk33-core-boot-', dir=runtime33.CACHE) as temp:
        work = Path(temp)
        image = work / 'system.ext4'
        with zipfile.ZipFile(archive) as sdk, sdk.open('arm64-v8a/system.img') as src, image.open('wb') as dst:
            src.seek(runtime33.START)
            left = runtime33.LENGTH
            while left:
                chunk = src.read(min(left, 1024 * 1024))
                if not chunk:
                    raise RuntimeError('Truncated SDK system partition')
                dst.write(chunk)
                left -= len(chunk)
        debugfs = shutil.which('debugfs') or '/usr/sbin/debugfs'
        for path, sha in IMAGES.items():
            target = work / path
            target.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run([debugfs, '-R', f'dump /{path} {target}', image],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if not target.is_file() or runtime33.digest(target) != sha:
                raise RuntimeError('Unexpected public SDK core boot image: ' + path)
        # Nothing is published until every component passes its fixed digest.
        for path in IMAGES:
            target = output / path
            target.parent.mkdir(parents=True, exist_ok=True)
            (work / path).replace(target)
    return output


def configure(files, boot, values):
    validate(files, boot)
    output = prepare()
    files.update({path: output / path for path in IMAGES})
    # AndroidRuntime reads this for both our zygote and the SystemServer entry.
    # Keeping -Xint and both JIT-disable switches is deliberate in this stage.
    values[b'dalvik.vm.boot-image'] = BOOT_IMAGE.encode()
    return (json.dumps({
        'mode': 'sdk33-core-image-interpreted-v1',
        'source': {'url': runtime33.URL, 'sha256': runtime33.SHA256},
        'boot_image': BOOT_IMAGE, 'boot_classpath_prefix': ['/' + path for path in CORE],
        'runtime_sha256': INPUTS, 'images_sha256': IMAGES,
        'framework_image_extension': False, 'jit': False, 'xint': True,
    }, indent=2, sort_keys=True) + '\n').encode()


if __name__ == '__main__':
    print(prepare())

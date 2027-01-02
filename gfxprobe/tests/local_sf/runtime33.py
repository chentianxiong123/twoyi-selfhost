"""Extract only the arm64 Android 13 guest runtime from Google's default SDK image."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

CACHE = Path.home() / '.cache/android-container'
ARCHIVE = 'arm64-v8a-33_r02.zip'
URL = 'https://dl.google.com/android/repository/sys-img/android/' + ARCHIVE
SHA256 = '55ba9a20d473dd5351c77342016956342c40375f3e073b65a43dc9db13ccc5c6'
# Fixed GPT super start and single linear system extent, in 512-byte sectors.
# Use only after checking the complete archive digest; never mount an image.
START, LENGTH = (4096 + 2048) * 512, 1636144 * 512
DIGESTS = {
    'linker64': '8b01da909b180203acda68c072ac05b98ab57aeb9e9cd9a02c305aef4c7a8233',
    'libc.so': 'dff5613612e87332742e181ba5eca08eb91d1a982cfe336ccfb32453e88a149b',
    'libdl.so': '146669c99fef6efa03f133e61a5479d82c46592aaaf1b8e6ceeb7a5e4b135d76',
    'libdl_android.so': '534173708a2ba6166cd76b30ec96b5eb534a6e10e7c457b202959425abd40407',
    'libm.so': 'd5348e97648de62112f1625a70e87a93771ba641d1ee0c3f61f47e0858dec1e8',
    'libhwui.so': '046ced402fb261ba207ae9d1a389b0be37aa41b77666ab75b5b5969a1f64b08b',
    'libvulkan.so': 'a6cb16bad93f4fbd7c5a2346a9d490a57a6cf92d309900fb0b405b232e2c0546',
    'libnetd_client.so': '9956c9d7be45ea3507dee1975e4a2fa2bbdecc133e37b4725a41477d2608883b',
    'NOTICE.runtime.html.gz': '6f489c8ef4c396548ee07f32390af346af0cfa307730ec32032dd2ec95ef8c66',
    'NOTICE.sdk33.txt': 'bbf22370aaa346d544701f5c780cf54e418bf7a4b26dee96447a7fc7a6ca03a8',
}
SYSTEM_LIBS = ('libnetd_client.so', 'libhwui.so', 'libvulkan.so')
BIONIC = ('libc.so', 'libdl.so', 'libdl_android.so', 'libm.so')
PATHS = {'system/bin/linker64': 'linker64'}
PATHS.update({'system/lib64/' + name: name for name in SYSTEM_LIBS})
for directory in ('system/lib64/', 'apex/com.android.runtime/lib64/bionic/'):
    for name in BIONIC:
        PATHS[directory + name] = name


# Keep APEX inputs under their source paths, even when staged elsewhere.
CAMERA = 'system/framework/container-camera.jar'
for line in Path(__file__).with_name('sdk33.sha256').read_text().splitlines():
    sha, path = line.split()
    DIGESTS[path] = sha
    if path.startswith(('apex/', 'system/', 'vendor/')):
        PATHS[path] = path

# AppSearch runs in the system server loader, not an isolated APEX loader.
ICING = 'apex/com.android.appsearch/lib64/libicing.so'
PATHS['system/lib64/libicing.so'] = PATHS.pop(ICING)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def extract(work):
    archive = CACHE / ARCHIVE
    if not archive.exists():
        temp = work / ARCHIVE
        subprocess.run(['curl', '-fSL', '--retry', '2', '-o', temp, URL], check=True)
        if digest(temp) != SHA256:
            raise SystemExit('Invalid Android 13 SDK archive download')
        temp.replace(archive)
    elif digest(archive) != SHA256:
        raise SystemExit(f'Invalid Android 13 SDK archive: {archive}')
    debugfs = shutil.which('debugfs') or '/usr/sbin/debugfs'

    def dump(image, source, target):
        (work / target).parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([debugfs, '-R', f'dump {source} {target}', image], cwd=work, check=True)
        if not (work / target).is_file():
            raise SystemExit('Missing SDK file: ' + source)

    def partition(sdk, image, offset, length):
        with sdk.open('arm64-v8a/' + image) as src, (work / image).open('wb') as dst:
            src.seek(offset)
            while length:
                chunk = src.read(min(length, 1024 * 1024))
                if not chunk:
                    raise SystemExit('Truncated Android 13 partition: ' + image)
                dst.write(chunk)
                length -= len(chunk)

    with zipfile.ZipFile(archive) as sdk:
        (work / 'NOTICE.sdk33.txt').write_bytes(sdk.read('arm64-v8a/NOTICE.txt'))
        partition(sdk, 'system.img', START, LENGTH)
        # Separate GPT image in this SDK build, sectors 2048..180223 inclusive.
        partition(sdk, 'vendor.img', 2048 * 512, (180224 - 2048) * 512)
    dump('vendor.img', '/etc/NOTICE.xml.gz', 'NOTICE.vendor.xml.gz')
    for name in SYSTEM_LIBS:
        dump('system.img', '/system/lib64/' + name, name)
    for path in PATHS:
        if path.startswith(('system/lib64/', 'system/usr/')) and path == PATHS[path]:
            dump('system.img', '/' + path, path)
        elif path.startswith('vendor/lib64/'):
            dump('vendor.img', path.removeprefix('vendor'), path)
    dump('system.img', '/system/bin/app_process64', 'app_process64')
    dump('system.img', '/system/framework/framework.jar', 'framework.jar')
    if digest(work / 'framework.jar') != DIGESTS['framework.jar']:
        raise SystemExit('Unexpected SDK framework.jar')
    # Keep QPR3 service interfaces; only the Camera family must match this JNI.
    classpath = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    subprocess.run(['java', '-Xmx384m', '-cp', classpath, Path(__file__).with_name('CameraDex.java').resolve(),
                    'framework.jar', 'camera.dex'], cwd=work, check=True)
    (work / CAMERA).parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(work / CAMERA, 'w') as jar:
        jar.writestr(zipfile.ZipInfo('classes.dex'), (work / 'camera.dex').read_bytes())

    for module, archive in [('art', 'art.capex'), ('appsearch', 'appsearch.apex'),
                            ('vndk.v33', 'vndk.current.apex')]:
        dump('system.img', '/system/apex/com.android.' + archive, archive)
        source = work / archive
        if archive.endswith('.capex'):
            with zipfile.ZipFile(source) as capex:
                source = capex.extract('original_apex', work)
        with zipfile.ZipFile(source) as apex:
            apex.extract('apex_payload.img', work)
            (work / f'NOTICE.{module}.html.gz').write_bytes(apex.read('assets/NOTICE.html.gz'))
        prefix = f'apex/com.android.{module}/'
        for path in DIGESTS:
            if path.startswith(prefix):
                dump('apex_payload.img', '/' + path.removeprefix(prefix), path)
    dump('system.img', '/system/apex/com.android.runtime.apex', 'runtime.apex')
    with zipfile.ZipFile(work / 'runtime.apex') as apex:
        apex.extract('apex_payload.img', work)
        (work / 'NOTICE.runtime.html.gz').write_bytes(apex.read('assets/NOTICE.html.gz'))
    dump('apex_payload.img', '/bin/linker64', 'linker64')
    for name in BIONIC:
        dump('apex_payload.img', '/lib64/bionic/' + name, name)


def prepare():
    output = CACHE / 'sdk33-runtime'
    output.mkdir(parents=True, exist_ok=True)
    if not all((output / n).is_file() for n in DIGESTS):
        with tempfile.TemporaryDirectory(dir=CACHE) as temp:
            work = Path(temp)
            extract(work)
            for name, expected in DIGESTS.items():
                if digest(work / name) != expected:
                    raise SystemExit('Unexpected Android 13 runtime: ' + name)
            for name in DIGESTS:
                (output / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).replace(output / name)
    for name, expected in DIGESTS.items():
        if digest(output / name) != expected:
            raise SystemExit(f'Corrupt runtime cache: {output / name}')
    return output


def check_staged(adb, host, legacy_dns=False):
    import connectivity33
    import netstats33
    import tethering33
    import wifi33
    import framework33
    import services33
    # Check the expanded session, not just the archive: explicit DNS fallback
    # replaces the Bionic group after extraction, independently of Binder.
    expected = DIGESTS.copy()
    if legacy_dns:
        expected.update({
            'linker64': 'b63e87980bccd7cc2798ecbe3c892aee41e4db04ed5b9804ee15c5244b1e5038',
            'libc.so': '3c5c0666e26bda6c4411d4fe90f4e9b25a7c283216fef419f4203bbf9d82af65',
            'libnetd_client.so': '378c32139d0d87864a9cb0990da2365dc6559bc56970806f3f70137e84f4f19a',
        })
    paths = {'files/b-test/' + path: expected[name] for path, name in PATHS.items()}
    paths.update({'files/b-test/' + path: sha for path, (_, sha) in framework33.PATHS.items()})
    # This public config is augmented by pack.py with our JNI declarations.
    public_libraries = CACHE / 'qpr3-java/system/etc/public.libraries.txt'
    paths['files/b-test/system/etc/public.libraries.txt'] = hashlib.sha256(
        public_libraries.read_bytes().rstrip() +
        b'\nlibandroid_servers.so\nlibcontainer_server.so\nlibalarm_jni.so\nlibicing.so\n').hexdigest()
    # The packer adds the private Binder transport to public executables.
    # Libraries retain the pinned public bytes; executable checks use the
    # corresponding locally prepared entry, never the unmodified input hash.
    for path in framework33.PATHS:
        if path.startswith('system/bin/'):
            paths['files/b-test/' + path] = digest(
                Path(__file__).resolve().parents[2] / 'out/binder/entries' / path)
    paths['files/b-test/' + services33.PATH] = digest(services33.OUT / 'services.jar')
    paths['files/b-test/system/etc/container/services33.json'] = digest(services33.OUT / 'sources.json')
    paths['files/b-test/data/bootstrap.jar'] = digest(
        Path(__file__).resolve().parents[2] / 'out/local/server/bootstrap.jar')
    paths['files/b-test/system/app/ContainerHome/ContainerHome.apk'] = digest(
        Path(__file__).resolve().parents[2] / 'out/local/home.apk')
    for path in (connectivity33.FRAMEWORK, connectivity33.SERVICE):
        paths['files/b-test/' + path] = digest(connectivity33.OUT / Path(path).name)
    paths['files/b-test/system/etc/container/connectivity33.json'] = digest(connectivity33.OUT / 'sources.json')
    for path in (netstats33.FRAMEWORK, netstats33.SERVICE):
        paths['files/b-test/' + path] = digest(netstats33.OUT / Path(path).name)
    paths['files/b-test/system/etc/container/netstats33.json'] = digest(netstats33.OUT / 'sources.json')
    for path in (tethering33.FRAMEWORK, tethering33.SERVICE):
        paths['files/b-test/' + path] = digest(tethering33.OUT / Path(path).name)
    paths['files/b-test/system/etc/container/tethering33.json'] = digest(tethering33.OUT / 'sources.json')
    paths.update({'files/b-test/' + path: sha for path, sha in
                  json.loads((wifi33.OUT / 'sources.json').read_text())['outputs'].items()})
    paths['files/b-test/system/etc/container/wifi33.json'] = digest(wifi33.OUT / 'sources.json')
    paths['files/b-test/system/lib64/libinputreader.so'] = digest(
        Path(__file__).resolve().parents[2] / 'out/libinputreader.so')
    paths['files/b-test/system/lib64/libcontainer_dns.so'] = digest(
        Path(__file__).resolve().parents[2] / 'out/libcontainer_dns.so')
    output = adb('exec-out', 'run-as', host, 'sha256sum', *paths)
    actual = {path: sha for sha, path in (line.split() for line in output.splitlines())}
    errors = [path for path, sha in paths.items() if actual.get(path) != sha]
    if errors:
        raise RuntimeError('Unexpected guest runtime files: ' + ', '.join(errors))
    boot = adb('exec-out', 'run-as', host, 'cat', 'files/b-test/data/bootclasspath')
    entries = boot.removeprefix('BOOTCLASSPATH=').split(':')
    if entries.count('/' + CAMERA) != 1 or entries.index('/' + CAMERA) + 1 != entries.index('/system/framework/framework.jar'):
        raise RuntimeError('Unexpected Camera boot classpath order')
    print('Guest runtime verified:', len(paths), 'paths, libc:', expected['libc.so'],
          'ART:', expected['apex/com.android.art/lib64/libart.so'])


if __name__ == '__main__':
    print(prepare())

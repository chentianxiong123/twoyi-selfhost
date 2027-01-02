"""Extract selected public QPR3 runtime inputs from a pinned GSI without mounting."""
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
    'system_ext/priv-app/SystemUI/SystemUI.apk': ('/system/system_ext/priv-app/SystemUI/SystemUI.apk',
        '51a264ee7319b6d299129b8beb1391cb643d1074561d87c4b25432db9c0bd13b'),
    'system_ext/etc/permissions/com.android.systemui.xml': ('/system/system_ext/etc/permissions/com.android.systemui.xml',
        'e1e9b6aaaeb73e42d9e3759262d3b7f9f1cacc47f43251e769b97d27b2940df6'),
    'apex/com.android.media/javalib/service-media-s.jar': ('/system/apex/com.android.media.capex!/javalib/service-media-s.jar',
        '24a134100c81156ffd412a5bebb63aaf34a4934717c7573880da893018c6a963'),
    'system/lib64/libsoundpool.so': ('/system/lib64/libsoundpool.so',
        '62b9aacde97ddfa5ffc048684f6669c191e5db47c5adb913f94a5ff870ca9c2a'),
    # Preserve the public APK/signature, including its unused 32-bit payload.
    # The packer extracts only arm64 libraries for the 64-bit guest.
    'product/app/webview/webview.apk': ('/system/product/app/webview/webview.apk',
        '24c965d3cd72b81bbd0211ca549ca3c5e555e4dbf6fa7b1c3459ddf3d5bc0961'),
    'system/lib64/libwebviewchromium_loader.so': ('/system/lib64/libwebviewchromium_loader.so',
        '4aa7fe6b39eb3e243a160a0af062c8d321e342ca7a0a7f3291cdb5018d211fe8'),
    'system/lib64/libwebviewchromium_plat_support.so': ('/system/lib64/libwebviewchromium_plat_support.so',
        'fca2914eb18f72682c4cf8d42b556865c0dd6b0ef8cbc36974af51a212125ebb'),
}
# Keep the selected public inputs explicit. Classpath fragments are build-only;
# native libraries and JARs are staged at their original guest paths.
CLASSPATHS = {}
for manifest in ('qpr3-classpath.sha256', 'qpr3-native.sha256', 'qpr3-equivalent.sha256',
                 'qpr3-platform-abi.sha256', 'qpr3-system-apps.sha256', 'qpr3-vendor-abi.sha256'):
    for line in Path(__file__).with_name(manifest).read_text().splitlines():
        sha, path, source = line.split()
        inputs = CLASSPATHS if path.endswith('.pb') else PATHS
        if path in inputs:
            raise RuntimeError('Duplicate public input: ' + path)
        inputs[path] = (source, sha)
BUILD_PROP = 'system/build.prop'
INPUTS = {**PATHS, **CLASSPATHS,
          BUILD_PROP: ('/system/build.prop', '83d797f024e0b68d8cb782626a325694c4b16409666ac973e1c68feb00c46d3b'),
          'system/framework/services.jar': ('/system/framework/services.jar',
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
            debugfs = shutil.which('debugfs') or '/usr/sbin/debugfs'
            payloads = {}
            for name, (source, expected) in INPUTS.items():
                target = work / name
                target.parent.mkdir(parents=True, exist_ok=True)
                container, nested, inside = source.partition('!')
                image = work / 'system.img'
                if nested:
                    if container not in payloads:
                        bundle = work / Path(container).name
                        subprocess.run([debugfs, '-R', f'dump {container} {bundle}', image], check=True)
                        apex = bundle
                        if bundle.suffix == '.capex':
                            apex = work / (bundle.stem + '.apex')
                            with zipfile.ZipFile(bundle) as archive, archive.open('original_apex') as src, apex.open('wb') as dst:
                                shutil.copyfileobj(src, dst, 1024 * 1024)
                        payload = work / (bundle.stem + '.img')
                        with zipfile.ZipFile(apex) as archive, archive.open('apex_payload.img') as src, payload.open('wb') as dst:
                            shutil.copyfileobj(src, dst, 1024 * 1024)
                        payloads[container] = payload
                    image, container = payloads[container], inside
                subprocess.run([debugfs, '-R', f'dump {container} {target}', image], check=True)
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

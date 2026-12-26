"""Build an app-private Android 13 SF compatibility slice; no boot or init."""
from pathlib import Path
import re
import subprocess
import sys
import zipfile

APP = Path(__file__).resolve().parents[2]
OUT = APP / 'out'
sys.path[:0] = [str(APP.parent / 'path-trap/tools'), str(APP / 'tests')]
from make_guest13_min import resolve_guest
from run_hidl import property_area

activity = sys.argv[2:] == ['--activity']
sketch = activity or sys.argv[2:] == ['--sketch']
if len(sys.argv) != 2 and not sketch:
    raise SystemExit('usage: pack.py ROOT [--sketch|--activity]')
ROOT = Path(sys.argv[1]).resolve(strict=True)
SEEDS = ['system/bin/' + name for name in ('linker64', 'hwservicemanager', 'surfaceflinger')]
SEEDS += ['vendor/bin/hw/android.hardware.' + name + '-service' for name in
          ('graphics.allocator@2.0', 'graphics.composer@2.1', 'configstore@1.1')]
SEEDS += ['vendor/lib64/hw/android.hardware.graphics.' + name + '.so' for name in
          ('allocator@2.0-impl', 'mapper@2.0-impl-2.1')]
SEEDS += ['system/lib64/' + name + '.so' for name in
          ('libGLESv2', 'libGLESv1_CM', 'libEGL', 'libnetd_client', 'libandroidicu', 'libc', 'libdl', 'libm')]
LIBS = ['system/lib64/', 'vendor/lib64/', 'apex/com.android.vndk.v33/lib64/',
        'apex/com.android.i18n/lib64/', 'apex/com.android.runtime/lib64/bionic/']
files = {'system/bin/servicemanager': OUT / 'sf-registry',
         'vendor/lib64/hw/gralloc.default.so': OUT / 'gralloc.window.so',
         'vendor/lib64/hw/hwcomposer.default.so': OUT / 'hwcomposer.hidl.so',
         'vendor/lib64/egl/libGLES_container.so': OUT / 'libGLES_container.so',
         'data/sf-scene': OUT / 'sf-scene'}


def include(name):
    if name in files:
        return True
    resolved = resolve_guest(str(ROOT), '/' + name)
    if not resolved:
        return False
    src = ROOT / resolved[0].lstrip('/')
    if not src.is_file() or not src.resolve().is_relative_to(ROOT):
        return False
    files[name] = src
    return True


if sketch:
    files['data/sketch.apk'] = OUT / 'local/sketch.apk'
    LIBS += ['apex/com.android.art/lib64/', 'apex/com.android.os.statsd/lib64/', 'apex/com.android.tethering/lib64/']
    for line in (ROOT / 'system/etc/public.libraries.txt').read_text().splitlines():
        words = line.partition('#')[0].split()
        if words and 'nopreload' not in words and '32' not in words:
            SEEDS.append('system/lib64/' + words[0])
    SEEDS += ['system/bin/app_process64', 'system/lib64/libartpalette-system.so',
              'apex/com.android.i18n/lib64/libicu_jni.so',
              'apex/com.android.tethering/lib64/libframework-connectivity-tiramisu-jni.so',
              'apex/com.android.tethering/lib64/libframework-connectivity-jni.so']
    SEEDS += ['apex/com.android.art/lib64/lib' + name + '.so' for name in
              ('art', 'javacore', 'openjdk', 'openjdkjvm', 'androidio', 'nativehelper', 'sigchain')]

if activity:
    LIBS.append('apex/com.android.conscrypt/lib64/')
    SEEDS.append('apex/com.android.conscrypt/lib64/libjavacrypto.so')
    SEEDS.append('apex/com.android.os.statsd/lib64/libstats_jni.so')

for path in SEEDS:
    if not include(path) and not (path.startswith('system/lib64/') and
                                  any(include(d + Path(path).name) for d in LIBS)):
        raise SystemExit('missing ' + path)
# Keep the system and vendor namespace variants distinct, including VNDK.
seen = {OUT / 'local/sketch.apk'}
while pending := set(files.values()) - seen:
    for src in pending:
        seen.add(src)
        dynamic = subprocess.check_output(['readelf', '-dW', src], text=True)
        for lib in re.findall(r'\(NEEDED\).*?\[(.*?)\]', dynamic):
            # Do not short-circuit: two namespaces can share a SONAME.
            if '/' in lib or not sum(include(d + lib) for d in LIBS):
                raise SystemExit(f'{src}: missing {lib}')
if sketch:
    # Android 13 classpath fragments: ART first, then platform, then module
    # order. Only classpath=1 is BOOTCLASSPATH (3 is DEX2OATBOOTCLASSPATH).
    art = ROOT / 'apex/com.android.art/etc/classpaths/bootclasspath.pb'
    fragments = [art, ROOT / 'system/etc/classpaths/bootclasspath.pb']
    fragments.extend(sorted(set(ROOT.glob('apex/*/etc/classpaths/bootclasspath.pb')) - {art}))
    jars = []
    for fragment in fragments:
        jars += re.findall(rb'(/(?:system|apex)/[a-zA-Z0-9._/-]+\.jar)\x10\x01', fragment.read_bytes())
    boot = b'BOOTCLASSPATH=' + b':'.join(jars)
    if not jars or len(boot) >= 4096 or len(set(jars)) != len(jars):
        raise SystemExit('invalid Android 13 boot classpath')
    print('Guest boot classpath:', len(jars), 'jars')
    data = [jar[1:].decode() for jar in jars]
    data += ['apex/com.android.i18n/etc/icu/icudt70l.dat', 'apex/com.android.tzdata/etc/tz/tzdata',
             'system/etc/fonts.xml', 'system/fonts/Roboto-Regular.ttf']
    if activity:
        data += ['system/framework/framework-res.apk', 'system/fonts/NotoSansCJK-Regular.ttc']
    for path in data:
        if not include(path):
            raise SystemExit('missing ' + path)
if not include('linkerconfig/ld.config.txt'):
    raise SystemExit('missing guest linker configuration')
for name in ['apex/apex-info-list.xml', 'system/etc/public.libraries.txt']:
    include(name)
for part in ('system', 'vendor', 'system_ext', 'product'):
    for path in (ROOT / part / 'etc/vintf').rglob('*.xml'):
        include(str(path.relative_to(ROOT)))
values = {b'ro.vndk.version': b'33', b'sys.use_memfd': b'true', b'ro.hardware.egl': b'container',
          b'ro.opengles.version': b'196609', b'ro.sf.lcd_density': b'200',
          b'debug.renderengine.backend': b'gles', b'ro.hardware.vulkan': b'container',
          b'service.sf.prime_shader_cache': b'0'}
if sketch:
    values.update({b'ro.product.cpu.abilist64': b'arm64-v8a', b'ro.product.cpu.abilist': b'arm64-v8a',
                   b'ro.product.cpu.abi': b'arm64-v8a', b'ro.dalvik.vm.native.bridge': b'0',
                   b'ro.zygote': b'zygote64',
                   b'dalvik.vm.usejit': b'false', b'dalvik.vm.heapsize': b'96m'})
    for line in (ROOT / 'system/build.prop').read_bytes().splitlines():
        key, sep, value = line.partition(b'=')
        if sep and (key.startswith(b'ro.build.version.') or key in (b'ro.build.id', b'ro.build.type', b'ro.build.tags')) and len(value) < 92:
            values[key] = value
archive = OUT / ('local-activity.zip' if activity else 'local-sketch.zip' if sketch else 'local-sf.zip')
with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=2) as z:
    if sketch:
        z.writestr('data/bootclasspath', boot)
    for name, path in sorted(files.items()):
        z.write(path, name)
    z.writestr('dev/__properties__', property_area(values))
    values.update({b'servicemanager.ready': b'true', b'hwservicemanager.ready': b'true'})
    z.writestr('data/ready', property_area(values))
print('Local SF:', len(files), 'files, bytes:', archive.stat().st_size)

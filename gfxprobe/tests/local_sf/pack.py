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
         'vendor/lib64/hw/gralloc.default.so': OUT / 'gralloc.offline.so',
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


for path in SEEDS:
    if not include(path) and not (path.startswith('system/lib64/') and
                                  any(include(d + Path(path).name) for d in LIBS)):
        raise SystemExit('missing ' + path)
# Keep the system and vendor namespace variants distinct, including VNDK.
seen = set()
while pending := set(files.values()) - seen:
    for src in pending:
        seen.add(src)
        dynamic = subprocess.check_output(['readelf', '-dW', src], text=True)
        for lib in re.findall(r'\(NEEDED\).*?\[(.*?)\]', dynamic):
            # Do not short-circuit: two namespaces can share a SONAME.
            if '/' in lib or not sum(include(d + lib) for d in LIBS):
                raise SystemExit(f'{src}: missing {lib}')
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
with zipfile.ZipFile(OUT / 'local-sf.zip', 'w', zipfile.ZIP_DEFLATED, compresslevel=2) as z:
    for name, path in sorted(files.items()):
        z.write(path, name)
    z.writestr('dev/__properties__', property_area(values))
    values.update({b'servicemanager.ready': b'true', b'hwservicemanager.ready': b'true'})
    z.writestr('data/ready', property_area(values))
print('Local SF:', len(files), 'files, bytes:', (OUT / 'local-sf.zip').stat().st_size)

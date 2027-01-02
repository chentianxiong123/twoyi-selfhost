"""Build an app-private Android 13 SF compatibility slice, optionally with direct SystemServer startup."""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
import zipfile

APP = Path(__file__).resolve().parents[2]
OUT = APP / 'out'
sys.path[:0] = [str(APP.parent / 'path-trap/tools'), str(APP / 'tests')]
from make_guest13_min import resolve_guest
from run_hidl import property_area
from runtime33 import digest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('root', type=Path)
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--sketch', action='store_true')
mode.add_argument('--activity', action='store_true')
mode.add_argument('--system', action='store_true')
parser.add_argument('--core-boot-image', action='store_true',
                    help='candidate only: use the matching public SDK core image, keeping -Xint')
parser.add_argument('--output', type=Path, help='write a separate candidate archive')
args = parser.parse_args()
if args.core_boot_image and not args.system:
    parser.error('--core-boot-image requires --system')
if args.core_boot_image and args.output is None:
    parser.error('--core-boot-image requires --output to preserve the current system archive')
system = args.system
activity = system or args.activity
sketch = activity or args.sketch
ROOT = args.root.resolve(strict=True)
# Make the unfinished migration explicit. New ELF discovery must not silently
# add another reference-image payload to the default system.
REFERENCE_INPUTS = ({path: sha for sha, path in
                     (line.split() for line in Path(__file__).with_name(
                         'reference-inputs.sha256').read_text().splitlines())}
                    if system else {})
SEEDS = ['system/bin/' + name for name in ('linker64', 'surfaceflinger')]
if not system:
    SEEDS.append('system/bin/hwservicemanager')
SEEDS += ['vendor/bin/hw/android.hardware.' + name + '-service' for name in
          ('graphics.allocator@2.0', 'graphics.composer@2.1', 'configstore@1.1')]
SEEDS += ['vendor/lib64/hw/android.hardware.graphics.' + name + '.so' for name in
          ('allocator@2.0-impl', 'mapper@2.0-impl-2.1')]
SEEDS += ['system/lib64/' + name + '.so' for name in
          ('libGLESv2', 'libGLESv1_CM', 'libEGL', 'libnetd_client', 'libandroidicu', 'libc', 'libdl', 'libm')]
LIBS = ['system/lib64/', 'vendor/lib64/', 'apex/com.android.vndk.v33/lib64/',
        'apex/com.android.i18n/lib64/', 'apex/com.android.runtime/lib64/bionic/']
files = {'system/bin/servicemanager': OUT / 'sf-registry',
         'system/lib64/libcontainer_binder.so': OUT / 'binder/ndk/libcontainer_binder.so',
         'vendor/lib64/libcontainer_binder.so': OUT / 'binder/ndk/libcontainer_binder.so',
         'system/etc/licenses/LICENSE.container-binder': OUT / 'binder/generated/LICENSE.wayondroid',
         'vendor/lib64/hw/gralloc.default.so': OUT / 'gralloc.window.so',
         'vendor/lib64/hw/hwcomposer.default.so': OUT / 'hwcomposer.hidl.so',
         'vendor/lib64/egl/libGLES_container.so': OUT / 'libGLES_container.so',
         'vendor/lib64/egl/libGLES_sf.so': OUT / 'libGLES_sf.so',
         'vendor/lib64/egl/libGLES_codec.so': OUT / 'codec/ndk/libGLES_codec.so',
         'vendor/lib64/libc++_shared.so': Path(os.environ.get('ANDROID_NDK_HOME', '/usr/local/android-sdk/ndk/28.2.13676358')) /
             'toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so',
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
    if system and REFERENCE_INPUTS.get(name) != digest(src):
        raise SystemExit('unapproved or changed reference input: ' + name)
    files[name] = src
    return True


if system:
    import framework33
    framework = framework33.prepare()

if sketch:
    files['data/sketch.apk'] = OUT / 'local/sketch.apk'
    LIBS += ['apex/com.android.art/lib64/', 'apex/com.android.os.statsd/lib64/', 'apex/com.android.tethering/lib64/']
    libraries = (framework if system else ROOT) / 'system/etc/public.libraries.txt'
    for line in libraries.read_text().splitlines():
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

if system:
    import runtime33
    runtime = runtime33.prepare()
    files.update({path: runtime / name for path, name in runtime33.PATHS.items()})
    files.update({path: framework / path for path in framework33.PATHS})
    files['system/etc/permissions/android.software.input_methods.xml'] = (
        APP / 'tests/local_sf/profile/input-methods.xml')
    import services33
    files[services33.PATH] = services33.prepare()
    import connectivity33
    files.update(connectivity33.prepare())
    files['system/etc/container/connectivity33.json'] = connectivity33.OUT / 'sources.json'
    import netstats33
    files.update(netstats33.prepare(files[connectivity33.SERVICE]))
    files['system/etc/container/netstats33.json'] = netstats33.OUT / 'sources.json'
    import tethering33
    files.update(tethering33.prepare(files[connectivity33.SERVICE]))
    files['system/etc/container/tethering33.json'] = tethering33.OUT / 'sources.json'
    import wifi33
    files.update(wifi33.prepare())
    files['system/etc/container/wifi33.json'] = wifi33.OUT / 'sources.json'
    files['system/etc/container/services33.json'] = services33.OUT / 'sources.json'
    subprocess.run([sys.executable, APP / 'binder/vndk.py'], check=True)
    for prefix in ('system/lib64/', 'apex/com.android.vndk.v33/lib64/'):
        files[prefix + 'libhidlbase.so'] = OUT / 'binder/vndk33/libhidlbase.so'
    files['system/lib64/libbinder.so'] = OUT / 'binder/platform33/libbinder.so'
    files['apex/com.android.vndk.v33/lib64/libbinder.so'] = OUT / 'binder/vndk33/libbinder.so'
    files['vendor/bin/hw/android.hardware.configstore@1.1-service'] = OUT / 'container-configstore'
    # Add the guest transports to an output copy of the pinned SDK entry.
    patched = OUT / 'local/dns/app_process64'
    patched.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(runtime / 'app_process64', patched)
    subprocess.run(['patchelf', '--add-needed', 'libcontainer_dns.so', str(patched)], check=True)
    needed = subprocess.check_output(['patchelf', '--print-needed', str(patched)], text=True).splitlines()
    if not needed or needed[0] != 'libcontainer_dns.so':
        raise SystemExit('guest resolver must be the first app_process dependency')
    files['system/bin/app_process64'] = patched
    files['system/bin/container-hwregistry'] = OUT / 'container-hwregistry'
    files['system/lib64/libcontainer_dns.so'] = OUT / 'libcontainer_dns.so'
    files['system/lib64/libcontainer_server.so'] = OUT / 'libcontainer_server.so'
    files['data/container-zygote'] = OUT / 'container-zygote'
    files['system/app/ContainerHome/ContainerHome.apk'] = OUT / 'local/home.apk'
    files['system/app/ContainerCalculator/ContainerCalculator.apk'] = OUT / 'local/calculator.apk'
    files['system/app/ContainerIME/ContainerIME.apk'] = OUT / 'local/ime.apk'
    files['system/app/ContainerRecents/ContainerRecents.apk'] = OUT / 'local/recents.apk'
    files['system/lib64/libinputreader.so'] = OUT / 'libinputreader.so'
    files['system/lib64/libalarm_jni.so'] = OUT / 'libalarm_jni.so'
    SEEDS += ['system/lib64/libandroid_servers.so',
              'system/lib64/libmedia_jni.so',
              'system/lib64/libwebviewchromium_loader.so',
              'system/lib64/libwebviewchromium_plat_support.so']
    LIBS.append('apex/com.android.adbd/lib64/')
    # framework33 supplies the pinned, unmodified public WebView and platform
    # JNI/RELRO loaders. Do not fall back to the reference provider. PMS scans
    # this APK as the guest's real provider; the host WebView is not used.
    provider = 'product/app/webview/webview.apk'
    if provider not in framework33.PATHS or provider not in files:
        raise SystemExit('missing public ' + provider)
    native = OUT / 'local/webview/lib/arm64'
    native.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(files[provider]) as apk:
        libraries = [name for name in apk.namelist()
                     if name.startswith('lib/arm64-v8a/') and name.endswith('.so')]
        if 'lib/arm64-v8a/libwebviewchromium.so' not in libraries:
            raise SystemExit('WebView has no arm64 native library')
        for name in libraries:
            if name != 'lib/arm64-v8a/' + Path(name).name:
                raise SystemExit('invalid WebView library path: ' + name)
            target = native / Path(name).name
            target.write_bytes(apk.read(name))
            files['product/app/webview/lib/arm64/' + target.name] = target

for path in SEEDS:
    if not include(path) and not (path.startswith('system/lib64/') and
                                  any(include(d + Path(path).name) for d in LIBS)):
        raise SystemExit('missing ' + path)
# Interpose only the packaged executable copies, before libbinder/libhidlbase.
# DNS stays second in app_process; both DSOs are DF_1_GLOBAL. No reference input changes.
for path, original in list(files.items()):
    if not (path.startswith(('system/bin/', 'vendor/bin/')) or path in ('data/sf-scene', 'data/container-zygote')):
        continue
    with original.open('rb') as stream:
        if stream.read(4) != b'\x7fELF':
            continue
    # The ELF interpreter is itself an entry in system/bin, but must remain
    # dependency-free. Only dynamically interpreted guest programs get hooks.
    program_headers = subprocess.check_output(['readelf', '-lW', str(original)], text=True)
    if 'INTERP' not in program_headers:
        continue
    patched = OUT / 'binder/entries' / path
    patched.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(original, patched)
    needed = subprocess.check_output(['patchelf', '--print-needed', str(patched)], text=True).splitlines()
    if not needed or needed[0] != 'libcontainer_binder.so':
        subprocess.run(['patchelf', '--remove-needed', 'libcontainer_binder.so', str(patched)], check=True)
        subprocess.run(['patchelf', '--add-needed', 'libcontainer_binder.so', str(patched)], check=True)
        needed = subprocess.check_output(['patchelf', '--print-needed', str(patched)], text=True).splitlines()
    if needed[:1] != ['libcontainer_binder.so'] or (system and path == 'system/bin/app_process64' and
                                                   needed[1:2] != ['libcontainer_dns.so']):
        raise SystemExit('incorrect guest transport dependency order: ' + path)
    files[path] = patched
# Keep the system and vendor namespace variants distinct, including VNDK.
seen = {path for path in files.values() if path.suffix in ('.apk', '.jar', '.kl', '.kcm', '.gz', '.json', '.xml') or path.name == 'LICENSE.wayondroid'}
while pending := set(files.values()) - seen:
    for src in pending:
        seen.add(src)
        # Public inputs also include certificates, fonts and runtime data.
        # Discover DT_NEEDED only in actual ELF payloads, regardless of suffix.
        with src.open('rb') as stream:
            if stream.read(4) != b'\x7fELF':
                continue
        dynamic = subprocess.check_output(['readelf', '-dW', src], text=True)
        for lib in re.findall(r'\(NEEDED\).*?\[(.*?)\]', dynamic):
            # Do not short-circuit: two namespaces can share a SONAME.
            if '/' in lib or not sum((d + lib in files) or include(d + lib) for d in LIBS):
                raise SystemExit(f'{src}: missing {lib}')
if system:
    for name in (n for n in runtime33.DIGESTS if n.startswith('NOTICE.')):
        files['system/etc/licenses/' + name] = runtime / name
    # Binder and InputReader use the same pinned frameworks/native archive.
    files['system/etc/licenses/NOTICE.platform-binder'] = OUT / 'binder/platform33/NOTICE'
    files['system/etc/licenses/LICENSE.container-hidl'] = OUT / 'binder/vndk33/libhidlbase.so.txt'
if sketch:
    # Android 13 classpath fragments: ART first, then platform, then module
    # order. Only classpath=1 is BOOTCLASSPATH (3 is DEX2OATBOOTCLASSPATH).
    classpath_root = framework if system else ROOT
    art = classpath_root / 'apex/com.android.art/etc/classpaths/bootclasspath.pb'
    fragments = [art, classpath_root / 'system/etc/classpaths/bootclasspath.pb']
    public_fragments = ([classpath_root / path for path in framework33.CLASSPATHS]
                        if system else list(ROOT.glob('apex/*/etc/classpaths/*.pb')))
    fragments.extend(sorted(path for path in public_fragments
                            if path.name == 'bootclasspath.pb' and path not in fragments))
    jars = []
    for fragment in fragments:
        jars += re.findall(rb'(/(?:system|apex)/[a-zA-Z0-9._/-]+\.jar)\x10\x01', fragment.read_bytes())
    if system:
        # Camera JNI changed between the SDK and QPR3. ART resolves the first
        # definition; other framework classes keep their QPR3 Binder ABI.
        jars.insert(jars.index(b'/system/framework/framework.jar'), ('/' + runtime33.CAMERA).encode())
    boot = b'BOOTCLASSPATH=' + b':'.join(jars)
    if not jars or len(boot) >= 4096 or len(set(jars)) != len(jars):
        raise SystemExit('invalid Android 13 boot classpath')
    print('Guest boot classpath:', len(jars), 'jars')
    data = [jar[1:].decode() for jar in jars]
    data += ['apex/com.android.i18n/etc/icu/icudt70l.dat', 'apex/com.android.tzdata/etc/tz/tzdata',
             'system/etc/fonts.xml', 'system/fonts/Roboto-Regular.ttf']
    if activity:
        data += ['system/framework/framework-res.apk', 'system/fonts/NotoSansCJK-Regular.ttc']
    if system:
        sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/android-sdk'))
        jar = sdk / 'platforms/android-35/android.jar'
        target = OUT / 'local/server'
        target.mkdir(parents=True, exist_ok=True)
        subprocess.run(['javac', '--release', '11', '-classpath', jar, '-d', target,
                        *sorted((APP / 'tests/local_sf/server').glob('*.java')),
                        APP / 'tests/local_sf/network/NetworkSnapshot.java',
                        APP / 'tests/local_sf/input/ImeProtocol.java'], check=True)
        subprocess.run([sdk / 'build-tools/35.0.1/d8', '--min-api', '30', '--lib', jar,
                        '--output', target / 'bootstrap.jar',
                        *sorted((target / 'io/androidcontainer/server').glob('*.class')),
                        *sorted((target / 'io/androidcontainer/network').glob('*.class')),
                        *sorted((target / 'io/androidcontainer/input').glob('*.class'))], check=True)
        files['data/bootstrap.jar'] = target / 'bootstrap.jar'
        platform = classpath_root / 'system/etc/classpaths/systemserverclasspath.pb'
        fragments = [platform, *sorted(path for path in public_fragments
                     if path.name == 'systemserverclasspath.pb' and path != platform)]
        items = [pair for f in fragments for pair in re.findall(
            rb'(/(?:system|apex)/[a-zA-Z0-9._/-]+\.jar)\x10([\x02\x04])', f.read_bytes())]
        server, standalone = ([jar for jar, tag in items if tag == kind] for kind in (b'\x02', b'\x04'))
        if (b'/system/framework/services.jar' not in server or not standalone or
                len(set(server + standalone)) != len(server + standalone) or
                max(len(b':'.join(entries)) for entries in (server, standalone)) + 32 >= 4096):
            raise SystemExit('invalid system server classpaths')
        print('Guest system classpath:', len(server), 'jars, standalone:', len(standalone))
        data += [jar[1:].decode() for jar in server + standalone]
        data += ['vendor/etc/task_profiles.json', 'system/etc/selinux/plat_mac_permissions.xml',
                 'system_ext/etc/selinux/system_ext_mac_permissions.xml', 'vendor/etc/selinux/vendor_mac_permissions.xml',
                 'system/app/ExtShared/ExtShared.apk', 'system/priv-app/SettingsProvider/SettingsProvider.apk',
                 'product/app/ModuleMetadata/ModuleMetadata.apk',
                 'system/priv-app/FusedLocation/FusedLocation.apk',
                 'system/priv-app/PackageInstaller/PackageInstaller.apk', 'system/priv-app/IntentResolver/IntentResolver.apk',
                 'system/priv-app/ExternalStorageProvider/ExternalStorageProvider.apk', 'system/priv-app/Shell/Shell.apk']
        data += ['system_ext/priv-app/SystemUI/SystemUI.apk',
                 'system_ext/etc/permissions/com.android.systemui.xml',
                 'system/fonts/NotoColorEmoji.ttf']
        data += [str(f.relative_to(ROOT)) for f in
                 (ROOT / 'system/etc/security/cacerts').iterdir() if f.is_file()]
        for module, pkg in [('permission', 'PermissionController'), ('extservices', 'ExtServices'), ('adservices', 'SdkSandbox')]:
            apk, = (ROOT / f'apex/com.android.{module}').glob(f'*/{pkg}@*/{pkg}.apk')
            data.append(str(apk.relative_to(ROOT)))
        for folder in ('permissions', 'sysconfig', 'compatconfig'):
            data += [str(f.relative_to(ROOT)) for f in (ROOT / 'system/etc' / folder).glob('*.xml')
                     # The overridden Contacts, Calendar and DocumentsUI packages are absent.
                     if f.name != 'twoyi-boot-receivers.xml']
        # PMS also needs the files behind the image's declared Java libraries.
        # In particular target-28 ModuleMetadata acquires android.test.base
        # through the framework's backwards-compatibility policy.
        for config in (ROOT / 'system/etc/permissions').glob('*.xml'):
            data += [path.lstrip('/') for path in re.findall(
                r'<library\b[^>]*\bfile="(/[^"]+)"', config.read_text())]
    for path in data:
        if system and path.endswith('.jar') and path not in files:
            raise SystemExit('no public/adapted source selected for ' + path)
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
    build_prop = framework / framework33.BUILD_PROP if system else ROOT / 'system/build.prop'
    for line in build_prop.read_bytes().splitlines():
        key, sep, value = line.partition(b'=')
        if sep and (key.startswith(b'ro.build.version.') or key in (b'ro.build.id', b'ro.build.type', b'ro.build.tags')) and len(value) < 92:
            values[key] = value
if system:
    values.update({b'ro.property_service.version': b'2', b'debug.sf.nobootanimation': b'1',
                   b'ro.container.storage': b'plain-user0-v1', b'ro.container.startup': b'app-data-v1',
                   b'ro.container.credentials': b'none-user0-v1',
                   b'ro.lockscreen.disable.default': b'true',
                   b'ro.container.notifications': b'visual-user0-v1',
                   b'persist.sys.timezone': b'UTC', b'dalvik.vm.heapsize': b'256m',
                   b'dalvik.vm.jdwp-provider': b'none', b'qemu.hw.mainkeys': b'0'})
    # Preserve the selector for the remaining compatibility HALs until they
    # are replaced. Platform version properties come from the public GSI.
    values[b'ro.hardware'] = b'twoyi'
    # PackageManager requires all Android 13 compilation reasons, even in
    # this slice without a background dexopt service. Keep installs profiled.
    for reason in (b'first-boot boot-after-ota post-boot install-fast install-bulk '
                   b'install-bulk-secondary install-bulk-downgraded install-bulk-secondary-downgraded '
                   b'bg-dexopt ab-ota inactive cmdline shared').split():
        values[b'pm.dexopt.' + reason] = b'verify'
    values[b'pm.dexopt.install'] = b'speed-profile'
boot_report = None
if args.core_boot_image:
    import boot33
    boot_report = boot33.configure(files, boot, values)
    print('Guest core boot image: public SDK, five JARs, -Xint retained')
archive = args.output or OUT / ('local-system.zip' if system else 'local-activity.zip' if activity else 'local-sketch.zip' if sketch else 'local-sf.zip')
archive.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=2) as z:
    if boot_report is not None:
        z.writestr(boot33.MANIFEST, boot_report)
    if sketch:
        z.writestr('data/bootclasspath', boot)
    if system:
        z.writestr('data/serverclasspath', b'SYSTEMSERVERCLASSPATH=' + b':'.join(server))
        z.writestr('data/standalone', b'STANDALONE_SYSTEMSERVER_JARS=' + b':'.join(standalone))
        # MediaSessionService now runs normally. The slice still lacks
        # ContactsProvider: disable only its optional AppSearch indexer.
        z.writestr('data/system/users/0/settings_config.xml',
                   '<?xml version="1.0" encoding="utf-8"?>\n'
                   '<settings version="212"><setting id="1" '
                   'name="appsearch/contacts_indexer_enabled" value="false" '
                   'package="android" defaultValue="false" defaultSysSet="true" /></settings>\n')
    for name, path in sorted(files.items()):
        if system and '/etc/vintf/' in name and name.endswith('.xml'):
            manifest = ET.fromstring(path.read_bytes())
            removed = [hal for hal in manifest.findall('hal')
                       if manifest.tag == 'manifest' and
                       hal.findtext('name') == 'android.hardware.gnss']
            if removed:
                # The slice ships no GNSS HAL. Advertising the image's original
                # one makes GnssNative.getService wait forever at phase 600.
                for hal in removed:
                    manifest.remove(hal)
                z.writestr(name, ET.tostring(manifest, encoding='utf-8', xml_declaration=True))
                print('Guest manifest: omitted unavailable GNSS HAL from', name)
            else:
                z.write(path, name)
        elif system and name == 'system/etc/public.libraries.txt':
            # Load guest service JNI in the platform namespace, which already
            # links to the APEX libraries; host namespaces remain unchanged.
            z.writestr(name, path.read_bytes().rstrip() + b'\nlibandroid_servers.so\nlibcontainer_server.so\nlibalarm_jni.so\nlibicing.so\n')
        else:
            z.write(path, name)
    z.writestr('dev/__properties__', property_area(values))
    if not system:
        values.update({b'servicemanager.ready': b'true', b'hwservicemanager.ready': b'true'})
        z.writestr('data/ready', property_area(values))
print('Local SF:', len(files), 'files, bytes:', archive.stat().st_size)

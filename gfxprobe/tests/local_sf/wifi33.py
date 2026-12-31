"""Public QPR3 Wi-Fi framework and a wholly guest-owned absent-radio service."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

import connectivity33
import framework33
from runtime33 import CACHE, digest

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/wifi33'
FRAMEWORK = 'apex/com.android.wifi/javalib/framework-wifi.jar'
SERVICE = 'apex/com.android.wifi/javalib/service-wifi.jar'
CAPEX_SHA = '71a56018cfcac4d0d085f08d2942e5afea71ca50e20db95d03e2c3a34430d958'
FRAMEWORK_SHA = 'b575f800b0c2a960cf4a8b50758c1d4e4dd7344677b1e96c4b4be9ec19e6d9aa'

INITIALIZER = '''.class public final Lcom/android/server/wifi/WifiService;
.super Lcom/android/server/SystemService;
.field private final wifi:Landroid/os/IBinder;
.field private final scanner:Landroid/os/IBinder;
.method public constructor <init>(Landroid/content/Context;)V
    .locals 1
    invoke-direct {p0, p1}, Lcom/android/server/SystemService;-><init>(Landroid/content/Context;)V
    new-instance v0, Lio/androidcontainer/server/WifiBinder;
    invoke-direct {v0, p1}, Lio/androidcontainer/server/WifiBinder;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/android/server/wifi/WifiService;->wifi:Landroid/os/IBinder;
    new-instance v0, Lio/androidcontainer/server/WifiScannerBinder;
    invoke-direct {v0, p1}, Lio/androidcontainer/server/WifiScannerBinder;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/android/server/wifi/WifiService;->scanner:Landroid/os/IBinder;
    return-void
.end method
.method public onStart()V
    .locals 3
    const/4 v2, 0x0
    iget-object v0, p0, Lcom/android/server/wifi/WifiService;->wifi:Landroid/os/IBinder;
    const-string v1, "wifi"
    invoke-virtual {p0, v1, v0, v2}, Lcom/android/server/SystemService;->publishBinderService(Ljava/lang/String;Landroid/os/IBinder;Z)V
    iget-object v0, p0, Lcom/android/server/wifi/WifiService;->scanner:Landroid/os/IBinder;
    const-string v1, "wifiscanner"
    invoke-virtual {p0, v1, v0, v2}, Lcom/android/server/SystemService;->publishBinderService(Ljava/lang/String;Landroid/os/IBinder;Z)V
    return-void
.end method
'''


def public_framework():
    output = CACHE / 'qpr3-wifi/framework-wifi.jar'
    if not output.exists():
        framework33.prepare()
        archive = CACHE / framework33.ARCHIVE
        if digest(archive) != framework33.SHA256:
            raise RuntimeError('Unexpected public GSI archive')
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='wifi-', dir=CACHE) as temp:
            work = Path(temp)
            with zipfile.ZipFile(archive) as z, z.open('system.img') as src, (work / 'system.img').open('wb') as dst:
                shutil.copyfileobj(src, dst, 1024 * 1024)
            subprocess.run(['/usr/sbin/debugfs', '-R', f'dump /system/apex/com.android.wifi.capex {work}/wifi.capex',
                            work / 'system.img'], check=True)
            if digest(work / 'wifi.capex') != CAPEX_SHA:
                raise RuntimeError('Unexpected QPR3 Wi-Fi APEX')
            with zipfile.ZipFile(work / 'wifi.capex') as z:
                (work / 'wifi.apex').write_bytes(z.read('original_apex'))
            with zipfile.ZipFile(work / 'wifi.apex') as z:
                (work / 'payload.img').write_bytes(z.read('apex_payload.img'))
            subprocess.run(['/usr/sbin/debugfs', '-R', f'dump /javalib/framework-wifi.jar {work}/framework-wifi.jar',
                            work / 'payload.img'], check=True)
            if digest(work / 'framework-wifi.jar') != FRAMEWORK_SHA:
                raise RuntimeError('Unexpected public Wi-Fi framework')
            shutil.copyfile(work / 'framework-wifi.jar', output)
    if digest(output) != FRAMEWORK_SHA:
        raise RuntimeError('Corrupt public Wi-Fi framework cache')
    return output


def prepare(root):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'WifiDex.java')]
    public = public_framework()
    subprocess.run([*java, 'inventory', root / SERVICE, OUT / 'sample-service-classes.txt'], check=True)
    old_classes = (OUT / 'sample-service-classes.txt').read_text().splitlines()
    private_classes = [name for name in old_classes if 'Twoyi' in name]
    if len(private_classes) != 15:
        raise RuntimeError('Unexpected sample Wi-Fi implementation')
    for name, source in [('public', public), ('sample', root / FRAMEWORK)]:
        shutil.rmtree(OUT / name, ignore_errors=True)
        subprocess.run([*java, 'extract', source, OUT / (name + '.dex')], check=True)
        subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar', 'd', '-j', '2',
                        '-o', OUT / name, OUT / (name + '.dex')], check=True)
    for name, count in [('IWifiManager', 159), ('IWifiScanner', 3)]:
        current = connectivity33.abi(OUT / 'public', 'wifi/' + name)
        if (len(current[0]) != count or len(current[1]) != count or
                current != connectivity33.abi(OUT / 'sample', 'wifi/' + name)):
            raise RuntimeError('Public/sample Wi-Fi ABI differs: ' + name)
    smali = OUT / 'init'
    shutil.rmtree(smali, ignore_errors=True)
    smali.mkdir()
    (smali / 'WifiService.smali').write_text(INITIALIZER)
    for name, interface, count in [('Wifi', 'IWifiManager', 159), ('WifiScanner', 'IWifiScanner', 3)]:
        (smali / (name + 'Binder.smali')).write_text(connectivity33.adapter(
            (OUT / 'public/android/net/wifi' / (interface + '.smali')).read_text(),
            interface='android/net/wifi/' + interface, name=name, count=count))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar', 'a', '-j', '1',
                    '-a', '29', '-o', OUT / 'service.dex', *sorted(smali.glob('*.smali'))], check=True)
    service = OUT / 'service-wifi.jar'
    with zipfile.ZipFile(service, 'w', zipfile.ZIP_DEFLATED) as z:
        entry = zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0))
        z.writestr(entry, (OUT / 'service.dex').read_bytes())
    for name, source in [('framework', public), ('service', service)]:
        subprocess.run([*java, 'audit', source, OUT / (name + '-classes.txt')], check=True)
    if set((OUT / 'service-classes.txt').read_text().splitlines()) != {
            'Lcom/android/server/wifi/WifiService;', 'Lio/androidcontainer/server/WifiBinder;',
            'Lio/androidcontainer/server/WifiScannerBinder;'}:
        raise RuntimeError('Unexpected Wi-Fi service implementation')
    (OUT / 'sources.json').write_text(json.dumps({
        'public_source': framework33.URL, 'archive_sha256': framework33.SHA256,
        'public_wifi_capex_sha256': CAPEX_SHA,
        'outputs': {FRAMEWORK: digest(public), SERVICE: digest(service)},
        'public_aidl_methods': {'IWifiManager': 159, 'IWifiScanner': 3},
        'service_classes': (OUT / 'service-classes.txt').read_text().splitlines(),
        'input_sample_framework_sha256': digest(root / FRAMEWORK),
        'input_sample_service_sha256': digest(root / SERVICE),
        'sample_service_classes': len(old_classes),
        'removed_private_classes': private_classes,
        'framework_already_public_identical': digest(root / FRAMEWORK) == FRAMEWORK_SHA,
        'replaced': 'entire service Wi-Fi JAR; framework now sourced from identical pinned public QPR3 bytes',
        'scope': 'absent guest radio; bounded passive callbacks; oneway failures; no host radio, scanning or locks',
        'remaining': 'sample SystemServer startup policy, unselected services, SystemUI and resources',
    }, ensure_ascii=False, indent=2) + '\n')
    return {FRAMEWORK: public, SERVICE: service}

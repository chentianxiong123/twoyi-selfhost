"""Cut three sample service dependencies out of the remaining startup class.

This is a narrow transformation, NOT a replacement of SystemServer with AOSP.
The original other startup decisions, connectivity and network policy remain.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/network33'
BACKEND = 'Lio/androidcontainer/server/NetworkControl;'


def patch(source):
    # Reuse the real system Context already present at both creation sites.
    vpn = 'Lcom/android/server/TwoyiOfflineVpnManagerService;'
    management = 'Lcom/android/server/TwoyiOfflineNetworkManagementService;'
    ctor = re.search(r'invoke-direct \{(v\d+), (v\d+)\}, ' + re.escape(vpn) +
                     r'-><init>\(Landroid/content/Context;\)V', source)
    if not ctor:
        raise RuntimeError('Unexpected VPN startup context')
    context = ctor[2]
    for old, name, arguments in [(management, 'Management', ''), (vpn, 'Vpn', ', ' + context)]:
        pattern = (r'^    new-instance (v\d+), ' + re.escape(old) + r'\n'
                   r'(?:\s*[.]line \d+\n)?\s*invoke-direct \{\1' + re.escape(arguments) +
                   r'\}, ' + re.escape(old) + r'-><init>\(' +
                   (r'Landroid/content/Context;' if arguments else '') + r'\)V')
        source, count = re.subn(pattern, lambda m: f'    invoke-static {{{context}}}, {BACKEND}'
                               f'->create{name}(Landroid/content/Context;)Landroid/os/IBinder;\n'
                               f'    move-result-object {m[1]}', source, flags=re.M)
        if count != 1:
            raise RuntimeError('Unexpected network creation site: ' + old)
    source, count = re.subn(r'^    invoke-static \{p2\}, Lcom/android/server/TwoyiControlService;'
                           r'->start\(Landroid/content/Context;\)V$', '', source, flags=re.M)
    if count != 1:
        raise RuntimeError('Unexpected old control startup call')
    source = source.replace('StartTwoyiOfflineNetworkManagementService', 'StartContainerNetworkManagement')
    source = source.replace('StartTwoyiOfflineVpnManagerService', 'StartContainerVpnStatus')
    source = source.replace('Twoyi starts shared-kernel network framework services',
                            'Container controls use host APK networking; no guest netd or VPN')
    return source


def adapt(reference, output):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'NetworkDex.java')]
    subprocess.run([*java, 'extract', reference, OUT / 'startup.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'startup.dex'], check=True)
    target = smali / 'com/android/server/SystemServer.smali'
    target.write_text(patch(target.read_text()))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'startup-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'replace', reference, output, OUT / 'startup-patched.dex',
                    OUT / 'removed.txt'], check=True)
    return {'removed_classes': (OUT / 'removed.txt').read_text().splitlines(),
            'startup_adaptations': ['createManagement', 'createVpn', 'remove old control startup'],
            'remaining': 'sample SystemServer startup policy, connectivity, Wi-Fi and network policy',
            'backend': 'self-written guest-only Binder controls; no netd, firewall, routing, VPN'}

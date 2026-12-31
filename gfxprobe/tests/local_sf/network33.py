"""Cut sample network controls and policy out of the remaining startup class.

This is a narrow transformation, NOT a replacement of SystemServer with AOSP.
Other sample startup decisions remain; separate stages replace the network implementations.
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
    old = 'Lcom/android/server/net/TwoyiOfflineNetworkPolicyService;'
    source, count = re.subn(r'^    new-instance (v\d+), ' + re.escape(old) + r'\n\s*'
                           r'invoke-direct \{\1\}, ' + re.escape(old) + r'-><init>\(\)V',
                           lambda m: f'    invoke-static {{{context}}}, '
                           f'Lio/androidcontainer/server/PolicyControl;->create(Landroid/content/Context;)Landroid/os/IBinder;\n'
                           f'    move-result-object {m[1]}', source, flags=re.M)
    if count != 1:
        raise RuntimeError('Unexpected policy startup context')
    source, count = re.subn(r'^    invoke-static \{\}, ' + re.escape(old) +
                           r'->registerLocalService\(\)V$', '', source, flags=re.M)
    if count != 1:
        raise RuntimeError('Unexpected policy LocalServices registration')
    source = source.replace('StartTwoyiOfflineNetworkPolicyService', 'StartContainerNetworkPolicy')
    source = source.replace('StartTwoyiOfflineConnectivityService', 'StartContainerConnectivity')
    source = source.replace('StartTwoyiOfflineNetworkStatsService', 'StartContainerNetworkStats')
    for old, new in [('com.android.server.wifi.TwoyiWifiService', 'com.android.server.wifi.WifiService'),
                     ('StartTwoyiWifi', 'StartContainerWifi')]:
        if source.count('"' + old + '"') != 1:
            raise RuntimeError('Unexpected private Wi-Fi startup: ' + old)
        source = source.replace('"' + old + '"', '"' + new + '"')
    # Publish the capability endpoint even though PackageManager correctly does
    # not advertise a guest Wi-Fi radio. Do not manufacture a hardware feature.
    pattern = (r'^    invoke-virtual \{v\d+\}, Landroid/content/Context;->getPackageManager\(\)Landroid/content/pm/PackageManager;'
               r'\s+move-result-object (v\d+)\s+const-string (v\d+), "android.hardware.wifi"'
               r'\s+invoke-virtual \{\1, \2\}, Landroid/content/pm/PackageManager;->hasSystemFeature\(Ljava/lang/String;\)Z'
               r'\s+move-result (v\d+)\s+if-eqz \3, :\w+\n'
               r'(?=\s+const-string v\d+, "StartContainerWifi")')
    source, count = re.subn(pattern, '', source, flags=re.M)
    if count != 1:
        raise RuntimeError('Unexpected guest Wi-Fi capability startup guard')
    return source


def policy_local(public):
    # Match the fixed public abstract API; only this small subclass is ours.
    signatures = {
        'getSubscriptionOpportunisticQuota(Landroid/net/Network;I)J': 2,
        'onAdminDataAvailable()V': 0,
        'onTempPowerSaveWhitelistChange(IZILjava/lang/String;)V': 4,
        'resetUserState(I)V': 1,
        'setAppIdleWhitelist(IZ)V': 2,
        'setLowPowerStandbyActive(Z)V': 1,
        'setLowPowerStandbyAllowlist([I)V': 1,
        'setMeteredRestrictedPackages(Ljava/util/Set;I)V': 2,
        'setMeteredRestrictedPackagesAsync(Ljava/util/Set;I)V': 2,
    }
    if set(re.findall(r'^.method public abstract (\S+)$', public, re.M)) != set(signatures):
        raise RuntimeError('Public NetworkPolicyManagerInternal ABI changed')
    base = 'Lcom/android/server/net/NetworkPolicyManagerInternal;'
    source = f'''.class public final Lio/androidcontainer/server/PolicyLocal;
.super {base}
.method public constructor <init>()V
    .locals 0
    invoke-direct {{p0}}, {base}-><init>()V
    return-void
.end method
'''
    for signature, words in signatures.items():
        registers = ', '.join(f'p{i + 1}' for i in range(words))
        returned = ('    move-result-wide v0\n    return-wide v0'
                    if signature.endswith('J') else '    return-void')
        source += f'''
.method public {signature}
    .locals 2
    invoke-static {{{registers}}}, Lio/androidcontainer/server/PolicyControl;->{signature}
{returned}
.end method
'''
    return source


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'NetworkDex.java')]
    subprocess.run([*java, 'extract', reference, OUT / 'startup.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'startup.dex'], check=True)
    subprocess.run([*java, 'policy-api', public, OUT / 'policy-api.dex'], check=True)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'policy-api.dex'], check=True)
    target = smali / 'com/android/server/SystemServer.smali'
    target.write_text(patch(target.read_text()))
    local = smali / 'io/androidcontainer/server/PolicyLocal.smali'
    local.parent.mkdir(parents=True, exist_ok=True)
    local.write_text(policy_local((smali / 'com/android/server/net/NetworkPolicyManagerInternal.smali').read_text()))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'startup-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'replace', reference, output, OUT / 'startup-patched.dex',
                    OUT / 'removed.txt'], check=True)
    return {'removed_classes': (OUT / 'removed.txt').read_text().splitlines(),
            'startup_adaptations': ['createManagement', 'createVpn', 'PolicyControl.create', 'remove old control startup',
                                    'unconditional guest Wi-Fi capability endpoint; no hardware feature added'],
            'public_policy_api': 'QPR3 NetworkPolicyManagerInternal; generated self-written PolicyLocal adapter',
            'remaining': 'sample SystemServer startup policy and unselected services',
            'backend': 'self-written guest-only Binder controls/policy; no netd, firewall, routing, VPN or quota enforcement'}

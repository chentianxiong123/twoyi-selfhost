"""Public QPR3 startup family and guest-owned network policy boundary."""
import os
from pathlib import Path
import re
import shutil
import subprocess

import startup33

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/network33'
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
    subprocess.run([*java, 'extract', public, OUT / 'startup.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'startup.dex'], check=True)
    subprocess.run([*java, 'policy-api', public, OUT / 'policy-api.dex'], check=True)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'policy-api.dex'], check=True)
    target = smali / 'com/android/server/SystemServer.smali'
    source, changes = startup33.patch(target.read_text())
    target.write_text(source)
    manager = smali / 'com/android/server/SystemServiceManager.smali'
    manager.write_text(startup33.manager(manager.read_text()))
    local = smali / 'io/androidcontainer/server/PolicyLocal.smali'
    local.parent.mkdir(parents=True, exist_ok=True)
    local.write_text(policy_local((smali / 'com/android/server/net/NetworkPolicyManagerInternal.smali').read_text()))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'startup-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'replace', reference, output, OUT / 'startup-patched.dex',
                    OUT / 'removed.txt'], check=True)
    return {'removed_classes': (OUT / 'removed.txt').read_text().splitlines(),
            'startup_source': 'fixed public QPR3 SystemServer (12 classes) and SystemServiceManager (3 classes)',
            'startup_adaptations': changes,
            'manager_adaptation': 'self-written getBootElapsedTimeForDiagnostics(J)J for remaining UserController',
            'absent_lifecycles': sorted(startup33.OMITTED),
            'public_policy_api': 'QPR3 NetworkPolicyManagerInternal; generated self-written PolicyLocal adapter',
            'remaining': 'sample AMS/ProcessList/ActiveServices and other unselected services; SystemUI/resources/HALs',
            'backend': 'self-written guest-only Binder controls/policy; no netd, firewall, routing, VPN or quota enforcement'}

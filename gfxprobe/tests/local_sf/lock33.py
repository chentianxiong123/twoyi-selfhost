"""Replace the complete public QPR3 LockSettingsService class family."""
import os
from pathlib import Path
import re
import shutil
import subprocess

from process33 import change, once

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/lock33'
SERVICE = 'Lcom/android/server/locksettings/LockSettingsService;'
PROFILE = 'Lio/androidcontainer/server/LockProfile;'
UNAVAILABLE = f'    invoke-static {{}}, {PROFILE}->credentialsUnavailable()V\n'


def prefix(body):
    match = re.search(r'^    [.]registers \d+\n', body, re.M)
    if not match:
        raise RuntimeError('Unexpected public lock method registers')
    return body[:match.end()] + '\n' + UNAVAILABLE + body[match.end():]


def patch(name, source):
    if re.search(r'twoyi|shouldSkipKeystoreUnlockWork', source, re.I):
        raise RuntimeError('Lock input must be the pinned public QPR3 family')
    changes = []

    def method(signature, transform):
        nonlocal source
        source = change(source, signature, transform)
        changes.append(signature)

    if name == 'LockSettingsService':
        anchor = f'    invoke-virtual {{p0, v1}}, {SERVICE}->checkWritePermission(I)V\n'
        method('systemReady()V', lambda body: once(body, anchor, anchor +
               f'    invoke-static {{p0}}, {PROFILE}->configure(Ljava/lang/Object;)V\n'))
        # This profile has no profile Keystore. The public onUnlockUser Runnable,
        # cleanup, notification and no-SP-token branches all remain unchanged.
        method('ensureProfileKeystoreUnlocked(I)V', lambda body: f'''    .locals 0
    invoke-static {{p1}}, {PROFILE}->onUserUnlocked(I)V
    return-void
''')
        # Public Binder permission gates stay before these internal operations.
        # Reject before any credential/SP/escrow state or key backend is touched.
        for signature in (
            'setLockCredentialInternal(Lcom/android/internal/widget/LockscreenCredential;Lcom/android/internal/widget/LockscreenCredential;IZ)Z',
            'initializeSyntheticPasswordLocked([BLcom/android/internal/widget/LockscreenCredential;I)Lcom/android/server/locksettings/SyntheticPasswordManager$AuthenticationToken;',
            'addEscrowToken([BIILcom/android/internal/widget/LockPatternUtils$EscrowTokenStateChangeCallback;)J',
            'setLockCredentialWithTokenInternalLocked(Lcom/android/internal/widget/LockscreenCredential;J[BI)Z',
            'unlockUserWithToken(J[BI)Z',
        ):
            method(signature, prefix)
        signature = 'doVerifyCredential(Lcom/android/internal/widget/LockscreenCredential;ILcom/android/internal/widget/ICheckCredentialProgressCallback;I)Lcom/android/internal/widget/VerifyCredentialResponse;'
        anchor = '    const/16 v0, -0x270f\n'
        # Preserve the public null/empty validation as well as caller checks.
        method(signature, lambda body: once(body, anchor, UNAVAILABLE + '\n' + anchor))
        anchor = f'    invoke-virtual/range {{p0 .. p1}}, {SERVICE}->checkWritePermission(I)V\n'
        method('resetKeyStore(I)V', lambda body: once(body, anchor, anchor + UNAVAILABLE))
    elif name == 'LockSettingsService$DeviceProvisionedObserver':
        anchor = ('    move-result-object p0\n\n'
                  '    invoke-interface {p0}, Landroid/service/gatekeeper/IGateKeeperService;->reportDeviceSetupComplete()V')
        method('reportDeviceSetupComplete()V', lambda body: once(body, anchor,
               '    move-result-object p0\n\n'
               '    if-nez p0, :container_gatekeeper_present\n'
               f'    invoke-static {{}}, {PROFILE}->gatekeeperAbsent()V\n'
               '    return-void\n'
               '    :container_gatekeeper_present\n'
               '    invoke-interface {p0}, Landroid/service/gatekeeper/IGateKeeperService;->reportDeviceSetupComplete()V'))
    return source, changes


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    subprocess.run([*java, 'locks-extract', public, OUT / 'lock.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'lock.dex'], check=True)
    changes = {}
    for target in sorted(smali.rglob('*.smali')):
        source, methods = patch(target.stem, target.read_text())
        if methods:
            target.write_text(source)
            changes[target.stem] = methods
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'lock-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'locks-replace', reference, output, OUT / 'lock-patched.dex'], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 28,
            'old_classes_replaced': 28, 'adapted_methods': changes,
            'profile': 'none-user0-v1; requires plain-user0-v1, no stored credential or SP handle',
            'backends': 'guest GateKeeper/Keystore absent; credential and token operations unsupported',
            'permissions_and_user_unlock_runnable': 'public QPR3, unchanged'}

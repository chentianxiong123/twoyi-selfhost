"""Replace the complete notification package with the pinned public QPR3 DEX."""
import os
from pathlib import Path
import re
import shutil
import subprocess

from process33 import change, once

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/notification33'
SERVICE = 'Lcom/android/server/notification/NotificationManagerService;'
EFFECTS = 'Lio/androidcontainer/server/NotificationEffects;'


def audio_guard(body, result):
    # Existing low local v0 is dead at entry; do not change parameter registers.
    match = re.search(r'^    [.]registers \d+\n', body, re.M)
    if not match:
        raise RuntimeError('Unexpected public notification registers')
    guard = (f'\n    iget-object v0, p0, {SERVICE}->mAudioManager:Landroid/media/AudioManager;\n'
             '    if-nez v0, :container_audio_present\n' + result +
             '    :container_audio_present\n')
    # Insert after annotations, which must precede instructions.
    annotation = list(re.finditer(r'^    [.]end annotation\n', body, re.M))
    end = annotation[-1].end() if annotation else match.end()
    return body[:end] + guard + body[end:]


def patch(name, source):
    if re.search(r'twoyi|coreUiEffectsUnavailable', source, re.I):
        raise RuntimeError('Notification input must be the pinned public QPR3 package')
    changes = []

    def method(signature, transform):
        nonlocal source
        source = change(source, signature, transform)
        changes.append(signature)

    if name == 'NotificationManagerService':
        def phase(body):
            anchor = f'    iput-object p1, p0, {SERVICE}->mAudioManagerInternal:Landroid/media/AudioManagerInternal;\n'
            body = once(body, anchor, anchor +
                        f'    invoke-static {{p0}}, {EFFECTS}->configure(Ljava/lang/Object;)V\n')
            anchor = '    const/16 v0, 0x1f4\n'
            return once(body, anchor,
                        f'    invoke-static {{p0, p1}}, {EFFECTS}->phase(Ljava/lang/Object;I)V\n' + anchor)
        method('onBootPhase(ILandroid/os/Looper;)V', phase)
        # Keep public record cleanup and Binder identity restoration. Only avoid
        # dereferencing a facade whose audio playback backend is absent.
        anchor = f'    iput-object v0, p0, {SERVICE}->mSoundNotificationKey:Ljava/lang/String;\n'
        method('clearSoundLocked()V', lambda body: once(body, anchor, anchor +
               f'    iget-object v0, p0, {SERVICE}->mAudioManager:Landroid/media/AudioManager;\n'
               '    if-nez v0, :container_audio_present\n'
               '    return-void\n'
               '    :container_audio_present\n'))
        # Retain the telephony off-hook state before handling absent audio.
        anchor = '    invoke-virtual {p0}, Landroid/media/AudioManager;->getMode()I\n'
        method('isInCall()Z', lambda body: once(body, anchor,
               '    if-nez p0, :container_audio_present\n'
               '    const/4 p0, 0x0\n'
               '    return p0\n'
               '    :container_audio_present\n' + anchor))
        method('playSound(Lcom/android/server/notification/NotificationRecord;Landroid/net/Uri;)Z',
               lambda body: audio_guard(body, '    const/4 v0, 0x0\n    return v0\n'))
        method('playInCallNotification()V', lambda body: audio_guard(body, '    return-void\n'))
    return source, changes


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    subprocess.run([*java, 'notifications-extract', public, OUT / 'notification.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'notification.dex'], check=True)
    changes = {}
    for target in sorted(smali.rglob('*.smali')):
        source, methods = patch(target.stem, target.read_text())
        if methods:
            target.write_text(source)
            changes[target.stem] = methods
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'notification-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'notifications-replace', reference, output,
                    OUT / 'notification-patched.dex'], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 232,
            'old_classes_replaced': 232, 'public_methods': 2337, 'adapted_methods': changes,
            'profile': 'visual-user0-v1; own unavailable-audio status; no audio/vibrator backend or hardware LED output',
            'permissions_channels_ranking_listeners_zen': 'public QPR3, unchanged',
            'test_only': 'check-services fixture grants POST_NOTIFICATIONS to guest HOME at phase600'}

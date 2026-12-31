"""Replace the complete UserController family with pinned public QPR3."""
import os
from pathlib import Path
import shutil
import subprocess

from process33 import change, once

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/user33'
SIGNATURE = 'finishUserBoot(Lcom/android/server/am/UserState;Landroid/content/IIntentReceiver;)V'


def patch(source):
    if any(word in source for word in ('twoyi', 'getBootElapsedTimeForDiagnostics',
                                      'unlockSystemUserBeforeHome', 'sendOrDeferBootCompleted')):
        raise RuntimeError('User input must be the pinned public QPR3 family')
    anchor = '    invoke-static {v1, v6, v4, v5}, Lcom/android/internal/util/FrameworkStatsLog;->write(IIJ)V\n'
    # Preserve the public stats event and all user/broadcast transitions. Only
    # the subsequent slow-boot diagnostic uses container rather than host age.
    return change(source, SIGNATURE, lambda body: once(body, anchor, anchor +
                  '    invoke-static {v4, v5}, Lio/androidcontainer/server/StartupPolicy;->elapsedSinceStart(J)J\n'
                  '    move-result-wide v4\n'))


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    subprocess.run([*java, 'users-extract', public, OUT / 'users.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'users.dex'], check=True)
    target = smali / 'com/android/server/am/UserController.smali'
    target.write_text(patch(target.read_text()))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'users-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'users-replace', reference, output, OUT / 'users-patched.dex'], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 32,
            'old_classes_replaced': 32, 'adapted_methods': [SIGNATURE],
            'adaptation': 'container elapsed time for slow-boot diagnostic only',
            'user_state_and_broadcasts': 'public QPR3; no early unlock or deferred boot additions',
            'storage': 'existing plain-user0-v1; no guest encryption or additional users'}

"""Use the complete public QPR3 window/task-management package."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/window33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'windows.dex'
    subprocess.run([*java, 'windows-extract', public, dex], check=True)
    subprocess.run([*java, 'windows-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 1265,
            'old_classes_replaced': 1268, 'public_methods': 10982, 'adapted_methods': {},
            'removed_classes': ['com.android.server.wm.HostMessenger',
                                'com.android.server.wm.HostMessenger$$ExternalSyntheticLambda0',
                                'com.android.server.wm.TwoyiBootCompletionPolicy'],
            'boot_completion': 'public user/AMS broadcast sequence; no private host socket notification',
            'window_task_insets_policy': 'unmodified public QPR3 package',
            'backend': 'existing authenticated input and GPU/SurfaceFlinger bridges',
            'remaining': 'sample SystemUI/resources, display adapter and power/keyguard policy'}

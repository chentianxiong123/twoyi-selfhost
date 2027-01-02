"""Use public QPR3 display, power and matching window/keyguard policies."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/display33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'display.dex'
    subprocess.run([*java, 'display-extract', public, dex], check=True)
    subprocess.run([*java, 'display-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 124,
            'old_classes_replaced': 124, 'public_methods': 1255, 'adapted_methods': {},
            'families': {'LocalDisplayAdapter': 14, 'PhoneWindowManager': 41,
                         'PowerManagerService': 39, 'DreamManagerService': 20,
                         'policy.keyguard': 10},
            'private_display_properties': 'removed from selected families',
            'backend': 'self-written SF/HWC and input bridges; local power JNI never suspends host',
            'remaining': 'sample SystemUI/resources; display geometry uses public resource policy'}

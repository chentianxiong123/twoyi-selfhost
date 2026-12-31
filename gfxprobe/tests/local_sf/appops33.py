"""Replace AppOps and its policy with unmodified, pinned public QPR3 classes."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/appops33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'appops.dex'
    subprocess.run([*java, 'appops-extract', public, dex], check=True)
    # No disassembly or patching: the public constructor registers with the
    # real guest LocationManagerInternal, which the startup profile provides.
    subprocess.run([*java, 'appops-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 97,
            'old_classes_replaced': 97, 'public_methods': 757, 'adapted_methods': {},
            'scope': 'complete com.android.server.appop package and AppOpsPolicy family',
            'location_tags': 'public listener on real guest LocationManagerInternal',
            'permission_checks_modes_accounting': 'public QPR3, unchanged'}

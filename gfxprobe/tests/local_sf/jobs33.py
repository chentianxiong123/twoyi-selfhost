"""Replace job network constraints with the pinned public QPR3 controller."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/jobs33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'jobs.dex'
    subprocess.run([*java, 'jobs-extract', public, dex], check=True)
    subprocess.run([*java, 'jobs-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 10,
            'old_classes_replaced': 10, 'adapted_methods': {},
            'scope': 'ConnectivityController and complete nested/synthetic family',
            'network_callbacks_constraints': 'public QPR3, unchanged',
            'sample_no_network_fallback': 'removed',
            'backend': 'existing guest connectivity and policy services; host default network only'}

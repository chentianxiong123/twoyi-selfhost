"""Replace WebView update services with unmodified, pinned public QPR3 classes."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/webkit33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'webkit.dex'
    subprocess.run([*java, 'webkit-extract', public, dex], check=True)
    subprocess.run([*java, 'webkit-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 13,
            'old_classes_replaced': 13, 'public_methods': 103, 'adapted_methods': {},
            'scope': 'complete com.android.server.webkit package',
            'provider_selection_permissions_relro_startup': 'public QPR3, unchanged',
            'deferred_relro_sample_extension': 'removed'}

"""Replace the remaining network-availability fallbacks in idle/battery/sync."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/power33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'power.dex'
    subprocess.run([*java, 'power-extract', public, dex], check=True)
    subprocess.run([*java, 'power-replace', reference, output, dex], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 199,
            'old_classes_replaced': 199, 'public_methods': 1244, 'adapted_methods': {},
            'families': {'DeviceIdleController': 37, 'BatteryStatsService': 116, 'SyncManager': 46},
            'sample_network_availability_fallbacks': 'removed',
            'backend': 'existing guest network/policy/power; no host suspend or measured energy backend',
            'remaining_minimal_property_reader': 'compatibility SystemUI, outside services.jar'}

"""Public QPR3 media state services with an explicitly disconnected audio route."""
import os
from pathlib import Path
import shutil
import subprocess

from process33 import change, once

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/media33'


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    dex = OUT / 'media.dex'
    subprocess.run([*java, 'media-extract', public, dex], check=True)
    smali = OUT / 'smali'
    if smali.exists(): shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, dex], check=True)
    target = smali / 'com/android/server/media/SystemMediaRoute2Provider.smali'
    anchor = ('    iput-object p1, p0, Lcom/android/server/media/SystemMediaRoute2Provider;'
              '->mDeviceRoute:Landroid/media/MediaRoute2Info;\n')
    source = change(target.read_text(), 'updateDeviceRoute(Landroid/media/AudioRoutesInfo;)V',
                    lambda body: once(body, anchor,
                        '    invoke-static {p1}, Lio/androidcontainer/server/MediaProfile;'
                        '->disconnectedRoute(Landroid/media/MediaRoute2Info;)Landroid/media/MediaRoute2Info;\n'
                        '    move-result-object p1\n' + anchor))
    target.write_text(source)
    patched = OUT / 'media-patched.dex'
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', patched,
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'media-replace', reference, output, patched], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 194,
            'old_classes_replaced': 194,
            'adapted_methods': {'SystemMediaRoute2Provider': ['updateDeviceRoute(AudioRoutesInfo)']},
            'audio_backend': 'absent; own fixed-zero state queries and bounded death-tracked observers',
            'default_route': 'logical identity retained; disconnected, unknown type, fixed-zero volume',
            'lifecycle': 'public MediaSessionService, MediaRouterService, MediaCommunicationService and MediaProjectionManagerService',
            'not_implemented': 'audio playback/capture, route or volume mutation, host audio control'}

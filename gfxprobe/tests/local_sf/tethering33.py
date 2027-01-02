"""Public QPR3 tethering Binder ABI; guest-owned absent-backend service."""
import json
import os
from pathlib import Path
import shutil
import subprocess

import connectivity33
import framework33
import java_cache
from runtime33 import digest

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/tethering33'
FRAMEWORK = 'apex/com.android.tethering/javalib/framework-tethering.jar'
SERVICE = connectivity33.SERVICE

# Self-written initializer: this profile publishes exactly these two services.
# No dormant sample constructors or disabled hardware services are retained here.
INITIALIZER = '''.class public final Lcom/android/server/ConnectivityServiceInitializer;
.super Lcom/android/server/SystemService;
.field private final connectivity:Landroid/os/IBinder;
.field private final tethering:Landroid/os/IBinder;
.method public constructor <init>(Landroid/content/Context;)V
    .locals 1
    invoke-direct {p0, p1}, Lcom/android/server/SystemService;-><init>(Landroid/content/Context;)V
    new-instance v0, Lio/androidcontainer/server/ConnectivityBinder;
    invoke-direct {v0, p1}, Lio/androidcontainer/server/ConnectivityBinder;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/android/server/ConnectivityServiceInitializer;->connectivity:Landroid/os/IBinder;
    new-instance v0, Lio/androidcontainer/server/TetheringBinder;
    invoke-direct {v0, p1}, Lio/androidcontainer/server/TetheringBinder;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/android/server/ConnectivityServiceInitializer;->tethering:Landroid/os/IBinder;
    return-void
.end method
.method public onStart()V
    .locals 3
    const/4 v2, 0x0
    iget-object v0, p0, Lcom/android/server/ConnectivityServiceInitializer;->connectivity:Landroid/os/IBinder;
    const-string v1, "connectivity"
    invoke-virtual {p0, v1, v0, v2}, Lcom/android/server/SystemService;->publishBinderService(Ljava/lang/String;Landroid/os/IBinder;Z)V
    iget-object v0, p0, Lcom/android/server/ConnectivityServiceInitializer;->tethering:Landroid/os/IBinder;
    const-string v1, "tethering"
    invoke-virtual {p0, v1, v0, v2}, Lcom/android/server/SystemService;->publishBinderService(Ljava/lang/String;Landroid/os/IBinder;Z)V
    return-void
.end method
'''


def prepare(stats_service):
    public = connectivity33.public_api('framework-tethering.jar')
    outputs = {FRAMEWORK: OUT / Path(FRAMEWORK).name, SERVICE: OUT / Path(SERVICE).name}
    java_cache.run(OUT, inputs=[public, stats_service, Path(__file__),
                              Path(connectivity33.__file__), HERE / 'ConnectivityDex.java',
                              *java_cache.java_inputs()],
                   outputs=[*outputs.values(), OUT / 'sources.json'],
                   build=lambda: _prepare(stats_service, public))
    return outputs


def _prepare(stats_service, public_framework):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ConnectivityDex.java')]
    shutil.rmtree(OUT / 'public', ignore_errors=True)
    subprocess.run([*java, 'tether-extract-api', public_framework, OUT / 'public.dex'], check=True)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar', 'd', '-j', '2',
                    '-o', OUT / 'public', OUT / 'public.dex'], check=True)
    for name, count in [('ITetheringConnector', 11), ('ITetheringEventCallback', 8), ('IIntResultListener', 1)]:
        public = connectivity33.abi(OUT / 'public', name)
        if len(public[0]) != count or len(public[1]) != count:
            raise RuntimeError('Unexpected pinned public tethering ABI: ' + name)
    smali = OUT / 'init'
    shutil.rmtree(smali, ignore_errors=True)
    smali.mkdir()
    (smali / 'Initializer.smali').write_text(INITIALIZER)
    (smali / 'TetheringBinder.smali').write_text(connectivity33.adapter(
        (OUT / 'public/android/net/ITetheringConnector.smali').read_text(),
        interface='android/net/ITetheringConnector', name='Tethering', count=11))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar', 'a', '-j', '1',
                    '-a', '29', '-o', OUT / 'service.dex', *sorted(smali.glob('*.smali'))], check=True)
    shutil.copyfile(public_framework, OUT / Path(FRAMEWORK).name)
    subprocess.run([*java, 'tether-service', stats_service, OUT / Path(SERVICE).name,
                    OUT / 'service.dex', OUT / 'service-removed.txt'], check=True)
    (OUT / 'sources.json').write_text(json.dumps({
        'public_source': framework33.URL, 'archive_sha256': framework33.SHA256,
        'public_framework_tethering_sha256': connectivity33.PUBLIC_COMPONENTS['framework-tethering.jar'],
        'public_aidl_methods': {'ITetheringConnector': 11, 'ITetheringEventCallback': 8, 'IIntResultListener': 1},
        'input_stats_service_sha256': digest(stats_service),
        'base': 'complete pinned public QPR3 framework and service; no reference JAR input',
        'outputs': {path: digest(OUT / Path(path).name) for path in (FRAMEWORK, SERVICE)},
        'removed_classes': (OUT / 'service-removed.txt').read_text().splitlines(),
        'rewritten_initializer': 'ConnectivityServiceInitializer; self-written two-service publication',
        'scope': 'no tethering backend; permission failures via oneway callbacks; bounded guest callback lifecycle; no host controls',
    }, ensure_ascii=False, indent=2) + '\n')
    return {FRAMEWORK: OUT / Path(FRAMEWORK).name, SERVICE: OUT / Path(SERVICE).name}

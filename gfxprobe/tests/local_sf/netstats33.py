"""Complete public QPR3 netstats framework and our capability service."""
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
OUT = HERE.parents[1] / 'out/local/netstats33'
FRAMEWORK = 'apex/com.android.tethering/javalib/framework-connectivity-t.jar'
SERVICE = connectivity33.SERVICE
PUBLIC_SHA = connectivity33.PUBLIC_COMPONENTS['framework-connectivity-t.jar']

# Written here, not derived from the sample initializer. There is no kernel
# accounting backend to start or pretend to poll at a later boot phase.
INITIALIZER = '''.class public final Lcom/android/server/NetworkStatsServiceInitializer;
.super Lcom/android/server/SystemService;
.field private final service:Landroid/os/IBinder;
.method public constructor <init>(Landroid/content/Context;)V
    .locals 1
    invoke-direct {p0, p1}, Lcom/android/server/SystemService;-><init>(Landroid/content/Context;)V
    new-instance v0, Lio/androidcontainer/server/StatsBinder;
    invoke-direct {v0, p1}, Lio/androidcontainer/server/StatsBinder;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/android/server/NetworkStatsServiceInitializer;->service:Landroid/os/IBinder;
    return-void
.end method
.method public onStart()V
    .locals 3
    iget-object v0, p0, Lcom/android/server/NetworkStatsServiceInitializer;->service:Landroid/os/IBinder;
    const-string v1, "netstats"
    const/4 v2, 0x0
    invoke-virtual {p0, v1, v0, v2}, Lcom/android/server/SystemService;->publishBinderService(Ljava/lang/String;Landroid/os/IBinder;Z)V
    invoke-virtual {p0}, Lcom/android/server/SystemService;->getContext()Landroid/content/Context;
    move-result-object v0
    invoke-static {v0}, Landroid/net/TrafficStats;->init(Landroid/content/Context;)V
    return-void
.end method
'''


def prepare(connectivity_service):
    public = connectivity33.public_api('framework-connectivity-t.jar')
    outputs = {FRAMEWORK: OUT / Path(FRAMEWORK).name, SERVICE: OUT / Path(SERVICE).name}
    java_cache.run(OUT, inputs=[public, connectivity_service, Path(__file__),
                              Path(connectivity33.__file__), HERE / 'ConnectivityDex.java',
                              *java_cache.java_inputs()],
                   outputs=[*outputs.values(), OUT / 'sources.json'],
                   build=lambda: _prepare(connectivity_service, public))
    return outputs


def _prepare(connectivity_service, public_framework):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ConnectivityDex.java')]
    shutil.rmtree(OUT / 'public', ignore_errors=True)
    subprocess.run([*java, 'stats-extract-api', public_framework, OUT / 'public.dex'], check=True)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar', 'd', '-j', '2',
                    '-o', OUT / 'public', OUT / 'public.dex'], check=True)
    for name, count in [('INetworkStatsService', 17), ('INetworkStatsSession', 10)]:
        public = connectivity33.abi(OUT / 'public', name)
        if len(public[0]) != count or len(public[1]) != count:
            raise RuntimeError('Unexpected pinned public network statistics ABI: ' + name)
    smali = OUT / 'init'
    shutil.rmtree(smali, ignore_errors=True)
    smali.mkdir()
    (smali / 'Initializer.smali').write_text(INITIALIZER)
    (smali / 'StatsBinder.smali').write_text(connectivity33.adapter(
        (OUT / 'public/android/net/INetworkStatsService.smali').read_text(),
        interface='android/net/INetworkStatsService', name='Stats', count=17))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar', 'a', '-j', '1',
                    '-a', '29', '-o', OUT / 'service.dex', *sorted(smali.glob('*.smali'))], check=True)
    shutil.copyfile(public_framework, OUT / Path(FRAMEWORK).name)
    subprocess.run([*java, 'stats-service', connectivity_service, OUT / Path(SERVICE).name,
                    OUT / 'service.dex', OUT / 'service-removed.txt'], check=True)
    (OUT / 'sources.json').write_text(json.dumps({
        'public_source': framework33.URL, 'archive_sha256': framework33.SHA256,
        'public_framework_connectivity_t_sha256': PUBLIC_SHA,
        'public_aidl_methods': {'INetworkStatsService': 17, 'INetworkStatsSession': 10},
        'input_connectivity_service_sha256': digest(connectivity_service),
        'base': 'complete pinned public QPR3 framework and service; no reference JAR input',
        'outputs': {path: digest(OUT / Path(path).name) for path in (FRAMEWORK, SERVICE)},
        'removed_classes': (OUT / 'service-removed.txt').read_text().splitlines(),
        'rewritten_initializer': 'com.android.server.NetworkStatsServiceInitializer; self-written publication only',
        'scope': 'shared Linux UID; byte/packet counters UNSUPPORTED, no history, provider, quota or per-guest-UID attribution',
    }, ensure_ascii=False, indent=2) + '\n')
    return {FRAMEWORK: OUT / Path(FRAMEWORK).name, SERVICE: OUT / Path(SERVICE).name}

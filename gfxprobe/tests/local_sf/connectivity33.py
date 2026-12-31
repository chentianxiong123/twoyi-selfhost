"""Public QPR3 connectivity AIDL plus a self-written host-default observation service."""
import os
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

import framework33
from runtime33 import CACHE, digest

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/connectivity33'
FRAMEWORK = 'apex/com.android.tethering/javalib/framework-connectivity.jar'
SERVICE = 'apex/com.android.tethering/javalib/service-connectivity.jar'
PUBLIC_SHA = '2edf7c35fee49a193a829a7c9fb47c0716bfa636a4bc0c002614d2ec5b69e00f'
CAPEX_SHA = '7f99d9abb72fae9f53fdd6bfb81dd60d8c43047c9b08278578c2e4dde04ab681'
PUBLIC_COMPONENTS = {
    'framework-connectivity.jar': PUBLIC_SHA,
    'framework-connectivity-t.jar': '40561ccccb7e0e6ed5fbbfe174cb9fd574ccafee9831a5cc915c65c3bc80f040',
    'framework-tethering.jar': '22e5a6e163230b924b386b83636407c21cad6e89dd4736c1995e5ef6aa853b11',
}


def public_api(name='framework-connectivity.jar'):
    expected = PUBLIC_COMPONENTS[name]
    output = CACHE / 'qpr3-connectivity' / name
    if not output.exists():
        framework33.prepare()  # Fetches/verifies the fixed public GSI when necessary.
        archive = CACHE / framework33.ARCHIVE
        if digest(archive) != framework33.SHA256:
            raise RuntimeError('Unexpected public GSI archive')
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='connectivity-', dir=CACHE) as temp:
            work = Path(temp)
            with zipfile.ZipFile(archive) as z, z.open('system.img') as source, (work / 'system.img').open('wb') as dest:
                shutil.copyfileobj(source, dest, 1024 * 1024)
            subprocess.run(['/usr/sbin/debugfs', '-R',
                            f'dump /system/apex/com.android.tethering.capex {work}/tethering.capex',
                            work / 'system.img'], check=True)
            if digest(work / 'tethering.capex') != CAPEX_SHA:
                raise RuntimeError('Unexpected QPR3 tethering APEX')
            with zipfile.ZipFile(work / 'tethering.capex') as z:
                (work / 'tethering.apex').write_bytes(z.read('original_apex'))
            with zipfile.ZipFile(work / 'tethering.apex') as z:
                (work / 'payload.img').write_bytes(z.read('apex_payload.img'))
            for component, sha in PUBLIC_COMPONENTS.items():
                subprocess.run(['/usr/sbin/debugfs', '-R',
                                f'dump /javalib/{component} {work}/{component}',
                                work / 'payload.img'], check=True)
                if digest(work / component) != sha:
                    raise RuntimeError('Unexpected public connectivity component: ' + component)
            for component in PUBLIC_COMPONENTS:
                shutil.copyfile(work / component, output.parent / component)
    if digest(output) != expected:
        raise RuntimeError('Corrupt public connectivity API cache')
    return output


def adapter(source, interface='android/net/IConnectivityManager', name='Connectivity', count=85):
    signatures = [line.split()[-1] for line in source.splitlines() if line.startswith('.method public abstract ')]
    if len(signatures) != count or len(set(signatures)) != count:
        raise RuntimeError('Unexpected public connectivity API')
    binder = f'Lio/androidcontainer/server/{name}Binder;'
    control = f'Lio/androidcontainer/server/{name}Control;'
    result = f'''.class public final {binder}
.super L{interface}$Stub;
.field private final control:{control}
.method public constructor <init>(Landroid/content/Context;)V
    .locals 1
    invoke-direct {{p0}}, L{interface}$Stub;-><init>()V
    new-instance v0, {control}
    invoke-direct {{v0, p1}}, {control}-><init>(Landroid/content/Context;)V
    iput-object v0, p0, {binder}->control:{control}
    return-void
.end method
'''
    wrappers = {'I': ('Integer', 'int'), 'Z': ('Boolean', 'boolean'), 'J': ('Long', 'long')}
    for signature in signatures:
        name, rest = signature.split('(', 1)
        args, returns = rest.split(')', 1)
        types = re.findall(r'\[*L[^;]+;|\[*[ZBSCIJFD]', args)
        if ''.join(types) != args:
            raise RuntimeError('Unexpected parameter types: ' + signature)
        lines = [f'.method public {signature}', '    .locals 6',
                 f'    iget-object v0, p0, {binder}->control:{control}',
                 f'    const/16 v2, {len(types)}', '    new-array v1, v2, [Ljava/lang/Object;']
        param = 1
        for index, kind in enumerate(types):
            if kind in wrappers:
                wrapper, _ = wrappers[kind]
                end = param + (kind == 'J')
                lines += [f'    invoke-static/range {{p{param} .. p{end}}}, '
                          f'Ljava/lang/{wrapper};->valueOf({kind})Ljava/lang/{wrapper};',
                          '    move-result-object v3']
            else:
                lines += [f'    move-object/from16 v3, p{param}']
            lines += [f'    const/16 v2, {index}', '    aput-object v3, v1, v2']
            param += 2 if kind == 'J' else 1
        lines += [f'    const-string v2, "{name}"',
                  f'    invoke-virtual {{v0, v2, v1}}, {control}->call(Ljava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;']
        if returns == 'V':
            lines += ['    return-void']
        elif returns in wrappers:
            wrapper, unbox = wrappers[returns]
            lines += ['    move-result-object v0', f'    check-cast v0, Ljava/lang/{wrapper};',
                      f'    invoke-virtual {{v0}}, Ljava/lang/{wrapper};->{unbox}Value(){returns}',
                      '    move-result-wide v0' if returns == 'J' else '    move-result v0',
                      '    return-wide v0' if returns == 'J' else '    return v0']
        else:
            lines += ['    move-result-object v0', f'    check-cast v0, {returns}', '    return-object v0']
        result += '\n' + '\n'.join([*lines, '.end method']) + '\n'
    return result


def abi(folder, name='IConnectivityManager'):
    base = folder / 'android/net'
    methods = {line.split()[-1] for line in (base / (name + '.smali')).read_text().splitlines()
               if line.startswith('.method public abstract ')}
    codes = set(re.findall(r'^.field .*TRANSACTION_.*$',
                          (base / (name + '$Stub.smali')).read_text(), re.M))
    return methods, codes


def prepare(root):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ConnectivityDex.java')]
    for name in ('public', 'sample', 'init'):
        shutil.rmtree(OUT / name, ignore_errors=True)
    for mode, source, name in [('extract-api', public_api(), 'public'),
                               ('extract-api', root / FRAMEWORK, 'sample'),
                               ('extract-init', root / SERVICE, 'init')]:
        subprocess.run([*java, mode, source, OUT / (name + '.dex')], check=True)
        subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                        'd', '-j', '2', '-o', OUT / name, OUT / (name + '.dex')], check=True)
    if abi(OUT / 'public') != abi(OUT / 'sample'):
        raise RuntimeError('Public/sample connectivity Binder ABI differs')
    source = OUT / 'init/com/android/server/ConnectivityServiceInitializer.smali'
    text = source.read_text()
    old = 'Lcom/android/server/TwoyiOfflineConnectivityService;'
    pattern = (r'new-instance (v\d+), ' + re.escape(old) + r'\s*'
               r'invoke-direct \{\1, (p\d+)\}, ' + re.escape(old) + r'-><init>\(Landroid/content/Context;\)V')
    text, count = re.subn(pattern, lambda m: f'new-instance {m[1]}, '
                         'Lio/androidcontainer/server/ConnectivityBinder;\n'
                         f'    invoke-direct {{{m[1]}, {m[2]}}}, '
                         'Lio/androidcontainer/server/ConnectivityBinder;-><init>(Landroid/content/Context;)V', text)
    if count != 1:
        raise RuntimeError('Unexpected connectivity startup site')
    text = text.replace('Using Twoyi synthetic connectivity backend', 'Using container host-default connectivity observer')
    source.write_text(text)
    target = OUT / 'init/io/androidcontainer/server/ConnectivityBinder.smali'
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(adapter((OUT / 'public/android/net/IConnectivityManager.smali').read_text()))
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar', 'a', '-j', '1',
                    '-a', '29', '-o', OUT / 'service.dex', *sorted((OUT / 'init').rglob('*.smali'))], check=True)
    for mode, path, patch in [('framework', FRAMEWORK, 'public.dex'), ('service', SERVICE, 'service.dex')]:
        subprocess.run([*java, mode, root / path, OUT / Path(path).name, OUT / patch,
                        OUT / (mode + '-removed.txt')], check=True)
    (OUT / 'sources.json').write_text(json.dumps({
        'public_source': framework33.URL, 'archive_sha256': framework33.SHA256,
        'public_framework_connectivity_sha256': PUBLIC_SHA, 'public_aidl_methods': 85,
        'outputs': {path: digest(OUT / Path(path).name) for path in (FRAMEWORK, SERVICE)},
        'removed_classes': (OUT / 'service-removed.txt').read_text().splitlines(),
        'scope': 'self-written default-network projection, callbacks and request matching; no host network controls',
        'remaining': 'sample tethering, stats, Wi-Fi, SystemServer startup and unselected class families',
    }, ensure_ascii=False, indent=2) + '\n')
    return {FRAMEWORK: OUT / Path(FRAMEWORK).name, SERVICE: OUT / Path(SERVICE).name}

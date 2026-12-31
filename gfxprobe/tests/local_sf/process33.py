"""Replace the complete public QPR3 AMS/process/service class families."""
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/process33'
POLICY = 'Lio/androidcontainer/server/ProcessPolicy;'


def change(source, signature, transform):
    pattern = r'^([.]method [^\n]* ' + re.escape(signature) + r'\n)(.*?)^([.]end method)'
    def apply(match):
        return match[1] + transform(match[2]) + match[3]
    result, count = re.subn(pattern, apply, source, flags=re.M | re.S)
    if count != 1:
        raise RuntimeError('Unexpected public process method: ' + signature)
    return result


def once(source, old, new):
    if source.count(old) != 1:
        raise RuntimeError('Unexpected public process anchor: ' + old)
    return source.replace(old, new)


def patch(name, source):
    if re.search(r'twoyi|EarlySystemUserHomeStarter', source, re.I):
        raise RuntimeError('Process input must be the pinned public QPR3 family')
    changed = []
    def method(signature, transform):
        nonlocal source
        source = change(source, signature, transform)
        changed.append(signature)

    if name == 'ProcessList':
        method('writeLmkd(Ljava/nio/ByteBuffer;Ljava/nio/ByteBuffer;)Z',
               lambda body: f'''    .locals 1
    invoke-static {{p0, p1}}, {POLICY}->lmkdUnavailable(Ljava/nio/ByteBuffer;Ljava/nio/ByteBuffer;)Z
    move-result v0
    return v0
''')
        signature = 'startProcessLocked(Lcom/android/server/am/ProcessRecord;Lcom/android/server/am/HostingRecord;IZZLjava/lang/String;)Z'
        anchor = '    invoke-virtual {v15, v9}, Lcom/android/server/am/ProcessRecord;->setMountMode(I)V'
        method(signature, lambda body: once(body, anchor,
               f'    invoke-static {{v9}}, {POLICY}->checkMountMode(I)V\n\n' + anchor))
    elif name == 'ProcessList$KillHandler':
        anchor = '    iget v0, p1, Landroid/os/Message;->what:I'
        method('handleMessage(Landroid/os/Message;)V', lambda body: once(body, anchor, anchor + f'''
    const/16 v1, 0xfa1
    if-ne v0, v1, :container_dispatch
    invoke-static {{}}, {POLICY}->lmkdReconnectUnavailable()V
    return-void
    :container_dispatch
'''))
    elif name == 'ActiveServices':
        anchor = '    invoke-static {v1, v3, v5, v0}, Lcom/android/server/am/HostingRecord;->byAppZygote(Landroid/content/ComponentName;Ljava/lang/String;ILjava/lang/String;)Lcom/android/server/am/HostingRecord;\n\n    move-result-object v0'
        method('bringUpServiceLocked(Lcom/android/server/am/ServiceRecord;IZZZZZ)Ljava/lang/String;',
               lambda body: once(body, anchor, f'''    invoke-static/range {{v23 .. v23}}, {POLICY}->primaryForIsolated(Ljava/lang/Object;)Ljava/lang/Object;
    move-result-object v0
    check-cast v0, Lcom/android/server/am/HostingRecord;'''))
    elif name == 'ActivityManagerService':
        # SystemUI is started explicitly before the platform persistent-app pass.
        # Do not start a second copy of a persistent record that is already live.
        anchor = '    iget-object v0, v1, Lcom/android/server/am/ActivityManagerService;->mProcessList:Lcom/android/server/am/ProcessList;'
        signature = 'addAppLocked(Landroid/content/pm/ApplicationInfo;Ljava/lang/String;ZZILjava/lang/String;ZZLjava/lang/String;I)Lcom/android/server/am/ProcessRecord;'
        def persistent(body):
            end = re.search(r'^    (:\w+)\n(?:\s*[.]line \d+\n)?\s*return-object v2', body, re.M)
            if not end:
                raise RuntimeError('Unexpected persistent process return')
            return once(body, anchor, f'''    invoke-virtual {{v2}}, Lcom/android/server/am/ProcessRecord;->getPid()I
    move-result v0
    if-lez v0, :container_start_persistent
    invoke-virtual {{v2}}, Lcom/android/server/am/ProcessRecord;->isKilled()Z
    move-result v0
    if-nez v0, :container_start_persistent
    invoke-static {{}}, {POLICY}->persistentAlreadyRunning()V
    goto/16 {end[1]}
    :container_start_persistent
''' + anchor)
        method(signature, persistent)
    return source, changed


def adapt(reference, output, public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ProcessDex.java')]
    subprocess.run([*java, 'extract', public, OUT / 'process.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'process.dex'], check=True)
    changes = {}
    for target in sorted(smali.rglob('*.smali')):
        source, methods = patch(target.stem, target.read_text())
        if methods:
            target.write_text(source)
            changes[target.stem] = methods
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'process-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    subprocess.run([*java, 'replace', reference, output, OUT / 'process-patched.dex'], check=True)
    return {'source': 'fixed public QPR3 services.jar', 'public_classes': 139,
            'old_classes_replaced': 141, 'adapted_methods': changes,
            'backend': 'existing authenticated guest Zygote; shared Linux UID; no host lmkd/cgroup control',
            'home_startup': 'public systemReady sequence',
            'remaining': 'UserController and other unselected services still use the global compatibility property'}

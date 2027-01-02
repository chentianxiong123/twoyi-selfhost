"""Public QPR3 storage/startup plus self-written container service boundaries."""
import json
import os
from pathlib import Path
import re
import subprocess

import appops33
import display33
import framework33
import java_cache
import jobs33
import lock33
import media33
import network33
import notification33
import power33
import process33
import user33
import webkit33
import window33
from runtime33 import digest

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/services33'
PATH = 'system/framework/services.jar'
SERVICE = 'Lcom/android/server/StorageManagerService;'
BACKEND = 'Lio/androidcontainer/server/PlainStorage;'


def patch(source):
    changed = []

    def method(signature, body):
        nonlocal source
        pattern = r'^([.]method [^\n]* ' + re.escape(signature) + r'\n).*?^[.]end method'
        source, count = re.subn(pattern, lambda m: m[1] + body + '\n.end method', source, flags=re.S | re.M)
        if count != 1:
            raise RuntimeError('Unexpected public storage method: ' + signature)
        changed.append(signature)

    method('connectVold()V', f'''    .locals 1
    invoke-static {{}}, {BACKEND}->connect()Ljava/lang/Object;
    move-result-object v0
    check-cast v0, Landroid/os/IVold;
    iput-object v0, p0, {SERVICE}->mVold:Landroid/os/IVold;
    return-void''')
    # No reconnect queue for a daemon intentionally absent from this profile.
    # mDaemonConnected stays false: no reset/mount sequence or invented volumes.
    method('connectStoraged()V', '''    .locals 0
    return-void''')
    method('prepareUserStorageInternal(Ljava/lang/String;III)V', f'''    .locals 0
    invoke-static {{p1, p2, p3, p4}}, {BACKEND}->prepare(Ljava/lang/String;III)V
    return-void''')
    # Preserve the public permission gate, but propagate unsupported destruction
    # instead of allowing the platform's broad daemon-error catch to hide it.
    method('destroyUserStorage(Ljava/lang/String;II)V', f'''    .locals 1
    const-string v0, "android.permission.STORAGE_INTERNAL"
    invoke-virtual {{p0, v0}}, {SERVICE}->enforcePermission(Ljava/lang/String;)V
    const-string v0, "user-storage destruction"
    invoke-static {{v0}}, {BACKEND}->unsupported(Ljava/lang/String;)V
    return-void''')
    method('fstrim(ILandroid/os/IVoldTaskListener;)V', f'''    .locals 2
    const-string v0, "android.permission.MOUNT_FORMAT_FILESYSTEMS"
    invoke-virtual {{p0, v0}}, {SERVICE}->enforcePermission(Ljava/lang/String;)V
    sget v0, Landroid/system/OsConstants;->EOPNOTSUPP:I
    neg-int v0, v0
    new-instance v1, Landroid/os/PersistableBundle;
    invoke-direct {{v1}}, Landroid/os/PersistableBundle;-><init>()V
    invoke-virtual {{p0, p2, v0, v1}}, {SERVICE}->dispatchOnFinished(Landroid/os/IVoldTaskListener;ILandroid/os/PersistableBundle;)V
    return-void''')
    if 'Twoyi' in source or 'twoyi' in source:
        raise RuntimeError('Public storage unexpectedly contains a sample dependency')
    return source, changed


def prepare():
    public = framework33.prepare() / PATH
    output = OUT / 'services.jar'
    # Conservative Python closure: include all profile adapters, including
    # startup33 imported by network33. Public JAR bytes are checked separately.
    java_cache.run(OUT, inputs=[public, *HERE.glob('*33.py'),
                   *(HERE / name for name in ('ServicesDex.java', 'NetworkDex.java', 'ProcessDex.java')),
                   *java_cache.java_inputs()],
                   outputs=[output, OUT / 'sources.json'], build=lambda: _prepare(public))
    return output


def _prepare(public):
    OUT.mkdir(parents=True, exist_ok=True)
    cp = os.environ.get('DEXLIB2_CP', '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar')
    java = ['java', '-Xmx384m', '-cp', cp, str(HERE / 'ServicesDex.java')]
    subprocess.run([*java, 'extract', public, OUT / 'storage.dex'], check=True)
    smali = OUT / 'smali'
    if smali.exists():
        import shutil
        shutil.rmtree(smali)
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/baksmali.jar',
                    'disassemble', '-j', '2', '-o', smali, OUT / 'storage.dex'], check=True)
    target = smali / 'com/android/server/StorageManagerService.smali'
    source, changes = patch(target.read_text())
    target.write_text(source)
    # Concurrent interning can change DEX data-section placement. A sorted
    # input list and one assembler thread make the generated digest repeatable.
    subprocess.run(['java', '-Xmx256m', '-jar', '/usr/share/java/smali.jar',
                    'assemble', '-j', '1', '-a', '29', '-o', OUT / 'storage-patched.dex',
                    *sorted(smali.rglob('*.smali'))], check=True)
    storage = OUT / 'services-storage.jar'
    subprocess.run([*java, 'replace', public, storage, OUT / 'storage-patched.dex'], check=True)
    startup = OUT / 'services-startup.jar'
    network = network33.adapt(storage, startup, public)
    process = OUT / 'services-process.jar'
    processes = process33.adapt(startup, process, public)
    user = OUT / 'services-user.jar'
    users = user33.adapt(process, user, public)
    lock = OUT / 'services-lock.jar'
    locks = lock33.adapt(user, lock, public)
    notification = OUT / 'services-notification.jar'
    notifications = notification33.adapt(lock, notification, public)
    appop = OUT / 'services-appops.jar'
    appops = appops33.adapt(notification, appop, public)
    web = OUT / 'services-webkit.jar'
    webkit = webkit33.adapt(appop, web, public)
    job = OUT / 'services-jobs.jar'
    jobs = jobs33.adapt(web, job, public)
    pw = OUT / 'services-power.jar'
    power = power33.adapt(job, pw, public)
    wm = OUT / 'services-windows.jar'
    windows = window33.adapt(pw, wm, public)
    dp = OUT / 'services-display.jar'
    display = display33.adapt(wm, dp, public)
    output = OUT / 'services.jar'
    media = media33.adapt(dp, output, public)
    manifest = {'public': {'sha256': digest(public), 'source': framework33.URL},
                'base': 'complete pinned public QPR3 services.jar; no reference JAR input',
                'selected': ['com.android.server.StorageManagerService and nested classes',
                             'com.android.server.storage package',
                             'com.android.server.SystemServer and nested/synthetic classes',
                             'com.android.server.SystemServiceManager and synthetic classes',
                             'com.android.server.am.ActivityManagerService/ProcessList/ActiveServices families',
                             'com.android.server.am.UserController and nested/synthetic classes',
                             'com.android.server.locksettings.LockSettingsService and nested/synthetic classes',
                             'com.android.server.notification complete package',
                             'com.android.server.appop complete package and policy.AppOpsPolicy family',
                             'com.android.server.webkit complete package',
                             'com.android.server.job.controllers.ConnectivityController family',
                             'com.android.server.DeviceIdleController family',
                             'com.android.server.am.BatteryStatsService family',
                             'com.android.server.content.SyncManager family',
                             'com.android.server.wm complete package',
                             'com.android.server.display.LocalDisplayAdapter family',
                             'com.android.server.policy.PhoneWindowManager family',
                             'com.android.server.power.PowerManagerService family',
                             'com.android.server.dreams.DreamManagerService family',
                             'com.android.server.policy.keyguard complete package',
                             'com.android.server.media complete package'],
                'adapted_methods': changes, 'network': network, 'processes': processes,
                'users': users, 'locks': locks, 'notifications': notifications,
                'appops': appops, 'webkit': webkit, 'jobs': jobs, 'power': power, 'windows': windows,
                'display': display, 'media': media,
                'sha256': digest(output)}
    (OUT / 'sources.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return output


if __name__ == '__main__':
    print(prepare())

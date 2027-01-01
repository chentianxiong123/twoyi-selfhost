"""Run the Android 13 bootstrap probe in the installed container's own app domain."""
import argparse
from pathlib import Path
import re
import subprocess
import time
from hwregistry_result import check_hwregistry
from runtime33 import check_staged
from permission_result import permission_checkpoint
from stage_system import stage_system

HOST = 'io.androidcontainer.localsf'
OUT = Path(__file__).resolve().parents[2] / 'out'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--install', action='store_true', help='full install of container.apk before staging')
parser.add_argument('--staged', action='store_true', help='reuse the private system archive')
parser.add_argument('--archive', type=Path, default=OUT / 'local-system.zip',
                    help='system ZIP to stage, unless --staged (default: out/local-system.zip)')
parser.add_argument('--core-boot-image', action='store_true',
                    help='require all five guest core ART images in both live VM maps; reject imageless fallback')
parser.add_argument('--window', action='store_true', help='also require WMS initialization and a display-size transaction')
parser.add_argument('--permission', action='store_true', help='also require a real app-domain PermissionController child, phases 550/600 and persisted permissions/role')
parser.add_argument('--location', action='store_true', help='also require real location providers and time-zone detector; implies --permission')
parser.add_argument('--home', action='store_true', help='also require a Zygote-forked HOME activity and SurfaceFlinger output; implies --location')
parser.add_argument('--webview', action='store_true', help='load local JS/Unicode and real HTTPS in guest HOME without host focus; implies --home, requires at least 60 seconds')
parser.add_argument('--colorfade', action='store_true', help='exercise three guest sleep/wake cycles and the real idle timeout; implies --home, requires 150 seconds')
parser.add_argument('--network-recovery', action='store_true', help='interrupt only the private network snapshot writer; requires --home and at least 55 seconds')
parser.add_argument('--seconds', type=int, default=60, help='observation duration, 30..180 seconds (default 60)')
args = parser.parse_args()
if args.webview or args.colorfade:
    args.home = True
if args.home:
    args.location = True
if args.location:
    args.permission = True
if not 30 <= args.seconds <= 180:
    parser.error('--seconds must be 30..180')
if args.webview and args.seconds < 60:
    parser.error('--webview requires --seconds 60 (or longer)')
if args.colorfade and (args.seconds < 150 or args.webview):
    parser.error('--colorfade requires --seconds 150 (or longer), without --webview keep-screen-on')
if args.network_recovery and (not args.home or args.seconds < 55):
    parser.error('--network-recovery requires --home --seconds 55 (or longer)')
command = ['adb', '-s', args.serial]


def adb(*parts, stdin=None):
    return subprocess.check_output(command + list(parts), text=True, errors='replace', stdin=stdin, timeout=150)


def private(script):
    return adb('shell', f'run-as {HOST} sh -c "{script}"')


if args.install:
    subprocess.run(command + ['install', '--no-incremental', '-r', OUT / 'local/container.apk'],
                   check=True, timeout=150)
instruments = adb('shell', 'pm', 'list', 'instrumentation', HOST)
if not any(HOST + '/' + prefix + '.SystemBoot' in instruments for prefix in ('', HOST)):
    raise SystemExit('SystemBoot unavailable; install the current container.apk with --install')
if not args.staged:
    stage_system(adb, HOST, args.archive)

# am instrument restarts the target process. Reject stale evidence even if
# instrumentation fails before GuestSession has replaced its scratch tree.
private('test -r files/local-system.zip && rm -f files/b-test/data/presents.log')
verified = False
permission_pid = None
home_pid = None
core_images = {}
expected_images = {'boot' + name + '.art' for name in
                   ('', '-core-libart', '-okhttp', '-bouncycastle', '-apache-xml')}
with subprocess.Popen(command + ['shell', 'am', 'instrument', '-w', '-e', 'seconds', str(args.seconds), HOST + '/.SystemBoot'],
                      stdout=subprocess.PIPE, text=True) as run:
    deadline = time.monotonic() + args.seconds + 60
    try:
        while run.poll() is None and not (verified and (not args.permission or permission_pid) and
                                         (not args.home or home_pid) and
                                         (not args.core_boot_image or len(core_images) == 2)) and time.monotonic() < deadline:
            time.sleep(1)
            journal = private('cat files/b-test/data/presents.log 2>/dev/null || true')
            peers = dict(re.findall(r'^role=(\d+) pid=(\d+) ', journal, re.M))
            if set(peers) != set('012345678') or len(set(peers.values())) != 9:
                continue
            ps = [line.split() for line in adb('shell', 'ps', '-AZ').splitlines()[1:]]
            rows = {row[2]: row for row in ps if len(row) >= 5}
            children = [rows.get(pid) for pid in peers.values()]
            if not all(children):
                continue
            parent = rows.get(children[0][3])
            if (parent and parent[-1] == HOST and parent[0].startswith('u:r:untrusted_app:') and
                    all(row[:2] == parent[:2] and row[3] == parent[2] for row in children)):
                if not verified:
                    verified = True
                    if args.home:
                        private('touch files/b-test/data/check-services' +
                                (' files/b-test/data/check-webview' if args.webview else '') +
                                (' files/b-test/data/check-colorfade' if args.colorfade else '') +
                                (' files/b-test/data/check-network-recovery' if args.network_recovery else ''))
                    print('domain:', *parent[:3], 'guest pids:', *peers.values(), flush=True)
                if args.core_boot_image:
                    for role in ('5', '8'):
                        if role in core_images:
                            continue
                        maps = private('cat /proc/' + peers[role] + '/maps 2>/dev/null || true')
                        # Inherited host .art mappings and anonymous host image
                        # names must never count as the guest's new images.
                        images = set(re.findall(r'/files/b-test/system/framework/arm64/(boot[^/\s]*[.]art)$', maps, re.M))
                        if images == expected_images:
                            core_images[role] = images
                            print('Core boot images: role=' + role + ' pid=' + peers[role] +
                                  ' files=' + ','.join(sorted(images)), flush=True)
                if args.permission:
                    zygote = private('cat files/b-test/data/8.log 2>/dev/null || true')
                    request = re.search(r'^GuestZygote: fork request uid=(\d+) gid=\d+ name=com.android.permissioncontroller ', zygote, re.M)
                    if request and not permission_pid:
                        for child, linux_uid in re.findall(
                                rf'^GuestZygote: child pid=(\d+) Linux uid=(\d+) guest uid={request[1]}$', zygote, re.M):
                            row = rows.get(child)
                            if row and row[:2] == parent[:2] and row[3] == peers['8'] and int(linux_uid) >= 10000:
                                permission_pid = child
                                print('PermissionController domain:', *row[:4], 'guest uid=' + request[1], flush=True)
                    request = re.search(r'^GuestZygote: fork request uid=(\d+) gid=\d+ name=io.androidcontainer.home ', zygote, re.M)
                    if args.home and request and not home_pid:
                        for child, linux_uid in re.findall(
                                rf'^GuestZygote: child pid=(\d+) Linux uid=(\d+) guest uid={request[1]}$', zygote, re.M):
                            row = rows.get(child)
                            if row and row[:2] == parent[:2] and row[3] == peers['8'] and int(linux_uid) >= 10000:
                                home_pid = child
                                print('HOME domain:', *row[:4], 'guest uid=' + request[1], flush=True)
        if args.network_recovery:
            def network_wait(marker, seconds):
                end = min(deadline, time.monotonic() + seconds)
                while run.poll() is None and time.monotonic() < end:
                    network_log = private('cat files/b-test/data/guest.log 2>/dev/null || true')
                    if re.search(r'FATAL EXCEPTION|Fatal signal|Runtime aborting', network_log):
                        raise RuntimeError('Guest failed before connectivity recovery checkpoint')
                    if marker in network_log:
                        return
                    time.sleep(.5)
                raise RuntimeError('Connectivity recovery checkpoint missing: ' + marker)
            network_wait('ContainerHome: connectivity recovery armed', 35)
            # A directory at the atomic-writer temporary filename produces a real
            # local I/O outage. No host radio, network setting or service is changed.
            private('mkdir files/b-test/data/host-network.new')
            try:
                network_wait('ContainerHome: connectivity stale snapshot lost', 12)
            finally:
                private('rmdir files/b-test/data/host-network.new')
            network_wait('ContainerHome: connectivity snapshot recovered', 8)
            print('Private snapshot I/O outage: stale default lost and real host default recovered', flush=True)
        result = run.communicate(timeout=max(1, deadline - time.monotonic()))[0]
    finally:
        if run.poll() is None:
            run.kill()
print(result.strip())
print(private('cat files/b-test/data/runtime-prepare.log 2>/dev/null || true').strip())
journal = private('cat files/b-test/data/presents.log 2>/dev/null || true')
if not journal:
    raise SystemExit('No fresh run journal')
print(journal.strip())
observer = private('cat files/b-test/data/7.log 2>/dev/null || true')
print(observer.strip())
directory = private('cat files/b-test/data/1.log 2>/dev/null || true')
print(directory.strip())
server = private('cat files/b-test/data/5.log 2>/dev/null || true')
if args.colorfade:
    if ('ContainerPowerCheck: passed cycles=3 idle=1 state=on host-controls=0' not in server.splitlines() or
            'ContainerPowerCheck: failed' in server or
            any(f'ContainerPowerCheck: cycle={cycle} state={state}' not in server.splitlines()
                for cycle in range(1, 4) for state in ('off', 'on'))):
        print(server)
        raise SystemExit('Guest ColorFade sleep/wake/idle checkpoint failed')
    imports = re.findall(r'^app image pid=(\d+) .*error=0 slot=(\d+) size=480x800$', journal, re.M)
    completed = set(re.findall(r'^SF offscreen completed slot=(\d+) size=480x800$', journal, re.M))
    system_pid = re.search(r'^role=5 pid=(\d+) ', journal, re.M)
    screenshots = [slot for pid, slot in imports if system_pid and pid == system_pid[1] and slot in completed]
    if len(screenshots) < 4:
        raise SystemExit('Missing four authenticated, SF-completed screenshot imports in SystemServer')
    if re.search(r'app codec (?:control )?rejected|error creating EGLImage|Error during updateTexImage', journal + server):
        raise SystemExit('ColorFade import or codec rejected')
    print('Guest ColorFade: three sleep/wake cycles + real idle timeout; four SF-completed window images imported')
if args.home:
    logs = {'1.log': directory, '5.log': server, '7.log': observer}
    for role in (0, 2, 3, 4, 6, 8):
        logs[f'{role}.log'] = private(f'cat files/b-test/data/{role}.log')
    check_staged(adb, HOST)
    check_hwregistry(journal, logs)
    for pid in (permission_pid, home_pid):
        if not pid or f'ContainerBinder: AOSP Binder 33 connected pid={pid} driver=/dev/binder' not in logs['8.log'].splitlines():
            raise SystemExit('Missing platform Binder connection for PermissionController or HOME')
identity = re.search(r'^Bootstrap: Linux uid=(\d+) guest server uid=1000 local Binder uid=1000$', server, re.M)
if identity:
    print(identity.group())
guest = private('cat files/b-test/data/guest.log')
if args.core_boot_image and (len(core_images) != 2 or
        "Using dalvik.vm.boot-image: '-Ximage:/system/framework/boot.art'" not in guest or
        re.search(r'Could not create image space|fall back to imageless|Failed to mmap at expected address', guest)):
    raise SystemExit('Core boot image checkpoint failed: actual guest mappings or no-fallback requirement missing')
zygote = logs['8.log'] if args.home else private('cat files/b-test/data/8.log 2>/dev/null || true')
if args.home:
    if ('ContainerStartup: public=qpr3 profile=app-data-v1 core-phases=public location=enabled host-controls=0'
            not in server.splitlines() or
            'ContainerStartup: network=guest-owned network-stack=absent' not in server.splitlines() or
            'ContainerStartup: absent=StartAudioService' not in server.splitlines() or
            'ContainerStartup: absent=StartAdbService' not in server.splitlines() or
            'SystemServer: twoyi-guest/bringup-minimal:' in guest):
        raise SystemExit('Public SystemServer / self-written startup profile checkpoint failed')
    print('Public SystemServer: complete class family, platform core phases, own startup profile and network backends')
    if ('ContainerProcess: public=qpr3 zygote=authenticated linux-uid=shared lmkd=absent app-zygote=absent home=public'
            not in server.splitlines() or
            '4 ContainerHome: process normal+isolated=2 identity=4 death=4 rebind=2 linux-shared=1 passed'
            not in guest.splitlines() or 'Failed to connect to lmkd, retry' in guest or
            'twoyi-guest/no-mount-namespace:' in guest):
        raise SystemExit('Public AMS / process lifecycle checkpoint failed')
    print('Public AMS: normal+isolated service identity, four deaths and two rebinds passed; no lmkd retry loop')
    if ('4 ContainerHome: property writes=1000 readbacks=1000 absent-sockets=4000 threads=8 passed'
            not in guest.splitlines() or 'socket/property check failed' in guest):
        raise SystemExit('Concurrent guest property/socket checkpoint failed')
    print('Guest socket translation: 1000 property writes/readbacks and 4000 absent socket connections across eight threads passed')
    if ('ContainerNetwork: management backend=absent host-controls=0 methods=55' not in server.splitlines() or
            'ContainerNetwork: vpn backend=absent host-controls=0 methods=25' not in server.splitlines() or
            '4 ContainerHome: network controls capabilities=3 unauthorized=6 malformed=1 cleartext-default=1 unsupported=1 passed' not in guest.splitlines() or
            'TwoyiControl' in guest or 'StartTwoyiOfflineNetworkManagementService' in guest or
            'StartTwoyiOfflineVpnManagerService' in guest):
        raise SystemExit('Self-written network control / permission checkpoint failed')
    print('Guest network controls: three absent capabilities, six unauthorized requests, malformed payload, own default/unsupported policy passed')
    if ('ContainerPolicy: guest-only rules=0 enforcement=0 methods=26 local=9' not in server.splitlines() or
            '4 ContainerHome: network policy own-status=1 unauthorized=11 malformed=1 passed' not in guest.splitlines() or
            'StartTwoyiOfflineNetworkPolicyService' in guest):
        raise SystemExit('Self-written network policy / permission checkpoint failed')
    print('Guest policy: own unrestricted status, eleven unauthorized requests and malformed payload passed')
    if ('ContainerConnectivity: public-aidl=85 source=host-default controls=0' not in server.splitlines() or
            '4 ContainerHome: connectivity default+listen=2 ordered=4 timeout=1 unauthorized=5 malformed=1 passed'
            not in guest.splitlines() or 'Using Twoyi synthetic connectivity backend' in guest):
        raise SystemExit('Self-written connectivity / callback checkpoint failed')
    print('Guest connectivity: host default network, two ordered callbacks, timeout and permission checks passed')
    if ('ContainerStats: public-aidl=17 counters=unsupported history=0 host-controls=0' not in server.splitlines() or
            '4 ContainerHome: network stats unavailable=16 unauthorized=12 unsupported=3 malformed=3 no-change=1 passed'
            not in guest.splitlines() or 'StartTwoyiOfflineNetworkStatsService' in guest or
            'Using Twoyi strict-offline network stats backend' in guest):
        raise SystemExit('Self-written statistics capability / permission checkpoint failed')
    print('Guest statistics: sixteen unavailable counters, twelve permission denials, three unsupported and three malformed requests passed')
    if ('ContainerTethering: public-aidl=11 backend=absent host-controls=0 callbacks=bounded' not in server.splitlines() or
            '4 ContainerHome: tethering unsupported=1 unauthorized=10 initial=empty duplicate=1 limit=1 release=1 oneway passed'
            not in guest.splitlines()):
        raise SystemExit('Self-written tethering capability / oneway callback checkpoint failed')
    print('Guest tethering: unsupported backend, ten permission callbacks, empty initial state, duplicate/limit/release passed')
    if ('ContainerWifi: public-aidl=159 radio=absent host-controls=0 callbacks=bounded' not in server.splitlines() or
            'ContainerWifiScanner: public-aidl=3 scanning=absent messenger=unsupported' not in server.splitlines() or
            '4 ContainerHome: wifi no-hardware=1 disabled=1 disconnected=1 controls-failed=3 unauthorized=7 oneway=4 duplicate=1 limit=1 release=1 malformed=1 passed'
            not in guest.splitlines() or 'StartTwoyiWifi' in guest or 'TwoyiWifiBridge' in server):
        raise SystemExit('Self-written Wi-Fi capability / callbacks checkpoint failed')
    print('Guest Wi-Fi: disabled radio, disconnected state, three failed controls, seven denials, four oneway replies and bounded callbacks passed')
    if ('ContainerStorage: public QPR3 service; prepared user0; vold=absent storaged=absent encryption=0 checkpoint=0 mount=0'
            not in server.splitlines() or
            'query storage checkpoint=0 unauthorized prepare/destroy/start/needs denied' not in observer.splitlines() or
            'StorageManagerService: twoyi' in guest):
        raise SystemExit('Public storage service / permission checkpoint failed')
    print('Public storage: user0 directories available; checkpoints absent; four unauthorized operations denied')
    if ('ContainerLock: public=qpr3 profile=none-user0-v1 gatekeeper=absent keystore=absent secure-lock=0'
            not in server.splitlines() or
            'ContainerLock: privileged unsupported=9 unchanged=1 setup-without-gatekeeper=1 passed'
            not in server.splitlines() or
            'ContainerLock: user0 storage unlocked; no profile Keystore exists'
            not in server.splitlines() or
            '4 ContainerHome: lock capabilities=3 unauthorized=9 passed' not in guest.splitlines() or
            'Skipping keystore-dependent unlock work' in guest or 'lock profile check failed' in guest):
        raise SystemExit('Public lock service / absent credential backend checkpoint failed')
    print('Public lock service: three absent capabilities, nine permission denials, nine privileged unsupported operations; no credential/SP state created')
    if ('ContainerNotification: public=qpr3 profile=visual-user0-v1 audio-output=absent audio-status=own vibrator=absent hardware-led=0 zen=public'
            not in server.splitlines() or
            'ContainerNotification: test-only guest HOME notification permission granted' not in server.splitlines() or
            'ContainerNotification: published-list post=1 update=1 remove=1 passed' not in server.splitlines() or
            '4 ContainerHome: notifications channel=1 post=1 update=1 cancel=1 delete=1 unauthorized=7 zen-unchanged=1 passed'
            not in guest.splitlines() or 'notification check failed' in guest):
        raise SystemExit('Public notification service / lifecycle / permission checkpoint failed')
    print('Public notifications: channel/post/update/cancel/delete and seven permission denials passed; Zen unchanged')
    if ('4 ContainerHome: appops package=1 check=1 note=1 start-finish=1 unauthorized=7 mode-unchanged=1 passed'
            not in guest.splitlines() or 'appops check failed' in guest):
        raise SystemExit('Public AppOps / package identity / mode permission checkpoint failed')
    print('Public AppOps: own package/check/note/start-finish and seven unauthorized operations rejected; mode unchanged')
    if 'ContainerAudio: output unavailable; navigation/home sound effects disabled' not in server.splitlines():
        raise SystemExit('Guest audio capability checkpoint failed')
    print('Guest UI audio: output unavailable; navigation/home effects disabled')
    if ('ContainerPower: host suspend disabled;' not in server or
            server.splitlines().count('ContainerPower: wakeup monitoring unavailable') != 1 or
            'twoyi-guest/no-suspend-hardware' in guest):
        raise SystemExit('Guest power / wakeup monitoring checkpoint failed')
    print('Guest power: host suspend disabled; wakeup monitor stopped')
    if ('ContainerInput: virtual-only keyboard=/system/usr/keychars/Virtual.kcm layout=/system/usr/keylayout/Generic.kl'
            not in server.splitlines() or
            '4 ContainerHome: virtual keyboard=Virtual A=97 shift+A=65' not in guest.splitlines()):
        raise SystemExit('Guest InputReader / virtual keyboard checkpoint failed')
    print('HOME virtual keyboard: a / Shift+A passed')
    alarm = re.search(r'^4 ContainerHome: alarm lateMs=(\d+)$', guest, re.M)
    if ('ContainerAlarm: timerfd ready wakeup=0 host-clock-write=0' not in server.splitlines() or not alarm or
            '4 ContainerHome: AppSearch hits=0' not in guest.splitlines() or
            'SystemService failure: Failure reporting Unlocking of user 0 to service com.android.server.appsearch.' in guest):
        for line in guest.splitlines():
            if re.search('ContainerHome:|AppSearch|AlarmManager:|FATAL EXCEPTION|UnsatisfiedLinkError', line):
                print(line)
        raise SystemExit('Guest alarm / AppSearch checkpoint failed')
    print('HOME alarm delivered lateMs=' + alarm[1] + '; AppSearch empty database query passed')
    if (zygote.count('name=com.android.systemui ') != 1 or
            re.search(r'Runtime aborting|Fatal signal|ANR in |Scheduling restart of crashed service com.android.systemui', guest)):
        raise SystemExit('Guest crash or SystemUI restart during HOME observation')
if args.permission:
    print(zygote.strip())
    permission_data = 'files/b-test/data/misc_de/0/apexdata/com.android.permission/'
    permission_checks = permission_checkpoint(
        permission_pid, guest,
        private('cat ' + permission_data + 'roles.xml 2>/dev/null || true'),
        private('cat ' + permission_data + 'runtime-permissions.xml 2>/dev/null || true'))
    print('PermissionController checks:',
          ' '.join(name + '=' + ('ok' if passed else 'missing') for name, passed in permission_checks.items()))
    if all(permission_checks.values()):
        print('PermissionController checkpoint reached; permissions and SYSTEM_SHELL role persisted. '
              'Full bootstrap observation is evaluated separately.', flush=True)
for line in guest.splitlines():
    if re.search(r'SystemServerTiming: (?:Start\w+|start\w+)\s*$|Finished scanning system apps|FATAL EXCEPTION|Caused by:|^java\.lang\.', line):
        print(line)
if not (verified and identity and int(identity[1]) >= 10000 and
        'observation=deadline reached' in result and
        re.search(fr'^observation complete frames=\d+ commands=\d+ seconds={args.seconds}$', journal, re.M) and
        'query display default=0 ' in observer and 'query package android uid=1000' in observer.splitlines() and
        'remote activity android.app.IActivityManager ping=ok' in observer and 'startBootstrapServices took' in guest and
        'startCoreServices took' in guest and 'SystemServerTiming: startOtherServices' in guest and
        'query battery capacity=100' in observer.splitlines() and 'FATAL EXCEPTION' not in guest and
        'requires unavailable shared library' not in guest and
        'does not have android.permission.UPDATE_DEVICE_STATS' not in guest):
    raise SystemExit('Bootstrap checkpoint incomplete; inspect files/b-test/data/{guest,0,5,7,8}.log')
if (args.window or args.permission) and not ('query window default=0 size=480x800' in observer.splitlines() and
                        'WindowManagerServiceOnInitReady took' in guest and
                        'EmptySensors: getSensorsList count=0' in server and
                        'Bootstrap: standalone service loaders=6' in server):
    raise SystemExit('Window services checkpoint incomplete; inspect files/b-test/data/{guest,0,5,7}.log')
if args.permission and not all(permission_checks.values()):
    raise SystemExit('PermissionController checkpoint incomplete; inspect files/b-test/data/{guest,5,8}.log')
if args.location and not (
        re.search(r'^query location providers=[0-9]+ passive=1 fused=1 gps=[01] user=0 enabled=[01]$', observer, re.M) and
        'remote time_zone_detector android.app.timezonedetector.ITimeZoneDetectorService ping=ok' in observer and
        'SystemServerTiming: StartLocationManagerService took to complete:' in guest and
        'BOOT FAILURE starting TimeZoneDetectorService' not in guest):
    raise SystemExit('Location / time-zone checkpoint incomplete; inspect files/b-test/data/{guest,7}.log')
if args.home:
    if args.webview:
        relro = guest.find('2 WebViewLibraryLoader: RelroFileCreator (64bit = true), package: com.android.webview library: libwebviewchromium.so')
        fixture = guest.find('4 ContainerHome: webview fixture=unlocked-guest-window keep-screen-on=1')
        if ('4 ContainerHome: webview local-dom=1 https-dom=1 provider=com.android.webview passed'
                not in guest.splitlines() or 'webview check failed:' in guest or
                'twoyi-guest/webview-relro-deferred:' in guest or
                '[FATAL:' in guest or 'Fatal signal' in guest or
                re.search(r'getAndExecuteCommand\(fd=\d+\) returned unexpected error|ContainerBinder: ioctl failed ',
                          guest + '\n' + zygote) or
                zygote.count('name=io.androidcontainer.home flags=') != 1 or
                relro < 0 or fixture < relro or
                '4 WebViewZygoteInit: Application preload done' not in guest.splitlines() or
                not home_pid or not re.search(r'^dns pid=' + str(home_pid) +
                        r' transport=container-v1 valid=1 error=0 errno=0 entries=[1-9][0-9]* sent=1'
                        r'(?: resolve_ms=[0-9]+ authorized=1 send_errno=0)?$',
                        journal, re.M)):
            raise SystemExit('Public WebView / local and HTTPS DOM / HOME DNS / Binder copy checkpoint failed')
        print('Public WebView startup: early RELRO child/preload, local JS/Unicode and HTTPS DOM passed; DNS reply delivered to HOME')
    locked = '4 ContainerHome: user locked-boot storage=de passed'
    unlocked = '4 ContainerHome: user locked-boot=1 unlocked=1 de=1 ce=1 separate=1 passed'
    if (guest.splitlines().count(locked) != 1 or guest.splitlines().count(unlocked) != 1 or
            guest.find(locked) >= guest.find(unlocked) or 'user lifecycle check failed' in guest or
            'Starting system-user unlock before initial Home' in guest):
        raise SystemExit('Public user lifecycle / DE-CE storage checkpoint failed')
    print('Public user lifecycle: locked-boot delivery, unlocked user and distinct DE/CE writes passed')
    frames = re.search(r'^observation complete frames=(\d+) ', journal, re.M)
    if not (home_pid and frames and int(frames[1]) > 0 and
            re.search(r'^4 ContainerHome: created pid=' + home_pid + r' uid=\d+ launchable=[1-9]\d*$', guest, re.M) and
            '4 ContainerHome: resumed' in guest and '4 ContainerHome: first draw ' in guest and
            'No home screen found' not in guest and
            'Existing provider com.android.providers.settings/.SettingsProvider is crashing' not in guest and
            'OnBootPhase_1000 took to complete:' in guest and
            '4 ContainerHome: received android.intent.action.BOOT_COMPLETED' in guest and
            re.search(r'^(?:offscreen|HWC) frame=\d+ slot=\d+ latch=\d+ hash=[0-9a-f]+$', journal, re.M)):
        raise SystemExit('HOME / SurfaceFlinger checkpoint incomplete; inspect files/b-test/data/{guest,8,presents}.log')
    print('HOME activity, SurfaceFlinger output, phase 1000 and BOOT_COMPLETED passed in the app domain; '
          'interactive desktop not tested.')
    raise SystemExit(0)
print(('Location, PermissionController and full bootstrap observation' if args.location else
       'PermissionController and full bootstrap observation' if args.permission else
       'Window checkpoint' if args.window else 'Core checkpoint') +
      ' passed; system-ready and desktop not tested.')

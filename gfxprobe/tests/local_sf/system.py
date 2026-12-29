"""Run the Android 13 bootstrap probe in the installed container's own app domain."""
import argparse
from pathlib import Path
import re
import subprocess
import time

HOST = 'io.androidcontainer.localsf'
OUT = Path(__file__).resolve().parents[2] / 'out'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--install', action='store_true', help='full install of container.apk before staging')
parser.add_argument('--staged', action='store_true', help='reuse the private system archive')
parser.add_argument('--window', action='store_true', help='also require WMS initialization and a display-size transaction')
parser.add_argument('--seconds', type=int, default=60, help='observation duration, 30..180 seconds (default 60)')
args = parser.parse_args()
if not 30 <= args.seconds <= 180:
    parser.error('--seconds must be 30..180')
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
    with (OUT / 'local-system.zip').open('rb') as stream:
        adb('shell', '-T', f'run-as {HOST} sh -c "umask 077 && mkdir -p files && '
            'cat > files/system.tmp && mv files/system.tmp files/local-system.zip"', stdin=stream)

# am instrument restarts the target process. Reject stale evidence even if
# instrumentation fails before GuestSession has replaced its scratch tree.
private('test -r files/local-system.zip && rm -f files/b/data/presents.log')
verified = False
with subprocess.Popen(command + ['shell', 'am', 'instrument', '-w', '-e', 'seconds', str(args.seconds), HOST + '/.SystemBoot'],
                      stdout=subprocess.PIPE, text=True) as run:
    deadline = time.monotonic() + args.seconds + 60
    try:
        while run.poll() is None and not verified and time.monotonic() < deadline:
            time.sleep(1)
            journal = private('cat files/b/data/presents.log 2>/dev/null || true')
            peers = dict(re.findall(r'^role=(\d+) pid=(\d+) ', journal, re.M))
            if set(peers) != set('01234567') or len(set(peers.values())) != 8:
                continue
            ps = [line.split() for line in adb('shell', 'ps', '-AZ').splitlines()[1:]]
            rows = {row[2]: row for row in ps if len(row) >= 5}
            children = [rows.get(pid) for pid in peers.values()]
            if not all(children):
                continue
            parent = rows.get(children[0][3])
            if (parent and parent[-1] == HOST and parent[0].startswith('u:r:untrusted_app:') and
                    all(row[:2] == parent[:2] and row[3] == parent[2] for row in children)):
                verified = True
                print('domain:', *parent[:3], 'guest pids:', *peers.values(), flush=True)
        result = run.communicate(timeout=max(1, deadline - time.monotonic()))[0]
    finally:
        if run.poll() is None:
            run.kill()
print(result.strip())
journal = private('cat files/b/data/presents.log 2>/dev/null || true')
if not journal:
    raise SystemExit('No fresh run journal')
print(journal.strip())
observer = private('cat files/b/data/7.log 2>/dev/null || true')
print(observer.strip())
server = private('cat files/b/data/5.log 2>/dev/null || true')
identity = re.search(r'^Bootstrap: Linux uid=(\d+) guest server uid=1000 local Binder uid=1000$', server, re.M)
if identity:
    print(identity.group())
guest = private('cat files/b/data/guest.log')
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
    raise SystemExit('Bootstrap checkpoint incomplete; inspect files/b/data/{guest,0,5,7}.log')
if args.window and not ('query window default=0 size=480x800' in observer.splitlines() and
                        'WindowManagerServiceOnInitReady took' in guest and
                        'EmptySensors: getSensorsList count=0' in server and
                        'Bootstrap: standalone service loaders=6' in server):
    raise SystemExit('Window services checkpoint incomplete; inspect files/b/data/{guest,0,5,7}.log')
print(('Window' if args.window else 'Core') + ' services checkpoint reached; system-ready and desktop not tested.')

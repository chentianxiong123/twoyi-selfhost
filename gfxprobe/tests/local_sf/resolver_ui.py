"""Check the Android guest Binder and resolver transports in a real isolated desktop/browser session.

Uses already staged container.apk/local-system.zip and the existing private
WebMonkey import. Review the saved viewport for actual page/error rendering.
"""
import argparse
import io
import json
from pathlib import Path
import re
import subprocess
import time
from hwregistry_result import check_hwregistry
from runtime33 import check_staged
from PIL import Image

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--legacy', action='store_true', help='use both compatibility transports unless --native-binder is specified')
parser.add_argument('--negative', action='store_true', help='request a reserved nonexistent .invalid domain')
parser.add_argument('--native-binder', action='store_true', help='use the public Binder/HIDL backend')
args = parser.parse_args()
public_binder = args.native_binder or not args.legacy
host = 'io.androidcontainer.localsf'
command = ['adb', '-s', args.serial]
mode = 'legacy' if args.legacy else 'native'
saved = Path(__file__).resolve().parents[2] / 'out/local' / time.strftime('resolver-%Y%m%d-%H%M%S')
saved.mkdir(parents=True)


def adb(*parts):
    return subprocess.check_output(command + list(parts), text=True, errors='replace', timeout=30)


def private(name):
    return adb('exec-out', 'run-as', host, 'cat', 'files/b-test/data/' + name)


def focused():
    return any('mCurrentFocus=' in line and host + '/' in line and 'MainActivity' in line
               for line in adb('shell', 'dumpsys', 'window').splitlines())


def processes():
    return {int(p[0]): int(p[1]) for line in adb('shell', 'ps', '-A', '-o', 'PID,PPID').splitlines()[1:]
            if len(p := line.split()) == 2}


def browser_child(zygote):
    pending = None
    candidates = set()
    for line in zygote.splitlines():
        request = re.fullmatch(r'GuestZygote: fork request uid=\d+ gid=\d+ name=(\S+) .*', line)
        if request:
            pending = request[1]
        result = re.fullmatch(r'GuestZygote: fork result pid=(\d+) slot=\d+ accepted=1', line)
        if result:
            if pending == 'com.github.warren_bank.webmonkey':
                candidates.add(int(result[1]))
            pending = None
    if len(candidates) > 1:
        raise RuntimeError('Browser restarted during resolver check')
    return next(iter(candidates), None)


if focused():
    raise RuntimeError('Exit the current container session before starting this isolated check')
try:
    previous_roles = re.findall(r'role=\d+ pid=\d+', private('presents.log'))
except subprocess.CalledProcessError:
    previous_roles = []
adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
print(adb('shell', 'am', 'start', '-W', '-n', host + '/.MainActivity',
          '--ez', 'system', 'true', '--ez', 'verify', 'true',
          *(['--ez', 'nativeDns', 'false'] if args.legacy else []),
          *(['--ez', 'nativeBinder', str(public_binder).lower()] if args.legacy or args.native_binder else []),
          '--es', 'package', 'com.github.warren_bank.webmonkey', '--es', 'url',
          'http://container-dns-check.invalid/' if args.negative else 'https://example.org/').strip(), flush=True)
logs = {}
deadline = time.monotonic() + 120
try:
    while time.monotonic() < deadline:
        for name in ['presents.log', '0.log', '1.log', '5.log', '7.log', '8.log', 'guest.log', 'viewport.log']:
            try:
                logs[name] = private(name)
            except subprocess.CalledProcessError:
                logs[name] = ''
        journal = logs['presents.log']
        roles = re.findall(r'role=\d+ pid=\d+', journal)
        if not roles or roles == previous_roles:
            time.sleep(.5)
            continue
        combined = '\n'.join(logs.values())
        if re.search(r'FATAL EXCEPTION|Fatal signal|CANNOT LINK EXECUTABLE|exited role=|failed line=', combined):
            raise RuntimeError('Guest failed; inspect collected logs')
        expected = r'error=(?:7|8) errno=0 entries=0' if args.negative else r'error=0 errno=0 entries=[1-9]\d*'
        transport = 'channel=2' if args.legacy else 'transport=container-v1'
        browser_pid = browser_child(logs['8.log'])
        ready = ('system input ready' in journal and
                 'ContainerApps: launch package=com.github.warren_bank.webmonkey' in logs['5.log'] and
                 browser_pid is not None and
                 re.search(rf'^dns pid={browser_pid} ' + transport + r' valid=1 ' + expected +
                           r' sent=1(?: resolve_ms=[0-9]+ authorized=1 send_errno=0)?$',
                           journal, re.M))
        if ready:
            break
        time.sleep(.75)
    else:
        raise RuntimeError('Timed out waiting for real browser resolver request')
    if not args.legacy and 'dns transport=container-v1 legacy-listener=0' not in journal:
        raise RuntimeError('Legacy listener was not disabled')
    legacy_sockets = [set(adb('exec-out', 'run-as', host, 'ls', 'files/b-test/dev/' + name).split())
                      for name in ('vbinder', 'hwbinder')]
    if public_binder:
        if ('binder transport=public-userspace-v1' not in journal or
                'public broker ready; legacy driver disabled' not in logs['0.log']):
            raise RuntimeError('Public Binder broker was not selected')
        if any(names & {'bcs', 'bis', 'bhs'} for names in legacy_sockets):
            raise RuntimeError('Legacy Binder socket was unexpectedly created')
        endpoints = adb('exec-out', 'run-as', host, 'ls', 'files/b-test/dev/container-binder')
        if not {'binder', 'hwbinder', 'vndbinder'} <= set(endpoints.split()):
            raise RuntimeError('Missing public broker endpoints')
    elif ('binder transport=compatibility' not in journal or
          not all({'bcs', 'bis'} <= names for names in legacy_sockets)):
        raise RuntimeError('Legacy Binder rollback failed')
    time.sleep(6)  # Include delayed Toast rendering and any SystemUI restart.
    for name in [*logs, '2.log', '3.log', '4.log', '6.log']:
        logs[name] = private(name)
    failure = re.search(r'FATAL EXCEPTION|Fatal signal|ANR in |Runtime aborting|\[FATAL:|'
                        r'Encountered EGL error|crash detected|returned unexpected error .*aborting|'
                        r'Scheduling restart of crashed service com.android.systemui|exited role=|failed line=',
                        '\n'.join(logs.values()))
    for query in ('remote SurfaceFlinger android.ui.ISurfaceComposer ping=ok',
                  'query package android uid=1000', 'query window default=0 size=480x800',
                  'query storage access unauthorized read/write denied'):
        if query not in logs['7.log'].splitlines():
            raise RuntimeError('Binder observer did not confirm: ' + query)
    if not focused():
        raise RuntimeError('Runner lost focus; no screenshot or touch will be sent')
    viewport = re.fullmatch(r'viewport=(\d+),(\d+),(\d+),(\d+)\s*', logs['viewport.log'])
    if not viewport:
        raise RuntimeError('Missing private viewport')
    x, y, width, height = map(int, viewport.groups())
    if y <= 200 or width * 5 != height * 3:
        raise RuntimeError('Exit button verification requires the marble portrait layout')
    raw = subprocess.check_output(command + ['exec-out', 'screencap', '-p'], timeout=15)
    Image.open(io.BytesIO(raw)).crop((x, y, x + width, y + height)).save(saved / 'viewport.png')
    roles = {int(pid) for pid in re.findall(r'role=\d+ pid=(\d+)', journal)}
    # A single ps snapshot can miss short-lived WebView helpers or children
    # that have already exited. Include every confirmed Zygote child as well.
    children_started = {int(pid) for pid in re.findall(r'GuestZygote: child pid=(\d+) ', logs['8.log'])}
    pids = roles | children_started
    before = processes()
    already_gone = children_started - before.keys()
    # Short-lived WebView helpers also resolve names. Confirm the actual
    # WebMonkey child, rather than assigning the first DNS client's identity.
    if browser_child(logs['8.log']) != browser_pid:
        raise RuntimeError('Browser process changed during page rendering')
    ui_starts = logs['8.log'].count('name=com.android.systemui ')
    if failure or browser_pid not in before or ui_starts != 1:
        reason = failure.group() if failure else f'browser_alive={browser_pid in before} SystemUI starts={ui_starts}'
        print('Guest failure:', reason, saved, flush=True)
    while (children := {pid for pid, parent in before.items() if parent in pids}) - pids:
        pids |= children
    if len(roles) != 9:
        raise RuntimeError('Expected all nine guest roles')
    if not focused():
        raise RuntimeError('Runner lost focus before exit')
    adb('shell', 'input', 'tap', str(x + round(width * .86)), str(y - 145))
    deadline = time.monotonic() + 12
    while (remaining := pids & processes().keys()) and time.monotonic() < deadline:
        time.sleep(.3)
    result = {'mode': mode, 'public_binder': public_binder, 'negative': args.negative,
              'guest_pids': sorted(pids), 'gone_before_exit': sorted(already_gone),
              'remaining': sorted(remaining), 'dns': [line for line in journal.splitlines() if line.startswith('dns ')]}
    (saved / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    check_staged(adb, host, legacy_dns=args.legacy)
    check_hwregistry(journal, logs, public=public_binder)
    browser_marker = f'ContainerBinder: AOSP Binder 33 connected pid={browser_pid} driver=/dev/binder'
    if (browser_marker in logs['8.log'].splitlines()) != public_binder:
        raise RuntimeError('Browser DNS client did not use the selected Binder implementation')
    if remaining:
        raise RuntimeError('Guest processes remain after normal host exit')
    if failure or browser_pid not in before or ui_starts != 1:
        raise RuntimeError('Guest did not survive page rendering: ' + reason)
    print('PASS transport/error/desktop boot/exit checks; review viewport:', saved, flush=True)
finally:
    for name, value in logs.items():
        (saved / name).write_text(value)

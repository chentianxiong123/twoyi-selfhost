"""Verify the real system HOME -> calculator -> BACK -> host exit on marble."""
import argparse
import io
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET
from PIL import Image

HOST = 'io.androidcontainer.localsf'
OUT = Path(__file__).resolve().parents[2] / 'out'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--install', action='store_true', help='full update of container.apk; retain data')
parser.add_argument('--staged', action='store_true', help='reuse the private system ZIP')
args = parser.parse_args()
command = ['adb', '-s', args.serial]
saved = OUT / 'local' / time.strftime('system-ui-%Y%m%d-%H%M%S')
saved.mkdir(parents=True)


def adb(*parts, stdin=None):
    return subprocess.check_output(command + list(parts), text=True, errors='replace',
                                   stdin=stdin, timeout=150)


def private(name):
    # All callers supply fixed filenames, never external paths.
    return adb('shell', f'run-as {HOST} sh -c "cat files/b/data/{name} 2>/dev/null || true"')


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def focused():
    return any('mCurrentFocus=' in line and HOST + '/' in line and 'MainActivity' in line
               for line in adb('shell', 'dumpsys', 'window').splitlines())


def wait_for(test, seconds, description):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        journal = private('presents.log')
        check(not re.search(r'failed line=|render rejected|exited role=|startup timed out', journal),
              journal[-1600:])
        value = test(journal)
        if value:
            return value
        time.sleep(.5)
    raise RuntimeError('Timed out: ' + description)


def image_hash(journal):
    frames = re.findall(r'^HWC frame=\d+ slot=\d+ latch=([1-9]\d*) hash=([0-9a-f]+)$', journal, re.M)
    return frames[-1][1] if frames else None


def stable_hash(expected):
    def settled(journal):
        if image_hash(journal) != expected:
            return False
        time.sleep(.6)
        return expected if journal == private('presents.log') else False
    return wait_for(settled, 25, 'settled image ' + expected)


def screenshot(name):
    check(focused(), 'Host runner lost focus before screenshot')
    raw = subprocess.check_output(command + ['exec-out', 'screencap', '-p'], timeout=15)
    crop = Image.open(io.BytesIO(raw)).crop((left, top, left + width, top + height)).convert('RGB')
    check(crop.convert('L').getextrema()[1] > 40, 'Empty screen viewport')
    crop.save(saved / (name + '.webp'), lossless=True)


def tap(x, y):
    check(focused(), 'Host runner lost focus before touch')
    adb('shell', 'input', 'tap', str(left + round(x * width / 480)),
        str(top + round(y * height / 800)))
    time.sleep(.5)


def rows():
    return {row[2]: row for line in adb('shell', 'ps', '-AZ').splitlines()[1:]
            if len(row := line.split()) >= 5}


success = False
try:
    if args.install:
        print(adb('install', '--no-incremental', '-r', str(OUT / 'local/container.apk')).strip(), flush=True)
    if not args.staged:
        with (OUT / 'local-system.zip').open('rb') as stream:
            adb('shell', '-T', f'run-as {HOST} sh -c "umask 077 && mkdir -p files && '
                'cat > files/system.tmp && mv files/system.tmp files/local-system.zip"', stdin=stream)
    adb('shell', 'am', 'force-stop', HOST)
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
    adb('shell', f'run-as {HOST} rm -f files/b/data/presents.log')
    print(adb('shell', 'am', 'start', '-W', '-n', HOST + '/.MainActivity',
              '--ez', 'system', 'true', '--ez', 'verify', 'true').strip(), flush=True)
    wait_for(lambda log: 'system input ready' in log and image_hash(log), 120, 'visible boot and input readiness')
    wait_for(lambda log: 'ContainerHome: received android.intent.action.BOOT_COMPLETED' in private('guest.log'),
             30, 'real HOME boot broadcast')
    viewport = re.fullmatch(r'viewport=(\d+),(\d+),(\d+),(\d+)\s*', private('viewport.log'))
    check(viewport, 'Missing viewport')
    left, top, width, height = map(int, viewport.groups())
    check(top > 200 and width * 5 == height * 3, 'This exit-button test requires the marble portrait layout')
    home = stable_hash('df14525d252bda2a')
    screenshot('home')
    tap(240, 160)
    wait_for(lambda log: 'Displayed io.androidcontainer.calculator/.CalculatorActivity' in private('guest.log')
             and image_hash(log) == '796ee48c8041eda4', 90, 'real calculator launch')
    stable_hash('796ee48c8041eda4')
    for point in [(75, 350), (75, 450), (405, 640), (185, 450), (405, 735)]:
        tap(*point)  # C, 7, +, 8, =
    result = stable_hash('7ea82cecf7b87436')
    history = private('user/0/io.androidcontainer.calculator/shared_prefs/history.xml')
    values = {node.attrib.get('name'): node.text for node in ET.fromstring(history)}
    check(values.get('result') == '15' and values.get('expression') == '7 + 8 =', 'Calculation did not persist 7 + 8 = 15')
    (saved / 'history.xml').write_text(history)
    screenshot('calculator-15')
    guest = private('guest.log')
    check('FATAL EXCEPTION' not in guest and 'ANR in ' not in guest, 'Guest exception or ANR')
    peers = dict(re.findall(r'^role=(\d+) pid=(\d+) ', private('presents.log'), re.M))
    zygote = private('8.log')
    children = set(re.findall(r'^GuestZygote: child pid=(\d+) ', zygote, re.M))
    check(set(peers) == set('012345678'), 'Expected nine system roles')
    process_rows = rows()
    parent = process_rows[process_rows[peers['5']][3]]
    pids = set(peers.values()) | children
    check(parent[-1] == HOST and parent[0].startswith('u:r:untrusted_app:') and
          all(process_rows[pid][:2] == parent[:2] for pid in pids) and
          all(process_rows[pid][3] == peers['8'] for pid in children), 'Unexpected guest domain or parent')
    for package in ('io.androidcontainer.home', 'io.androidcontainer.calculator'):
        check(re.search(r'^GuestZygote: fork request uid=\d+ gid=\d+ name=' + re.escape(package) + ' ', zygote, re.M),
              'No real Zygote request for ' + package)
    print('domain:', *parent[:3], 'guest processes:', len(pids), flush=True)
    print('HOME / 7 + 8 = 15:', home, result, flush=True)
    check(focused(), 'Host runner lost focus before BACK')
    adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')
    stable_hash(home)
    screenshot('returned-home')
    inputs = private('5.log')
    events = re.findall(r'^ContainerInput: seq=(\d+) .* accepted=(true|false)$', inputs, re.M)
    check(events == [(str(i), 'true') for i in range(1, 14)], 'Expected 12 touch events and one real BACK')
    check(focused(), 'Host runner lost focus before exit')
    adb('shell', 'input', 'tap', str(left + width - 130), str(top // 2))
    wait_for(lambda log: re.search(r'^system closed frames=\d+ inputs=13 reason=host$', log, re.M) and
             not pids.intersection(rows()) and not focused(), 15, 'host exit and all guest PID cleanup')
    print('BACK restored HOME; host exit reclaimed all', len(pids), 'guest processes.', flush=True)
    print(private('presents.log').splitlines()[-1], flush=True)
    success = True
finally:
    for name in ('presents', 'guest', '0', '2', '3', '5', '6', '7', '8', 'viewport'):
        try:
            (saved / (name + '.log')).write_text(private(name + '.log'))
        except (OSError, subprocess.SubprocessError):
            pass
    if not success:
        # Stop only our package; preserve its private logs and user data.
        adb('shell', 'am', 'force-stop', HOST)
    print('Saved:', saved, flush=True)

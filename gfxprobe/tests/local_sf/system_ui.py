"""Verify the real system HOME -> calculator -> BACK -> host exit on marble."""
import argparse
import io
import hashlib
from pathlib import Path
import re
import subprocess
import sqlite3
import time
import xml.etree.ElementTree as ET
from PIL import Image
from stage_system import stage_system

HOST = 'io.androidcontainer.localsf'
OUT = Path(__file__).resolve().parents[2] / 'out'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--install', action='store_true', help='full update of container.apk; retain data')
parser.add_argument('--staged', action='store_true', help='reuse the private system ZIP')
parser.add_argument('--archive', type=Path, default=OUT / 'local-system.zip',
                    help='system ZIP to stage, unless --staged (default: out/local-system.zip)')
parser.add_argument('--fossify', action='store_true', help='install and exercise unmodified Fossify Calculator 1.4.0')
parser.add_argument('--hwui', action='store_true', help='exercise the public GLES codec with the real Fossify HWUI renderer')
parser.add_argument('--desktop', action='store_true', help='enable real SystemUI navigation and desktop transitions')
args = parser.parse_args()
if args.hwui and not args.fossify:
    parser.error('--hwui requires --fossify')
command = ['adb', '-s', args.serial]
saved = OUT / 'local' / time.strftime('system-ui-%Y%m%d-%H%M%S')
saved.mkdir(parents=True)


def adb(*parts, stdin=None):
    return subprocess.check_output(command + list(parts), text=True, errors='replace',
                                   stdin=stdin, timeout=150)


def private(name):
    # All callers supply fixed filenames, never external paths.
    return adb('shell', f'run-as {HOST} sh -c "cat files/b-test/data/{name} 2>/dev/null || true"')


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


def stable_hash(expected=None):
    def settled(journal):
        actual = image_hash(journal)
        if actual is None or (expected is not None and actual != expected):
            return False
        time.sleep(.6)
        return actual if journal == private('presents.log') else False
    return wait_for(settled, 25, 'settled image ' + str(expected))


def viewport_image():
    check(focused(), 'Host runner lost focus before screenshot')
    raw = subprocess.check_output(command + ['exec-out', 'screencap', '-p'], timeout=15)
    crop = Image.open(io.BytesIO(raw)).crop((left, top, left + width, top + height)).convert('RGB')
    check(crop.convert('L').getextrema()[1] > 40, 'Empty screen viewport')
    return crop


def screenshot(name):
    crop = viewport_image()
    crop.save(saved / (name + '.webp'), lossless=True)
    return crop


def content_hash(crop):
    # The real SystemUI clock can roll over while a popup is open. Compare
    # every app/navigation pixel, excluding only the 24dp guest status bar.
    body = crop.crop((0, round(crop.height * 24 / 800), crop.width, crop.height))
    return hashlib.sha256(body.tobytes()).hexdigest()


def stable_content(expected):
    def settled(journal):
        if not image_hash(journal) or content_hash(viewport_image()) != expected:
            return False
        time.sleep(.6)
        return expected if content_hash(viewport_image()) == expected else False
    return wait_for(settled, 25, 'restored app content ' + expected)


sent_inputs = 0


def back():
    global sent_inputs
    check(focused(), 'Host runner lost focus before BACK')
    adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')
    sent_inputs += 1


def tap(x, y):
    global sent_inputs
    check(focused(), 'Host runner lost focus before touch')
    adb('shell', 'input', 'tap', str(left + round(x * width / 480)),
        str(top + round(y * height / 800)))
    sent_inputs += 2
    time.sleep(.5)


def rows():
    return {row[2]: row for line in adb('shell', 'ps', '-AZ').splitlines()[1:]
            if len(row := line.split()) >= 5}


success = False
try:
    if args.install:
        print(adb('install', '--no-incremental', '-r', str(OUT / 'local/container.apk')).strip(), flush=True)
    if args.fossify:
        apk = OUT / 'local/fossify.apk'
        digest = hashlib.sha256(apk.read_bytes()).hexdigest()
        check(digest ==
              '7c5443c22d6d62c67dfe80df33ea9161ff0fa440f92590bcb45d7008b57613ed', 'Unexpected Fossify APK')
        current = adb('shell', f'run-as {HOST} sh -c "'
                      'if test -f files/apps/org.fossify.math.apk; then sha256sum files/apps/org.fossify.math.apk; fi"')
        unchanged = current.split()[:1] == [digest]
        if unchanged:
            print('Fossify APK unchanged; reused private import (0 upload bytes)', flush=True)
        else:
            with apk.open('rb') as stream:
                adb('shell', '-T', f'run-as {HOST} sh -c \"umask 077 && mkdir -p files/apps && '
                    'cat > files/import.tmp && mv files/import.tmp files/apps/org.fossify.math.apk\"', stdin=stream)
    if not args.staged:
        stage_system(adb, HOST, args.archive)
    adb('shell', 'am', 'force-stop', HOST)
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
    adb('shell', f'run-as {HOST} rm -f files/b-test/data/presents.log')
    print(adb('shell', 'am', 'start', '-W', '-n', HOST + '/.MainActivity',
              '--ez', 'system', 'true', '--ez', 'verify', 'true',
              '--ez', 'desktop', str(args.desktop).lower(),
              '--ez', 'hwui', str(args.hwui).lower()).strip(), flush=True)
    wait_for(lambda log: 'system input ready' in log and image_hash(log), 120, 'visible boot and input readiness')
    wait_for(lambda log: 'ContainerHome: received android.intent.action.BOOT_COMPLETED' in private('guest.log'),
             30, 'real HOME boot broadcast')
    viewport = re.fullmatch(r'viewport=(\d+),(\d+),(\d+),(\d+)\s*', private('viewport.log'))
    check(viewport, 'Missing viewport')
    left, top, width, height = map(int, viewport.groups())
    check(top > 200 and width * 5 == height * 3, 'This exit-button test requires the marble portrait layout')
    home = stable_hash()
    home_content = content_hash(screenshot('home'))
    if args.fossify:
        imports = private('imports.log')
        check(re.search(r'^package=org.fossify.math session=\d+ status=0 ', imports, re.M), 'No successful real install')
        installed = re.search(r'^installed=org.fossify.math path=(/data/app/\S+/base.apk) uid=(\d+)$', imports, re.M)
        check(installed and int(installed[2]) >= 10000, 'Expected an ordinary installed guest package')
        original = subprocess.check_output(command + ['exec-out', 'run-as', HOST, 'cat', 'files/b-test' + installed[1]], timeout=30)
        check(hashlib.sha256(original).hexdigest() == hashlib.sha256(apk.read_bytes()).hexdigest(), 'Installed APK bytes changed')
        print(imports.strip(), flush=True)
        entries = re.findall(r'ContainerHome: entry=(\d+) package=org[.]fossify[.]math', private('guest.log'))
        check(entries, 'Fossify missing from real HOME')
        tap(240, 160 + 60 * int(entries[-1]))
        wait_for(lambda log: 'Displayed org.fossify.math/.activities.MainActivity' in private('guest.log')
                 and image_hash(log) != home, 60, 'real Fossify MainActivity')
        initial = stable_hash()
        initial_content = content_hash(screenshot('fossify-main'))
        tap(452, 40)
        menu = stable_hash()
        check(menu != initial, 'Popup did not change the actual display')
        menu_content = content_hash(screenshot('fossify-menu'))
        check(menu_content != initial_content, 'Popup did not change app content')
        back()
        stable_content(initial_content)
        tap(452, 40)
        stable_content(menu_content)
        # Tap the actual first row, below the popup's rounded top padding.
        tap(318, 130)
        wait_for(lambda log: 'Displayed org.fossify.math/.activities.SettingsActivity' in private('guest.log'),
                 30, 'real Fossify SettingsActivity')
        settings = stable_hash()
        check(settings not in (initial, menu), 'Settings did not replace MainActivity')
        settings_content = content_hash(screenshot('fossify-settings'))
        check(settings_content not in (initial_content, menu_content), 'Settings did not replace app content')
        back()
        stable_content(initial_content)
        # Current SystemUI insets place '=' above the guest navigation bar;
        # the old y=755 hit RECENTS instead of the calculator key.
        for point in [(60,435), (420,615), (180,435), (420,705)]:
            tap(*point)
        result = stable_hash(None if args.hwui else '5e92cc88d5f18901')
        check(result != initial, 'Calculation did not change the actual display')
        screenshot('fossify-15')
        for name in ('calculator.db', 'calculator.db-wal'):
            data = subprocess.check_output(command + ['shell', '-T', 'run-as', HOST, 'cat',
                'files/b-test/data/user/0/org.fossify.math/databases/' + name], timeout=15)
            if name == 'calculator.db':
                check(data.startswith(b'SQLite format 3\0'), 'Missing or invalid real calculator database')
            (saved / name).write_bytes(data)
        with sqlite3.connect(saved / 'calculator.db') as database:
            calculations = database.execute('SELECT formula, result FROM history ORDER BY id').fetchall()
        check(calculations == [('7+8', '15')], 'Original app did not persist 7+8=15')
        (saved / 'calculations.txt').write_text(repr(calculations) + '\n')
        history = private('user/0/org.fossify.math/shared_prefs/Prefs.xml')
        print('Fossify main / popup / Settings:', initial, menu, settings, flush=True)
    else:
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
    if args.hwui:
        codec = private('presents.log')
        check('app renderer=hwui compositor=gpu' in zygote and
              'public encoder ES2 stencil=8' in zygote and
              re.search(r'app codec pid=\d+ op=(?:131076|131081) context=\d+ result=1 frames=[1-9]\d*', codec),
              'Missing real HWUI encoder, target completion, or GPU frames')
        check(not re.search(r'app codec (rejected|control rejected)', codec), 'GLES codec rejected a real app command')
    children = set(re.findall(r'^GuestZygote: child pid=(\d+) ', zygote, re.M))
    check(set(peers) == set('012345678'), 'Expected nine system roles')
    process_rows = rows()
    parent = process_rows[process_rows[peers['5']][3]]
    pids = set(peers.values()) | children
    live = pids.intersection(process_rows)
    check(parent[-1] == HOST and parent[0].startswith('u:r:untrusted_app:') and
          all(process_rows[pid][:2] == parent[:2] for pid in live) and
          all(process_rows[pid][3] == peers['8'] for pid in children.intersection(live)), 'Unexpected guest domain or parent')
    for package in ('io.androidcontainer.home', 'org.fossify.math' if args.fossify else 'io.androidcontainer.calculator'):
        check(re.search(r'^GuestZygote: fork request uid=\d+ gid=\d+ name=' + re.escape(package) + ' ', zygote, re.M),
              'No real Zygote request for ' + package)
    print('domain:', *parent[:3], 'guest processes:', len(pids), flush=True)
    print('HOME / 7 + 8 = 15:', home, result, flush=True)
    back()
    if args.fossify:
        stable_content(home_content)
    else:
        stable_hash(home)
    screenshot('returned-home')
    inputs = private('5.log')
    events = re.findall(r'^ContainerInput: seq=(\d+) .* accepted=(true|false)$', inputs, re.M)
    check(events == [(str(i), 'true') for i in range(1, sent_inputs + 1)], 'Unexpected or rejected real input events')
    check(focused(), 'Host runner lost focus before exit')
    adb('shell', 'input', 'tap', str(left + width - 130), str(top // 2))
    wait_for(lambda log: re.search(rf'^system closed frames=\d+ inputs={sent_inputs} reason=host$', log, re.M) and
             not pids.intersection(rows()) and not focused(), 15, 'host exit and all guest PID cleanup')
    print('BACK restored HOME; host exit reclaimed all', len(pids), 'guest processes.', flush=True)
    print(private('presents.log').splitlines()[-1], flush=True)
    success = True
finally:
    if not success and all(name in globals() for name in ('left', 'top', 'width', 'height')):
        try:
            if focused():
                screenshot('failure')
        except (OSError, RuntimeError, subprocess.SubprocessError):
            pass
    for name in ('presents', 'guest', '0', '1', '2', '3', '4', '5', '6', '7', '8', 'viewport', 'imports', 'boot-failure', 'runtime-prepare'):
        try:
            (saved / (name + '.log')).write_text(private(name + '.log'))
        except (OSError, subprocess.SubprocessError):
            pass
    if not success:
        # Stop only our package; preserve its private logs and user data.
        adb('shell', 'am', 'force-stop', HOST)
    print('Saved:', saved, flush=True)

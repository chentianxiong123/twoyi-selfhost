"""Stage a trusted, signed single APK for the private Android 13 Activity runner."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import re
import subprocess
import time

OUT = Path(__file__).resolve().parents[2] / 'out'
HOST = 'io.androidcontainer.localsf'
SDK = Path(os.environ.get('ANDROID_HOME', '/usr/local/android-sdk'))
BT = SDK / 'build-tools/35.0.1'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--apk', type=Path, help='trusted APK, defaults to the separate calculator')
parser.add_argument('--reuse-runtime', action='store_true', help='keep installed host and runtime ZIP; refresh development runner')
parser.add_argument('--bundled', action='store_true', help='use container.apk assets and check cold restart with --verify')
parser.add_argument('--verify', action='store_true', help='verify A/B stack, calculation and teardown')
parser.add_argument('--verify-fossify', action='store_true', help='exercise the unmodified Fossify 1.4.0 APK')
args = parser.parse_args()
if args.verify_fossify:
    if args.bundled or args.verify:
        parser.error('--verify-fossify requires development mode')
    args.apk = args.apk or OUT / 'local/fossify.apk'
    if hashlib.sha256(args.apk.read_bytes()).hexdigest() != '7c5443c22d6d62c67dfe80df33ea9161ff0fa440f92590bcb45d7008b57613ed':
        parser.error('Expected Fossify Calculator 1.4.0 (10)')
if args.bundled and args.apk:
    parser.error('use the phone picker to import APKs in bundled mode')
if args.verify and args.apk:
    parser.error('--verify is specific to the built-in calculator')


def adb(*cmd, stdin=None):
    return subprocess.check_output(['adb', '-s', args.serial, *cmd], text=True, errors='replace',
                                   stdin=stdin, timeout=120)


def stage(path, name):
    # The only variable remote paths are these fixed filenames, never --apk.
    with path.open('rb') as stream:
        adb('shell', '-T', f'run-as {HOST} sh -c "umask 077 && mkdir -p files && '
            f'cat > files/stage.tmp && mv files/stage.tmp files/{name}"', stdin=stream)


def private(name):
    return adb('shell', f'run-as {HOST} sh -c "cat files/r/data/{name}.log 2>/dev/null || true"')


def check(ok, message):
    if not ok:
        raise SystemExit(message)


def in_runner():
    return any('mCurrentFocus=' in line and HOST + '/' in line and 'MainActivity' in line
               for line in adb('shell', 'dumpsys', 'window').splitlines())


def focused():
    check(in_runner(), 'Host runner is not focused')


def processes():
    return [row.split() for row in adb('shell', 'ps', '-AZ').splitlines() if row.endswith(' ' + HOST)]


def stable_hash(expected=None):
    # Text/layout transitions can produce intermediate frames after attach.
    for _ in range(10):
        before = private('presents')
        time.sleep(.4)
        hashes = re.findall(r'hash=(\w+)', before)
        if hashes and (expected is None or hashes[-1] == expected) and before == private('presents'):
            return hashes[-1]
    raise SystemExit(f'Display did not settle: expected={expected}, last={hashes[-1:]}, processes={len(processes())}')


def back():
    focused()
    adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')


def quit_guest(inputs):
    back()
    for _ in range(30):
        if len(processes()) <= 1 and not in_runner():
            break
        time.sleep(.1)
    end = private('presents').splitlines()[-1]
    print(end)
    check(f'inputs={inputs} destroyed=1 reason=guest' in end and 'destroyed state=6' in private('5')
          and len(processes()) <= 1 and not in_runner(), 'Activity teardown failed')


def verify():
    rows = processes()
    check(len(rows) == 8 and all(r[0].startswith('u:r:untrusted_app:') and r[1] == rows[0][1] for r in rows),
          'Expected host and 7 guest processes under one ordinary application UID')
    print('domain:', rows[0][0], rows[0][1], 'processes:', len(rows))
    log = private('5')
    target = 'org.fossify.math.activities.MainActivity' if args.verify_fossify else 'io.androidcontainer.calculator.CalculatorActivity'
    check(target in log and '"/data/target.apk"' in log, 'Expected the separate calculator DEX')
    # Obtain actual view coordinates from the host, independent of system bars.
    match = re.search(r'viewport=(\d+),(\d+),(\d+),(\d+)', private('viewport'))
    check(match, 'No host viewport')
    left, top, width, height = map(int, match.groups())
    # A fresh numeric entry replaces any restored result. Wait for startup
    # transitions before dispatching the first touch.
    initial = stable_hash()
    def tap(x, y):
        focused()
        adb('shell', 'input', 'tap', str(left + round(x*width/480)), str(top + round(y*height/800)))
        time.sleep(.18)

    def screen():
        from PIL import Image
        focused()
        data = subprocess.check_output(['adb', '-s', args.serial, 'exec-out', 'screencap', '-p'], timeout=10)
        crop = Image.open(io.BytesIO(data)).crop((left, top, left+width, top+height)).convert('RGB')
        check(crop.convert('L').getextrema()[1] > 40, 'Empty host viewport')
        return hashlib.sha256(crop.tobytes()).hexdigest()

    def reconnect(expected, delayed_screen=None):
        before = screen()
        if delayed_screen:
            focused()
            x, y = str(left + width//2), str(top + height//2)
            adb('shell', 'input', 'motionevent', 'DOWN', x, y)
            time.sleep(.85)
            focused()
            adb('shell', 'input', 'motionevent', 'UP', x, y)
        pids = set(adb('shell', 'pidof', HOST).split())
        check(len(pids) == 8, 'Missing guest before HOME')
        journal = private('presents')
        focused()
        adb('shell', 'input', 'keyevent', 'KEYCODE_HOME')
        for _ in range(30):
            if 'display detached ' in private('presents')[len(journal):]:
                break
            time.sleep(.15)
        else:
            raise SystemExit('HOME did not detach the display')
        check(not in_runner(), 'Runner still focused after HOME')
        time.sleep(5.5)  # longer than the HWC request timeout
        check(pids == set(adb('shell', 'pidof', HOST).split()), 'Guest exited while detached')
        if delayed_screen:
            offscreen = private('presents')[len(journal):].split('display detached ', 1)[-1]
            check(re.search(r'offscreen frame=\d+ slot=\d+ latch=0 hash=' + expected, offscreen),
                  'Expected a new guest frame while detached: ' + offscreen[-300:])
        adb('shell', 'am', 'start', '-W', '--activity-single-top', '-a', 'android.intent.action.MAIN',
            '-c', 'android.intent.category.LAUNCHER', '-n', HOST + '/.MainActivity')
        for _ in range(30):
            delta = private('presents')[len(journal):]
            if in_runner() and re.search(r'display attached generation=\d+ frames=\d+ latch=[1-9]\d*', delta):
                break
            time.sleep(.15)
        else:
            raise SystemExit('No completed reattach transaction')
        stable_hash(expected)
        check(pids == set(adb('shell', 'pidof', HOST).split()), 'Session relaunched on return')
        actual = screen()
        check(actual == (delayed_screen or before), 'Restored viewport does not match the expected screen')
        print('HOME / resume: same 8 PIDs, verified screen', actual[:16], delta.strip()[-240:])

    if args.verify_fossify:
        check('SplashActivity.Green' in log and 'redirect to' in log, 'Missing launcher redirect')
        main = re.search(r'resumed state=3 (org\.fossify\.math\.activities\.MainActivity@\w+)', log)
        check(main, 'No resumed calculator instance')
        tap(452,40)
        menu = stable_hash()
        check(menu == 'bd370a6537798973' and 'panel frame=' in private('presents'),
              'Expected the composited Settings/About popup')
        back()
        check(stable_hash() == initial and 'LocalWindows: removed PopupWindow:' in private('5'),
              'BACK did not dismiss just the popup')
        tap(452,40)
        check(stable_hash() == menu, 'Popup could not be reopened')
        tap(318,99)
        settings = stable_hash()
        trace = private('5')
        child = re.search(r'resumed state=3 (org\.fossify\.math\.activities\.SettingsActivity@\w+)', trace)
        check(child and settings == 'd7f4bf1e805ab383' and 'stopped state=5 ' + main[1] in trace
              and trace.count('LocalWindows: removed PopupWindow:') == 2, 'Settings not displayed')
        tap(150,175)
        appearance = stable_hash()
        trace = private('5')
        detail = re.search(r'resumed state=3 (org\.fossify\.commons\.activities\.CustomizationActivity@\w+)', trace)
        check(detail and appearance == '4fc79dd736f5d4ff' and 'stopped state=5 ' + child[1] in trace,
              'Appearance did not cover Settings')
        tap(150,425)
        font = stable_hash('4753c3538df4cbf2')
        reconnect(font)
        back()
        check(stable_hash() == appearance, 'BACK did not dismiss just the dialog')
        tap(150,425)
        stable_hash(font)
        tap(60,110)
        check(stable_hash() == appearance, 'Outside touch did not dismiss the dialog')
        tap(150,425)
        stable_hash(font)
        # Selecting the current value still marks the page dirty. Discard it.
        tap(105,344)
        check(stable_hash() == '6259dab2bc19ac2a', 'Font selection did not reach the app')
        back()
        confirm = stable_hash('2972c0d15429571f')
        tap(267,454)
        returned = stable_hash()
        trace = private('5')
        check('destroyed state=6 ' + detail[1] in trace and 'restored state=3 ' + child[1] in trace
              and returned in (settings, '52282f85e7b760a6') and trace.count(' type=2\n') == 4
              and trace.count('LocalWindows: removed ') == 6, 'Discard did not restore Settings')
        print('Fossify appearance / font dialog / confirmation / restored Settings:', appearance, font, confirm, returned)
        back()
        restored = stable_hash()
        trace = private('5')
        check('destroyed state=6 ' + child[1] in trace and 'restored state=3 ' + main[1] in trace
              and restored == initial, 'Settings BACK did not restore the same calculator')
        print('Fossify popup / Settings / restored main:', menu, settings, restored)
        for point in [(60,455), (420,650), (180,455), (420,755)]:
            tap(*point)
        digest = stable_hash()
        print('Fossify final image:', digest)
        check(digest == '2933ca067e3d2327', 'Unexpected Fossify result image')
        quit_guest(33)  # Fourteen taps and five BACK events.
        return

    # Interrupt a pending operation that is never written to SharedPreferences.
    tap(75,450)
    tap(405,640)
    pending = stable_hash()
    tap(240,50)
    second = stable_hash()
    trace = private('5')
    first = re.search(r'resumed state=3 (\S+CalculatorActivity@\w+)', trace)
    check(first and 'stopped state=5 ' + first[1] in trace and 'resumed state=3 io.androidcontainer.calculator.SecondActivity@' in trace
          and second != pending, 'Second activity did not replace the calculator')
    # Keep enough live Dialog surfaces to exceed the direct pool, then
    # reopen after dismissal to prove old loans can actually be retired.
    dialogs = [
        ('ac7b40c9fde83dca', '3d3f2ced7a67c34d'),
        ('9eb3f4a1190038e4', '45056f55b61953b'),
        ('1e0efc37438d5bab', '3b043b38667be237'),
        ('64f5cd973b5da8a6', '22dfde7005dfb69e'),
        ('5f08f7b828a3278d', 'b4c75f013ead05c6'),
    ]
    def open_and_touch(pair):
        for expected in pair:
            tap(240,400)
            stable_hash(expected)
    for depth, pair in enumerate(dialogs, 1):
        open_and_touch(pair)
        print('Full-screen dialog:', depth, *pair)
        if depth == 1:
            changed_screen = screen()
        if depth == 5:
            reconnect(pair[1])
    for _, updated in reversed(dialogs[:-1]):
        back()
        stable_hash(updated)
    back()
    stable_hash(second)
    for attempt in range(3):
        if attempt == 0:
            tap(240,400)
            stable_hash(dialogs[0][0])
            reconnect(dialogs[0][1], changed_screen)
        else:
            open_and_touch(dialogs[0])
        back()
        stable_hash(second)
    trace = private('5')
    check(trace.count(' type=2\n') == 8 and trace.count('LocalWindows: removed ') == 8,
          'Full-screen windows not balanced')
    back()
    restored = stable_hash()
    trace = private('5')
    check('destroyed state=6 io.androidcontainer.calculator.SecondActivity@' in trace
          and 'restored state=3 ' + first[1] in trace and restored == pending, 'Original A not restored')
    print('7 + pending / B / restored A:', pending, second, restored)
    tap(185,450)
    tap(405,735)
    time.sleep(1)
    log = private('presents')
    frames = re.findall(r'(HWC|offscreen) frame=(\d+) slot=(\d+) latch=(\d+) hash=(\w+)', log)
    check(frames and frames[-1][-1] == 'ac88443da07a6d2e' and len({f[-1] for f in frames}) > 4,
          'Unexpected initial or final calculator image; inspect presents.log')
    last_latch = 0
    for i, (kind, n, slot, latch, digest) in enumerate(frames):
        check(int(n) == i, 'Missing guest frame')
        if kind == 'offscreen':
            check(latch == '0', 'Detached frame reported as displayed')
        else:
            check(int(latch) > last_latch, 'Missing or unordered presents')
            last_latch = int(latch)
    time.sleep(.6)
    check(private('presents') == log, 'Did not observe idle display')
    check(re.search(r'panel frame=\d+ samples=1 slots=0 full=1', log),
          'No frame sampled an independent full-screen fallback buffer')
    print('SF cached presents:', log.count('cached frame='))
    print('7 + 8 = 15, first and last presents:', frames[0], frames[-1])
    quit_guest(52)  # Five calculator taps, 16 dialog presses and ten BACK events.
    journal = private('presents')
    check(f'activity closed frames={len(frames)} ' in journal, 'Present journal incomplete at teardown')
    stats = re.search(r'windows allocated=(\d+) retired=(\d+) spills=(\d+)', journal)
    check(stats and int(stats[1]) > 8 and int(stats[2]) > 0 and int(stats[3]) > 0,
          f'Missing full-screen reuse or overflow: {stats and stats[0]}')
    print(stats[0])


def run():
    if args.bundled:
        if not args.reuse_runtime:
            print(adb('install', '--no-incremental', '-r', str(OUT / 'local/container.apk')).strip())
        launch()
        if args.verify:
            verify()
            launch()
            digest = stable_hash()
            check(digest == 'ac88443da07a6d2e', 'Saved calculation missing on cold start')
            print('Cold restart restored 7 + 8 = 15:', digest)
            quit_guest(1)
        return
    target = args.apk or OUT / 'local/calculator.apk'
    subprocess.run([BT / 'apksigner', 'verify', target.resolve(strict=True)], check=True)
    if not args.reuse_runtime:
        print(adb('install', '--no-incremental', '-r', str(OUT / 'local/localsf.apk')).strip())
        stage(OUT / 'local-activity.zip', 'local-sf.zip')
    stage(OUT / 'local/runner.apk', 'runner.apk')
    stage(target, 'target.apk')
    launch()
    if args.verify or args.verify_fossify:
        verify()


def launch():
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
    for _ in range(20):
        if 'mScreenOnFully=true' in adb('shell', 'dumpsys', 'window', 'policy'):
            break
        time.sleep(.1)
    print(adb('shell', 'am', 'start', '-S', '-W', '-a', 'android.intent.action.MAIN', '-c',
              'android.intent.category.LAUNCHER', '-n', HOST + '/.MainActivity', '--ez', 'bundled', str(args.bundled).lower(),
              '--ez', 'verify', str(args.verify or args.verify_fossify).lower()).strip())
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        # logcat may drop early frames. Match the journal to the current
        # session's live guest PID, excluding stale files during extraction.
        log = private('presents')
        scene = re.search(r'role=5 pid=(\d+) ', log)
        if scene and 'HWC frame=0 ' in log and scene[1] in adb('shell', 'pidof', HOST).split():
            guest = private('5')
            if 'resumed state=3' in guest and 'root=android.view.ViewRootImpl' in guest:
                print(guest.strip())
                return
        time.sleep(.25)
    raise SystemExit(log[-1200:] + '\n' + private('5')[-3000:])


try:
    run()
except BaseException:
    if args.verify or args.verify_fossify:
        print(private('5')[-3500:], private('presents')[-500:])
    raise
finally:
    if args.verify or args.verify_fossify:
        adb('shell', 'am', 'force-stop', HOST)

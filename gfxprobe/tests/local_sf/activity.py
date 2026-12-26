"""Stage a trusted, signed single APK for the private Android 13 Activity runner."""
import argparse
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
parser.add_argument('--reuse-runtime', action='store_true', help='keep installed host, runtime ZIP and runner')
parser.add_argument('--verify', action='store_true', help='exercise calculator and close the host')
args = parser.parse_args()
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


def focused():
    check(any('mCurrentFocus=' in line and HOST + '/' in line
              for line in adb('shell', 'dumpsys', 'window').splitlines()), 'Host is not focused')


def processes():
    return [row.split() for row in adb('shell', 'ps', '-AZ').splitlines() if row.endswith(' ' + HOST)]


def verify():
    # Verify an end-to-end calculation without querying the app's private UI
    # state. Expected 480x800 RGBA hashes are specific to the bundled fixture,
    # Android 13 resources and fonts. The final image includes "7 + 8 = 15".
    rows = processes()
    check(len(rows) == 8 and all(r[0].startswith('u:r:untrusted_app:') and r[1] == rows[0][1] for r in rows),
          'Expected host and 7 guest processes under one ordinary application UID')
    print('domain:', rows[0][0], rows[0][1], 'processes:', len(rows))
    log = private('5')
    check('io.androidcontainer.calculator.CalculatorActivity' in log and '"/data/target.apk"' in log,
          'Expected the separate calculator DEX')
    # Obtain actual view coordinates from the host, independent of system bars.
    match = re.search(r'viewport=(\d+),(\d+),(\d+),(\d+)', private('viewport'))
    check(match, 'No host viewport')
    left, top, width, height = map(int, match.groups())
    for x, y in [(75, 450), (405, 640), (185, 450), (405, 735)]:
        focused()
        adb('shell', 'input', 'tap', str(left + round(x*width/480)), str(top + round(y*height/800)))
        time.sleep(.18)
    time.sleep(1)
    log = private('presents')
    frames = re.findall(r'HWC frame=(\d+) slot=(\d+) latch=(\d+) hash=(\w+)', log)
    check(frames and frames[0][-1] == '796ee48c8041eda4' and frames[-1][-1] == 'ac88443da07a6d2e',
          'Unexpected initial or final calculator image; inspect presents.log')
    check(all(int(n) == i and (not i or int(latch) > int(frames[i-1][2]))
              for i, (n, slot, latch, digest) in enumerate(frames)), 'Missing or unordered presents')
    time.sleep(.6)
    check(private('presents') == log and len(frames) < 128, 'Did not observe idle display')
    print('7 + 8 = 15, first and last presents:', frames[0], frames[-1])
    focused()
    adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')
    for _ in range(30):
        if len(processes()) <= 1:
            break
        time.sleep(.1)
    end = private('presents').splitlines()[-1]
    print(end)
    check('inputs=8 destroyed=1' in end and 'destroyed state=6' in private('5') and len(processes()) <= 1,
          'Activity teardown failed')


def run():
    target = args.apk or OUT / 'local/calculator.apk'
    subprocess.run([BT / 'apksigner', 'verify', target.resolve(strict=True)], check=True)
    if not args.reuse_runtime:
        print(adb('install', '--no-incremental', '-r', str(OUT / 'local/localsf.apk')).strip())
        stage(OUT / 'local-activity.zip', 'local-sf.zip')
        stage(OUT / 'local/runner.apk', 'runner.apk')
    stage(target, 'target.apk')
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
    print(adb('shell', 'am', 'start', '-S', '-W', '-a', 'android.intent.action.MAIN', '-c',
              'android.intent.category.LAUNCHER', '-n', HOST + '/.MainActivity').strip())
    parent = adb('shell', 'pidof', HOST).split()[0]
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        log = adb('shell', 'logcat', '-d', '--pid=' + parent, '-s', 'ACLocal:I', 'ACRender:I')
        log = log[log.rfind('root=/data/'):]
        if 'FAIL ' in log:
            break
        if 'HWC frame=0 ' in log:
            guest = private('5')
            print(guest.strip())
            if 'resumed state=3' in guest and 'root=android.view.ViewRootImpl' in guest:
                if args.verify:
                    verify()
                return
        time.sleep(.25)
    raise SystemExit(log[-1200:] + '\n' + private('5')[-3000:])


try:
    run()
finally:
    if args.verify:
        adb('shell', 'am', 'force-stop', HOST)

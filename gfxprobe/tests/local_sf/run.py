"""Install and check a local SF cold start. ADB does not carry graphics traffic."""
import argparse
import re
import subprocess
import time
from pathlib import Path

OUT = Path(__file__).resolve().parents[2] / 'out'
PACKAGE = 'io.androidcontainer.localsf'
parser = argparse.ArgumentParser()
parser.add_argument('serial')
parser.add_argument('--staged', action='store_true', help='reuse the installed APK and private archive')
parser.add_argument('--touch', action='store_true')
parser.add_argument('--sketch', action='store_true')
options = parser.parse_args()
verify_touch = options.touch


def adb(*args, stdin=None):
    return subprocess.check_output(['adb', '-s', options.serial, *args], stdin=stdin, timeout=60, text=True)


def processes():
    return [line.split() for line in adb('shell', 'ps', '-AZ').splitlines() if line.endswith(' ' + PACKAGE)]


def check(condition, reason):
    if not condition:
        raise SystemExit(reason)


def check_window(log, scene):
    stats = re.search(r'window inputs=(\d+) used=(0x[0-9a-f]+) imports=(\d+)', log)
    check(stats, 'Missing window imports')
    inputs, used, imports = (int(value, 0) for value in stats.groups())
    check(2 <= inputs <= 4 and used < (1 << inputs) and used.bit_count() >= 2 and imports >= 180,
          'Window buffer reuse mismatch')
    if options.sketch:
        check('Sketch: vm=' in scene and 'classpath=/data/sketch.apk' in scene and
              re.findall(r'Sketch: Canvas posted=(\d+)', scene) == ['1', '180'], 'Missing guest ART/Canvas posts')
    else:
        posted = re.findall(r'ANativeWindow posted=(\d+) size=480x800 stride=(\d+)', scene)
        check([n for n, stride in posted] == ['1', '180'] and all(int(stride) >= 480 for n, stride in posted),
              'Missing ANativeWindow posts')
    hashes = re.findall(r'HWC frame=.*? hash=([0-9a-f]+)', log)
    check(len(hashes) == len(set(hashes)) == 180, 'Missing or repeated output frame')
    print(f'PASS: {imports} window imports, {used.bit_count()} inputs used, 180 distinct output hashes')
    if verify_touch:
        events = [tuple(map(int, m)) for m in re.findall(
            r'Window: touch frame=(\d+) action=(\d+) x=(\d+) y=(\d+)', scene)]
        check([e[1:] for e in events] == [(1,120,200), (3,360,400), (2,240,600), (1,0,0), (4,0,0)],
              f'Unexpected guest touch sequence: {events}')
        numbers = [e[0] for e in events]
        check(0 < numbers[0] and numbers[-1] < 180 and numbers == sorted(set(numbers)), 'Touch frame order')
        if options.sketch:
            samples = {int(n): pixels.split(',') for n, pixels in re.findall(r'ink frame=(\d+) pixels=([0-9a-f,]+)', log)}
            ink = 'ff555a16'  # RGBA bytes for Sketch's first pen, as little-endian uint32
            for n, count in zip([0, *numbers, 179], [0, 1, 2, 3, 3, 3, 3]):
                check(n in samples and [pixel == ink for pixel in samples[n]] == [i < count for i in range(3)],
                      f'Unexpected pen stroke at {n}: {samples.get(n)}')
            print('PASS: pen down, segment midpoint, up endpoint and retained ink through frame 179')
        print('PASS: view MotionEvent -> guest window -> verified output', [(n, hashes[n]) for n in numbers])


def run():
    extra = ['--ez', 'verifyTouch', 'true'] if verify_touch else []
    if options.sketch:
        extra += ['--ez', 'sketch', 'true']
    print(adb('shell', 'am', 'start', '-W', '-S', '-n', PACKAGE + '/.MainActivity', *extra).strip())
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        rows = processes()
        if len(rows) == 8:
            break
        if rows:
            status = adb('shell', 'logcat', '-d', '-t', '400', '--pid=' + rows[0][2], '-s', 'ACLocal:I')
            if 'FAIL local SF' in status or 'FAIL prepare' in status:
                raise SystemExit(status)
        time.sleep(.25)
    check(len(rows) == 8, 'Did not observe launcher + seven guest processes; inspect app-private files/r/data/*.log')
    for row in rows:
        print(' '.join(row))
    check(all(row[0].startswith('u:r:untrusted_app:') and row[1] == rows[0][1] for row in rows), 'Unexpected app domain')
    pids = {row[2] for row in rows}
    parent, = pids - {row[2] for row in rows if row[3] in pids}
    children = pids - {parent}
    check(all(row[3] == parent for row in rows if row[2] in children), 'Unexpected parent')
    log = ''
    while time.monotonic() < deadline:
        log = adb('shell', 'logcat', '-d', '--pid=' + parent, '-s', 'ACLocal:I', 'ACRender:I')
        # PIDs are recycled. Only use the last run and require matching children.
        log = log[log.rfind('root=/data/'):]
        if 'PASS local SF' in log or 'FAIL local SF' in log:
            break
        time.sleep(.6)
    for line in log.splitlines():
        if 'HWC frame=' not in line or re.search(r'frame=(0|1|90|179) ', line):
            print(line)
    journal = adb('shell', 'run-as', PACKAGE, 'cat', 'files/r/data/presents.log')
    roles = re.findall(r'role=(\d) pid=(\d+) (\S+)', journal)
    check([int(role) for role, _, _ in roles] == list(range(7)) and
          {pid for _, pid, _ in roles} == children, 'Process mismatch')
    if options.sketch:
        check(roles[5][2] == 'system/bin/app_process64', 'Not a guest Android runtime')
        runtime = adb('shell', 'run-as', PACKAGE, 'cat', 'files/r/data/guest.log')
        entry = 'AndroidRuntime: Calling main entry io.androidcontainer.sketch.Sketch'
        check(entry in runtime, 'Guest RuntimeInit did not enter Sketch')
        print(entry)
    check('PASS local SF' in log and 'verified frames=180' in log, 'Local SF failed')
    frames = [tuple(map(int, m)) for m in re.findall(r'HWC frame=(\d+) slot=(\d+) latch=(\d+)', journal)]
    check(len(frames) == 180 and all(n == i and slot == (frames[0][1] ^ (i % 2)) and
          (not i or latch > frames[i-1][2]) for i, (n, slot, latch) in enumerate(frames)), 'Frame order mismatch')
    check([row[2] for row in processes()] == [parent], 'Guest child still present after PASS')
    for role in ('0', '5', '6'):
        text = adb('shell', 'run-as', PACKAGE, 'cat', f'files/r/data/{role}.log')
        if role == '5':
            check_window(journal, text)
        for line in text.splitlines():
            if role != '6' or any(word in line for word in ('libGLES_container', 'renderer  :', 'Active display is')):
                print(line)
    print('PASS: 180 alternating presents, increasing latch times, seven guest children reaped')


if not options.staged:
    print(adb('install', '--no-incremental', '-r', str(OUT / 'local/localsf.apk')).strip())
    with (OUT / ('local-sketch.zip' if options.sketch else 'local-sf.zip')).open('rb') as archive:
        adb('shell', '-T', f'run-as {PACKAGE} sh -c "umask 077 && mkdir -p files && '
            'cat > files/local-sf.tmp && chmod 600 files/local-sf.tmp && mv files/local-sf.tmp files/local-sf.zip"', stdin=archive)
try:
    run()
finally:
    adb('shell', 'am', 'force-stop', PACKAGE)

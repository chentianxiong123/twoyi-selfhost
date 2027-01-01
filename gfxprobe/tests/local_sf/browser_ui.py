"""Exercise an installed container: real browser scroll/navigation and desktop task restore.

Never installs the host or stages a ZIP. Normal files/b user data is preserved.
Requires the existing private WebMonkey and Fossify imports. DOM reports are
observations only; every browser/desktop action goes through real host input.
"""
import argparse
import functools
import http.server
import io
import json
from pathlib import Path
import re
import shlex
import signal
import subprocess
import threading
import time
import uuid

from PIL import Image

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--port', type=int, default=18765)
parser.add_argument('--rounds', type=int, default=4, choices=range(1, 13))
parser.add_argument('--persistent', action='store_true',
                    help='Reuse b-test data through normal startup, temporarily renaming and restoring b')
parser.add_argument('--host-resume', action='store_true',
                    help='Also leave via phone HOME and verify the same live browser after return')
args = parser.parse_args()
HERE = Path(__file__).resolve().parent
saved = HERE.parents[1] / 'out/local' / time.strftime('browser-ui-%Y%m%d-%H%M%S')
saved.mkdir(parents=True)
HOST = 'io.androidcontainer.localsf'
BROWSER = 'com.github.warren_bank.webmonkey'
CALCULATOR = 'org.fossify.math'
command = ['adb', '-s', args.serial]
token = uuid.uuid4().hex
events, rounds = [], []
lock = threading.Lock()
root = 'b-test'
input_ready_at = None


def adb(*parts):
    return subprocess.check_output(command + list(parts), text=True, errors='replace', timeout=30)


def private(script):
    return adb('shell', 'run-as ' + HOST + ' sh -c ' + shlex.quote(script))


def log(name):
    return private('cat files/' + root + '/data/' + name + '.log 2>/dev/null || true')


def normal_state():
    directory = 'b-browser-saved' if reserved else 'b'
    lines = private('sha256sum files/' + directory + '/data/system/packages.xml; '
                    'stat -c "%i %Y" files/' + directory + '/data/system/packages.xml').splitlines()
    check(len(lines) == 2, 'Missing normal packages.xml identity')
    return lines[0].split()[0], lines[1]


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def focused():
    return any('mCurrentFocus=' in line and HOST + '/' in line and 'MainActivity' in line
               for line in adb('shell', 'dumpsys', 'window').splitlines())


def wait_for(test, description, seconds=30):
    global input_ready_at
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        journal = log('presents')
        if input_ready_at is None and 'system input ready' in journal:
            input_ready_at = time.monotonic()
        check(not re.search(r'rejected|failed line=|startup timed out|window pool full|exited role=', journal),
              'Guest/codec failure: ' + journal[-1600:])
        result = test()
        if result:
            return result
        time.sleep(.3)
    raise RuntimeError('Timed out: ' + description)


def observed(test, after=0):
    with lock:
        return next((e for e in reversed(events[after:]) if test(e)), None)


def settled_browser(after=0):
    event = observed(lambda e: True)
    if (event and event['event'] == 'settled' and event['sequence'] > after and
            event['page'] == 'first' and event['visible'] == 'visible' and
            120 < 740 - event['height'] * 480 / event['width'] < 220):
        return event


def position():
    with lock:
        return len(events)


def tap(x, y):
    check(focused(), 'Host lost focus before tap')
    adb('shell', 'input', 'tap', str(left + round(x * width / 480)),
        str(top + round(y * height / 800)))


def element(event, name):
    # Guest density is 200dpi; the actual DOM width supplies its CSS scale.
    # SystemUI's 48dp navigation bar ends the browser WebView at guest y=740.
    scale = 480 / event['width']
    web_top = 740 - event['height'] * scale
    check(120 < web_top < 220, 'Unexpected browser layout: ' + str(event))
    tap(event[name]['x'] * scale, web_top + event[name]['y'] * scale)


def back():
    check(focused(), 'Host lost focus before BACK')
    adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')


def swipe():
    check(focused(), 'Host lost focus before swipe')
    adb('shell', 'input', 'swipe', str(left + width // 2), str(top + round(height * .78)),
        str(left + width // 2), str(top + round(height * .35)), '500')


def screenshot(name):
    check(focused(), 'Host lost focus before screenshot')
    raw = subprocess.check_output(command + ['exec-out', 'screencap', '-p'], timeout=15)
    crop = Image.open(io.BytesIO(raw)).crop((left, top, left + width, top + height)).convert('RGB')
    check(crop.convert('L').getextrema()[1] > 40, 'Empty display')
    crop.save(saved / (name + '.webp'), lossless=True)


def processes():
    return {r[2]: r for line in adb('shell', 'ps', '-AZ').splitlines()[1:]
            if len(r := line.split()) >= 5}


def guest_pids():
    return (set(re.findall(r'^role=\d+ pid=(\d+) ', log('presents'), re.M)) |
            set(re.findall(r'^GuestZygote: child pid=(\d+) ', log('8'), re.M)))


class Page(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        if self.path != '/observe':
            self.send_error(404)
            return
        length = int(self.headers.get('Content-Length', '0'))
        if not 0 < length <= 4096:
            self.send_error(413)
            return
        event = json.loads(self.rfile.read(length))
        if event.get('token') != token:
            self.send_error(403)
            return
        event['received'] = time.monotonic()
        with lock:
            events.append(event)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *_):
        pass


server = http.server.ThreadingHTTPServer(('127.0.0.1', args.port),
    functools.partial(Page, directory=str(HERE / 'browser')))
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
reverse = started_session = success = reserved = False
started = time.monotonic()
before_state = None


def terminate(*_):
    raise KeyboardInterrupt('Terminated; restoring normal data')


signal.signal(signal.SIGTERM, terminate)
try:
    own_user = private('id -un').strip()
    own = [r for r in processes().values() if r[1] == own_user]
    check(not focused() and (not own or len(own) == 1 and own[0][-1] == HOST),
          'Exit existing container before this check')
    private('test ! -e files/b-browser-saved && test ! -e files/browser-persistent.lock')
    for package, digest in ((BROWSER, '1a07732059afa2cca5a8487799187836929538ba5ee36c6a2c246f56d17de94c'),
                            (CALCULATOR, '7c5443c22d6d62c67dfe80df33ea9161ff0fa440f92590bcb45d7008b57613ed')):
        check(private('sha256sum files/apps/' + package + '.apk').split()[0] == digest,
              'Unexpected private import: ' + package)
    before_state = normal_state()
    if args.persistent:
        # No copy, extraction or data reset. Refuse leftovers from an interrupted
        # check so a later run cannot overwrite the original user directory.
        adb('shell', 'am', 'force-stop', HOST)
        check(not any(r[1] == own_user for r in processes().values()), 'Host did not stop')
        private('test -d files/b && test -d files/b-test && '
                'test ! -e files/b-browser-saved && mkdir files/browser-persistent.lock')
        reserved = True
        private('mv files/b files/b-browser-saved')
        private('mv files/b-test files/b')
        root = 'b'
    check(f'tcp:{args.port} ' not in adb('reverse', '--list'), 'Port already reversed; choose another --port')
    adb('reverse', f'tcp:{args.port}', f'tcp:{args.port}')
    reverse = True
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
    # An existing persistent root still has the previous session journal.
    # Do not mistake its readiness marker for this new cold start.
    private('rm -f files/' + root + '/data/presents.log')
    launch_started = time.monotonic()
    started_session = True
    print(adb('shell', 'am', 'start', '-W', '-n', HOST + '/.MainActivity',
              '--ez', 'system', 'true', '--ez', 'verify', str(not args.persistent).lower(), '--ez', 'desktop', 'true',
              '--es', 'package', BROWSER, '--es', 'url',
              f'http://127.0.0.1:{args.port}/continuity.html?token={token}').strip(), flush=True)
    current = wait_for(lambda: observed(lambda e: e['event'] == 'pageshow' and e['page'] == 'first'),
                       'real browser DOM', 150)
    # SystemUI can attach its navigation bar after the initial pageshow.
    # Wait for the resulting real DOM resize before using touch coordinates.
    current = wait_for(settled_browser, 'settled browser insets')
    viewport = re.fullmatch(r'viewport=(\d+),(\d+),(\d+),(\d+)\s*', log('viewport'))
    check(viewport, 'Missing viewport')
    left, top, width, height = map(int, viewport.groups())
    check(top > 200 and width * 5 == height * 3, 'Expected marble portrait display')
    wait_for(lambda: 'system input ready' in log('presents') and focused(), 'visible input')
    screenshot('browser-initial')
    peers = dict(re.findall(r'^role=(\d+) pid=(\d+) ', log('presents'), re.M))
    check(set(peers) == set('012345678'), 'Missing system roles')
    imports = log('imports')
    if args.persistent:
        check(len(re.findall(r'^retained=', imports, re.M)) == 3 and 'session=' not in imports,
              'Expected all three imported APKs to be retained: ' + imports)
    first_click_seconds = None
    print('Browser visible; running', args.rounds, 'continuous desktop rounds', flush=True)
    for number in range(1, args.rounds + 1):
        # pageshow/visibility can precede the renderer's first input-ready
        # frame after navigation or task restore. Observe real frames first.
        current = wait_for(settled_browser, 'settled browser before interaction')
        mark = position()
        element(current, 'count')
        current = wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['event'] == 'click'
                                           and e['clicks'] == number, mark), 'JS counter')
        if first_click_seconds is None:
            first_click_seconds = current['received'] - launch_started
        for _ in range(2):
            previous_y, mark = current['scrollY'], position()
            swipe()
            current = wait_for(lambda: observed(lambda e: e['page'] == 'first' and
                              e['event'] == 'scroll' and e['scrollY'] > previous_y + 50, mark), 'DOM scroll')
        screenshot(f'{number}-scrolled')
        # Require a newer animation-frame observation, rather than inferring
        # stability from silence on the HTTP reporting channel.
        after_scroll = current['sequence']
        current = wait_for(lambda: settled_browser(after_scroll), 'settled browser after scroll')
        scroll_y, mark = current['scrollY'], position()
        element(current, 'next')
        wait_for(lambda: observed(lambda e: e['page'] == 'second' and e['event'] == 'pageshow', mark), 'second page')
        mark = position()
        back()
        current = wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['event'] == 'pageshow'
                                           and e['clicks'] == number, mark), 'browser history BACK')
        wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['scrollY'] >= scroll_y - 3, mark),
                 'history scroll restoration')
        # Tap the real guest SystemUI HOME, launch another guest package, then
        # restore the existing browser task through the real recent-task UI.
        browser_instance = current['instance']
        mark = position()
        journal_mark = len(log('guest'))
        tap(240, 774)
        wait_for(lambda: 'ContainerHome: resumed' in log('guest')[journal_mark:], 'guest HOME')
        entries = re.findall(r'ContainerHome: entry=(\d+) package=' + re.escape(CALCULATOR), log('guest'))
        check(entries, 'Calculator absent from HOME')
        tap(240, 200 + 60 * int(entries[-1]))
        wait_for(lambda: re.search(r'ActivityTaskManager: START .*cmp=org[.]fossify[.]math/',
                                  log('guest')[journal_mark:]), 'calculator task launch')
        if number == 1:
            wait_for(lambda: 'Displayed org.fossify.math/' in log('guest')[journal_mark:], 'calculator first draw')
        wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['visible'] == 'hidden', mark),
                 'browser background')
        time.sleep(1)
        screenshot(f'{number}-calculator')
        recent_mark = len(log('guest'))
        tap(375, 774)
        wait_for(lambda: re.search(r'ContainerRecents: entry=\d+ task=\d+ package=' + re.escape(BROWSER),
                                  log('guest')[recent_mark:]), 'real recent tasks')
        recents = log('guest')[recent_mark:]
        match = re.search(r'ContainerRecents: entry=(\d+) task=(\d+) package=' + re.escape(BROWSER), recents)
        mark = position()
        tap(170, 145 + 80 * int(match[1]))
        wait_for(lambda: 'ContainerRecents: restored task=' + match[2] in log('guest')[recent_mark:],
                 'restore original browser task')
        current = wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['visible'] == 'visible'
                          and e['event'] == 'visibility' and e['instance'] == browser_instance
                          and e['clicks'] == number and e['scrollY'] >= scroll_y - 3, mark), 'same browser document restored')
        screenshot(f'{number}-restored')
        live = processes()
        check(all(pid in live for pid in peers.values()), 'System role restarted during task switching')
        rounds.append({'round': number, 'clicks': current['clicks'], 'scrollY': current['scrollY'],
                       'task': int(match[2]), 'instance': current['instance']})
        print('Round', number, 'passed:', rounds[-1], flush=True)
    resume = None
    if args.host_resume:
        before_pids = {pid for pid, r in processes().items() if r[1] == own_user}
        before_prepare = log('runtime-prepare')
        journal_mark = len(log('presents'))
        check(focused(), 'Host lost focus before phone HOME')
        adb('shell', 'input', 'keyevent', 'KEYCODE_HOME')
        wait_for(lambda: 'display detached ' in log('presents')[journal_mark:], 'phone HOME detach')
        check(not focused(), 'Phone HOME did not leave the host')
        time.sleep(6)  # Longer than the HWC request timeout.
        check(before_pids == {pid for pid, r in processes().items() if r[1] == own_user},
              'Guest processes changed in the background')
        mark, instance = position(), current['instance']
        resume_started = time.monotonic()
        print(adb('shell', 'am', 'start', '-W', '--activity-single-top', '-a', 'android.intent.action.MAIN',
                  '-c', 'android.intent.category.LAUNCHER', '-n', HOST + '/.MainActivity').strip(), flush=True)
        wait_for(lambda: focused() and re.search(
                 r'display attached generation=\d+ frames=\d+ latch=[1-9]\d*',
                 log('presents')[journal_mark:]), 'host display reattach')
        current = wait_for(settled_browser, 'settled browser after phone HOME')
        element(current, 'count')
        current = wait_for(lambda: observed(lambda e: e['page'] == 'first' and e['event'] == 'click' and
                          e['instance'] == instance and e['clicks'] == args.rounds + 1, mark),
                          'same live document after phone HOME')
        check(before_pids == {pid for pid, r in processes().items() if r[1] == own_user} and
              before_prepare == log('runtime-prepare'), 'Host return restarted or prepared the guest')
        screenshot('host-resumed')
        resume = {'seconds': round(current['received'] - resume_started, 3),
                  'same_pids': len(before_pids), 'same_document': True, 'runtime_prepare_unchanged': True}
        print('Phone HOME / resume:', resume, flush=True)
    pids, live = guest_pids(), processes()
    parent = live[live[peers['5']][3]]
    check(parent[-1] == HOST and parent[0].startswith('u:r:untrusted_app:') and
          all(live[pid][:2] == parent[:2] for pid in pids.intersection(live)), 'Unexpected process domain')
    (saved / 'app-domain.txt').write_text(''.join(' '.join(live[p]) + '\n' for p in sorted(pids.intersection(live))))
    check(len(pids) >= 19, 'Missing browser/desktop guest processes')
    # Exit through the host control, keeping the normal runtime data intact.
    check(focused(), 'Host lost focus before exit')
    adb('shell', 'input', 'tap', str(left + width - 130), str(top // 2))
    wait_for(lambda: 'system closed ' in log('presents') and not pids.intersection(processes()), 'guest teardown', 20)
    guest, journal = log('guest'), log('presents')
    check(not re.search(r'FATAL EXCEPTION|FATAL SYSTEM PROCESS|ANR in |Assertion.*failed', guest), 'Guest fatal/ANR')
    check('ok=0' not in journal, 'Codec teardown failed')
    inputs = re.findall(r'^ContainerInput: seq=(\d+) .* accepted=(true|false)$', log('5'), re.M)
    check(inputs and inputs == [(str(i), 'true') for i in range(1, len(inputs) + 1)], 'Input rejected or out of order')
    check(before_state == normal_state(), 'Normal b packages identity changed')
    summary = {'rounds': rounds, 'guest_pids_reaped': len(pids), 'input_events': len(inputs),
               'seconds': round(time.monotonic() - started, 1), 'normal_packages_unchanged': True,
               'persistent': args.persistent, 'host_resume': resume,
               'input_ready_seconds': round(input_ready_at - launch_started, 3),
               'first_page_seconds': round(next(e['received'] for e in events
                    if e['page'] == 'first' and e['event'] == 'pageshow') - launch_started, 3),
               'first_js_click_seconds': round(first_click_seconds, 3),
               'input_startup': [{'phase': phase, 'uptime_ms': int(uptime),
                    'elapsed_ms': int(elapsed), 'delta_ms': int(delta)}
                    for phase, uptime, elapsed, delta in re.findall(
                        r'^ContainerInput: startup phase=(\S+) uptimeMs=(\d+) elapsedMs=(\d+) deltaMs=(\d+)$',
                        log('5'), re.M)],
               'imports': imports, 'runtime_prepare': log('runtime-prepare'),
               'window_peaks': re.findall(r'^window peak=.*$', journal, re.M),
               'closed': re.findall(r'^system closed .*$', journal, re.M)}
    (saved / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2))
    print(json.dumps(summary, ensure_ascii=False, indent=2), flush=True)
    success = True
finally:
    if started_session and not success:
        if all(key in globals() for key in ('left', 'top', 'width', 'height')):
            try:
                if focused():
                    screenshot('failure')
            except (RuntimeError, OSError, subprocess.SubprocessError):
                pass
        adb('shell', 'am', 'force-stop', HOST)
    if started_session:
        for name in ('presents', 'guest', '0', '1', '2', '3', '4', '5', '6', '7', '8', 'viewport', 'runtime-prepare', 'imports'):
            try:
                (saved / (name + '.log')).write_text(log(name))
            except (OSError, subprocess.SubprocessError):
                pass
        # The graceful-exit assertion above has already checked every guest PID.
        # Stop the remaining idle host so a completed check leaves no app process.
        adb('shell', 'am', 'force-stop', HOST)
    if reserved:
        adb('shell', 'am', 'force-stop', HOST)
        check(not any(r[1] == own_user for r in processes().values()), 'Stop host before restoring b')
        private('if test -d files/b-browser-saved; then '
                'if test -d files/b; then test ! -e files/b-test && mv files/b files/b-test; fi; '
                'test ! -e files/b && mv files/b-browser-saved files/b; fi')
        reserved = False
        check(normal_state() == before_state, 'Restored normal packages.xml hash/inode/mtime mismatch')
        private('rmdir files/browser-persistent.lock')
        print('Normal b restored; packages.xml hash/inode/mtime unchanged', flush=True)
    with lock:
        (saved / 'dom-events.json').write_text(json.dumps(events, ensure_ascii=False, indent=2))
    if reverse:
        adb('reverse', '--remove', f'tcp:{args.port}')
    server.shutdown()
    server.server_close()
    thread.join()
    print('Saved:', saved, flush=True)

"""Exercise the host InputConnection and independently verify the guest browser DOM."""
import argparse
import functools
import http.server
import json
from pathlib import Path
import re
import subprocess
import threading
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('serial')
parser.add_argument('--port', type=int, default=18765)
args = parser.parse_args()
HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local' / time.strftime('ime-%Y%m%d-%H%M%S')
OUT.mkdir(parents=True, exist_ok=True)
HOST = 'io.androidcontainer.localsf'
adb = ['adb', '-s', args.serial]
events = []
loaded = threading.Event()
domain_ok = False


class Page(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        if self.path != '/observe':
            self.send_error(404)
            return
        length = int(self.headers.get('Content-Length', '0'))
        if length < 1 or length > 65536:
            self.send_error(413)
            return
        events.append(json.loads(self.rfile.read(length)))
        loaded.set()
        self.send_response(204)
        self.end_headers()

    def log_message(self, *_):
        pass


def private(script):
    import shlex
    return subprocess.check_output(adb + ['shell', 'run-as ' + HOST + ' sh -c ' + shlex.quote(script)],
                                   text=True, errors='replace', timeout=15)


server = http.server.ThreadingHTTPServer(('127.0.0.1', args.port),
    functools.partial(Page, directory=str(HERE / 'browser')))
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
reverse = False
try:
    windows = subprocess.check_output(adb + ['shell', 'dumpsys', 'window'], text=True)
    if any('mCurrentFocus=' in line and HOST + '/' in line for line in windows.splitlines()):
        raise SystemExit('Exit the current container session before starting this isolated check')
    existing = subprocess.check_output(adb + ['reverse', '--list'], text=True)
    if f'tcp:{args.port} ' in existing:
        raise SystemExit('Port already reversed; use a free --port')
    subprocess.run(adb + ['reverse', f'tcp:{args.port}', f'tcp:{args.port}'], check=True)
    reverse = True
    started = time.monotonic()
    subprocess.run(adb + ['shell', 'input', 'keyevent', 'KEYCODE_WAKEUP'], check=True)
    output = []
    ready = threading.Event()
    def collect(pipe):
        for line in pipe:
            output.append(line)
            if 'host=ready' in line:
                ready.set()
    with subprocess.Popen(adb + ['shell', 'am', 'instrument', '-w', HOST + '/.ImeCheck'],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) as process:
        reader = threading.Thread(target=collect, args=(process.stdout,), daemon=True)
        reader.start()
        try:
            if not ready.wait(20):
                raise RuntimeError('Host instrumentation did not become ready: ' + ''.join(output))
            subprocess.run(adb + ['shell', 'am', 'start', '-W', '-n', HOST + '/.MainActivity',
                '--ez', 'system', 'true', '--ez', 'verify', 'true', '--ez', 'hwui', 'true', '--es', 'package',
                'com.github.warren_bank.webmonkey', '--es', 'url',
                f'http://127.0.0.1:{args.port}/ime.html'], check=True, timeout=30)
            deadline = time.monotonic() + 180
            while not loaded.wait(0.25) and process.poll() is None and time.monotonic() < deadline:
                pass
            if loaded.is_set():
                # Wait until the full-page activation button has been composed, then
                # send one host tap. No autofocus or direct guest View calls.
                time.sleep(1)
                viewport = re.fullmatch(r'viewport=(\d+),(\d+),(\d+),(\d+)\s*',
                                        private('cat files/b-test/data/viewport.log'))
                if not viewport:
                    raise RuntimeError('Missing guest viewport')
                x, y, width, height = map(int, viewport.groups())
                windows = subprocess.check_output(adb + ['shell', 'dumpsys', 'window'], text=True)
                if not any('mCurrentFocus=' in line and HOST + '/' in line and 'MainActivity' in line
                           for line in windows.splitlines()):
                    raise RuntimeError('Lost host focus before browser tap')
                subprocess.run(adb + ['shell', 'input', 'tap', str(x + width // 2), str(y + height // 2)],
                               check=True, timeout=10)
                journal_live = private('cat files/b-test/data/presents.log')
                zygote_live = private('cat files/b-test/data/8.log')
                registered = set(re.findall(r'^role=[0-9]+ pid=([0-9]+) ', journal_live, re.M))
                registered.update(re.findall(r'^GuestZygote: child pid=([0-9]+) ', zygote_live, re.M))
                rows = [line.split() for line in subprocess.check_output(adb + ['shell', 'ps', '-AZ'], text=True).splitlines()]
                host = next((r for r in rows if len(r) > 4 and r[-1] == HOST), None)
                own = [r for r in rows if len(r) > 4 and (r[2] in registered or r[-1] == HOST)]
                domain_ok = bool(host and host[0].startswith('u:r:untrusted_app:') and len(registered) >= 18 and
                                 all(r[:2] == host[:2] for r in own) and len(own) >= 14)
                (OUT / 'app-domain.txt').write_text(''.join(' '.join(r) + '\n' for r in own))
            process.wait(timeout=max(1, deadline - time.monotonic()))
        finally:
            if process.poll() is None:
                subprocess.run(adb + ['shell', 'am', 'force-stop', HOST], check=False, timeout=10)
                process.kill()
            reader.join(5)
    output = ''.join(output)
    (OUT / 'instrumentation.txt').write_text(output)
    print(output, flush=True)
    (OUT / 'dom-events.json').write_text(json.dumps(events, ensure_ascii=False, indent=2))
    guest = private('cat files/b-test/data/guest.log')
    inputs = private('cat files/b-test/data/5.log')
    journal = private('cat files/b-test/data/presents.log')
    zygote = private('cat files/b-test/data/8.log')
    for name, value in [('guest.log', guest), ('input.log', inputs), ('presents.log', journal), ('zygote.log', zygote)]:
        (OUT / name).write_text(value)
    screenshot = subprocess.run(adb + ['exec-out', 'run-as', HOST, 'cat', 'files/ime-check.png'],
                                capture_output=True, timeout=15)
    if screenshot.returncode == 0:
        (OUT / 'final.png').write_bytes(screenshot.stdout)
    # Renderer callbacks are the authority for text, composition and target editor.
    assertions = {
        'instrumentation': 'PASS host InputConnection to guest WebView' in output and 'INSTRUMENTATION_CODE: -1' in output,
        'touch': any(e['event'] == 'click' and e['focus'] == 'first' for e in events) and
                 re.findall(r'^ContainerInput: seq=\d+ action=(\d+) .* accepted=(true|false)$', inputs, re.M)
                 == [('1', 'true'), ('2', 'true')],
        'composing': any(e['first'] == 'nihao' and e['composing'] for e in events),
        'Chinese': any(e['first'] == '你好' for e in events),
        'emoji': any(e['first'] == '你好🙂' for e in events),
        'selection': any(e['first'] == '您好' for e in events),
        'focus': any(e['first'] == '中文' and e['second'] == '第二框' and e['focus'] == 'second' for e in events),
        'stale': all('STALE' not in e['first'] + e['second'] for e in events),
        'virtual_keyboard': 'ContainerInput: virtual-only keyboard=/system/usr/keychars/Virtual.kcm ' in inputs,
        'no_fatal': 'FATAL EXCEPTION' not in guest and 'ContainerInput: failed' not in inputs,
        'no_codec_rejection': 'rejected' not in journal,
        'closed': 'system closed ' in journal,
        'app_domain': domain_ok,
    }
    pids = set(re.findall(r'^role=[0-9]+ pid=([0-9]+) ', journal, re.M))
    pids.update(re.findall(r'^GuestZygote: child pid=([0-9]+) ', zygote, re.M))
    processes = subprocess.check_output(adb + ['shell', 'ps', '-A', '-o', 'PID'], text=True).split()
    assertions['reaped'] = len(pids) >= 18 and not pids.intersection(processes)
    summary = {'checks': assertions, 'events': len(events), 'guest_pids': len(pids),
               'duration_seconds': round(time.monotonic() - started, 1)}
    (OUT / 'summary.json').write_text(json.dumps(summary, indent=2))
    print(json.dumps(summary, indent=2), flush=True)
    if not all(assertions.values()):
        raise SystemExit('IME check incomplete; see ' + str(OUT))
finally:
    if reverse:
        subprocess.run(adb + ['reverse', '--remove', f'tcp:{args.port}'], check=False)
    server.shutdown()
    server.server_close()
    thread.join()

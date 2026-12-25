#!/usr/bin/env python3
"""Debian only: trace the real guest entry in a disposable bwrap test environment.

The guest has a private /dev and /data. A temporary file captures guest service
diagnostics. An optional socket receives early Android log datagrams. No Android service or readiness flag is emulated.
"""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import time
import zipfile

WORK = Path.home() / 'twoyi-work'


def sample_tasks(pid, output):
    """Sample threads descended from this diagnostic run."""
    pending = [pid]
    while pending:
        current = pending.pop()
        proc = Path('/proc') / str(current)
        try:
            for task in (proc / 'task').iterdir():
                pending.extend((task / 'children').read_text().split())
            for task in (proc / 'task').iterdir():
                print(time.monotonic(), current, task.name, (task / 'comm').read_text().strip(),
                      (task / 'wchan').read_text().strip(), file=output, flush=True)
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue


def trace(args):
    with zipfile.ZipFile(args.ipa) as ipa:
        launch = json.loads(ipa.read('Payload/Twoyi.app/rom/launch.json'))
    if launch['argv'] != ['/system/bin/init', 'second_stage']:
        raise ValueError('unexpected launch arguments')
    cmd = ['timeout', '-k', '1', str(args.seconds), 'bwrap', '--unshare-all', '--uid', '0', '--gid', '0', '--die-with-parent',
           '--new-session', '--clearenv', '--ro-bind', str(args.shim), '/shim',
           '--ro-bind', str(args.qemu), '/qemu', '--proc', '/proc', '--dev', '/dev', '--dir', '/dev/socket',
           '--tmpfs', '/tmp', '--dir', '/sys', '--dir', '/mnt',
           '--chdir', '/', '--setenv', 'SHIM_MAIN_STACK', '1',
           '--setenv', 'SHIM_NO_TRAP', '1', '--setenv', 'SHIM_REPORT', '/dev/stderr']
    for top in ('system', 'vendor', 'system_ext', 'product', 'apex', 'linkerconfig'):
        src = args.root / top
        if src.is_symlink() and top in ('vendor', 'system_ext', 'product'):
            target = Path('system') / top
            if src.readlink() != target:
                raise ValueError('unexpected partition alias: ' + str(src))
            cmd.extend(['--symlink', str(target), '/' + top])
            continue
        if src.is_symlink() or not src.is_dir():
            raise ValueError('missing guest partition: ' + str(src))
        cmd.extend(['--ro-bind', str(src), '/' + top])
    if args.ids:
        cmd.extend(['--ro-bind', str(args.ids), '/init_ids.so',
                    '--setenv', 'LD_PRELOAD', '/init_ids.so'])
    if args.qemu_zygote:
        # System-server's real DropCapabilitiesBoundingSet() needs this inside
        # the private user namespace; it is not granted on the phone or host.
        cmd.extend(['--cap-add', 'CAP_SETPCAP', '--setenv', 'TWOYI_QEMU_ZYGOTE', '1'])
    if args.cpu:
        cmd.extend(['--setenv', 'QEMU_CPU', args.cpu])
    for name, value in launch['environment'].items():
        cmd.extend(['--setenv', name, value])
    with ExitStack() as stack:
        tmp = stack.enter_context(tempfile.TemporaryDirectory())
        log = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
        capture = args.trace.with_name(args.trace.name + '.d')
        capture.mkdir(mode=0o700)
        data_dir = Path(tmp) / 'data'
        data_dir.mkdir()
        # Keep the guest's own HWC diagnostics with this capture. The path is
        # private to this bwrap run and disappears with the temporary /data.
        hwc_log = data_dir / 'vendor/twoyi-hwc/hwc.log'
        hwc_log.parent.mkdir(parents=True)
        hwc_log.touch()
        # QEMU's /proc/self/exe names the shim. The image's ld.config.txt
        # assigns /data to [system], while /shim selects the fallback lookup.
        cmd.extend(['--bind', str(data_dir), '/data', '--bind', str(capture), '/capture',
                    '--ro-bind', str(args.shim), '/data/diagnostic-shim',
                    '--ro-bind', str(args.shim), '/data/local/tests/vendor/diagnostic-shim'])
        if args.qemu_zygote:
            cmd.extend(['--ro-bind', str(args.qemu_zygote),
                        '/data/qemu-zygote.so'])
        if args.display_caps:
            props = dict(row.split('=', 1) for row in (args.root / 'system/build.prop').read_text().splitlines()
                         if row.startswith('ro.twoyi.display.') and '=' in row)
            width, height = (int(props['ro.twoyi.display.' + key]) for key in ('width', 'height'))
            if not (0 < width <= 8192 and 0 < height <= 8192):
                raise ValueError('unexpected display dimensions')
            descriptor = Path(tmp) / 'display'
            descriptor.write_bytes(struct.pack('<IIIIQQ', 1, 1, width, height, width * height * 4, 0))
            cmd.extend(['--bind', str(descriptor), '/dev/twoyi-display',
                        '--ro-bind', str(args.display_caps), '/odm/lib64/display-caps.so',
                        '--setenv', 'TWOYI_QEMU_DISPLAY', '1'])
        buffer_store = None
        if args.gralloc_capture:
            from qemu_gralloc import gralloc_capture
            buffer_store = stack.enter_context(gralloc_capture(cmd, tmp, capture))
        if args.gfx_capture:
            from qemu_gfxstream import gfx_capture
            stack.enter_context(gfx_capture(cmd, tmp, capture, buffer_store))
        path = tmp + '/logdw'
        log.bind(path)
        log.settimeout(0.1)
        if args.capture_logdw:
            cmd.extend(['--ro-bind', path, '/dev/socket/logdw'])
        done = threading.Event()

        def collect_logdw():
            with (capture / 'logdw').open('x') as out:
                while True:
                    try:
                        data = log.recv(8192)
                    except socket.timeout:
                        if done.is_set():
                            break
                        continue
                    # logger_header_t, priority, NUL-separated tag and message
                    message = data[12:].rstrip(b'\0').replace(b'\0', b' ')
                    print(message.decode(errors='replace'), file=out, flush=True)

        reader = threading.Thread(target=collect_logdw, daemon=True)
        debug = Path(tmp) / 'kmsg_debug'
        debug.touch()
        cmd.extend(['--bind', str(debug), '/dev/kmsg_debug'])
        if args.vbinder_probe:
            launcher, probe = args.vbinder_probe
            cmd.extend(['--ro-bind', str(launcher), '/vbinder-launch',
                        '--ro-bind', str(probe), '/data/vbinder-probe', '/vbinder-launch'])
        cmd.extend(['/qemu', '-strace',
                    '/shim', '--root', '/', *launch['argv']])
        with args.trace.open('xb') as output:
            if args.capture_logdw:
                reader.start()
            try:
                with subprocess.Popen(cmd, stdout=output, stderr=subprocess.STDOUT) as result:
                    with (capture / 'tasks').open('x') as tasks:
                        while result.poll() is None:
                            sample_tasks(result.pid, tasks)
                            time.sleep(0.5)
            finally:
                if args.capture_logdw:
                    done.set()
                    reader.join()
        with (capture / 'kmsg_debug').open('xb') as saved:
            saved.write(debug.read_bytes())
        with (capture / 'hwc.log').open('xb') as saved:
            saved.write(hwc_log.read_bytes())
        exports = data_dir / 'system/environ/classpath'
        if exports.resolve() == exports and exports.is_file():
            with (capture / 'classpath').open('xb') as saved:
                saved.write(exports.read_bytes())
            for line in exports.read_text().splitlines():
                op, name, jars = line.split()
                print(op, name, len(jars.split(':')), 'entries')
        print('runner exit', result.returncode, 'trace', args.trace)
    return result.returncode


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('shim', type=Path)
    parser.add_argument('trace', type=Path)
    parser.add_argument('--cpu', help='QEMU CPU model for init and its services')
    parser.add_argument('--seconds', type=int, default=15, choices=range(1, 61), metavar='1..60')
    parser.add_argument('--capture-logdw', action='store_true', help='early failure only, occupies logd socket')
    parser.add_argument('--ids', type=Path, help='optional pre-service guest identity diagnostic')
    parser.add_argument('--qemu-zygote', type=Path,
                        help='QEMU Zygote diagnostic with guest IDs and private namespace CAP_SETPCAP')
    parser.add_argument('--display-caps', type=Path,
                        help='composer-only diagnostic for HWC capability queries, no presentation')
    parser.add_argument('--vbinder-probe', type=Path, nargs=2, metavar=('LAUNCHER', 'PROBE'),
                        help='start guest Binder server and client alongside init in the private namespace')
    parser.add_argument('--gfx-capture', action='store_true',
                        help='trace gfxstream 1.6 using host Vulkan, including shared memory diagnostics')
    parser.add_argument('--gralloc-capture', action='store_true',
                        help='serve sealed RGBA/RGBX memfds for guest gralloc diagnostics')
    parser.add_argument('--ipa', type=Path, default=WORK / 'dl/twoyi_1.5.1.ipa')
    parser.add_argument('--qemu', type=Path, default=WORK / 'tools/qemu-user-10.0.13/qemu-aarch64')
    args = parser.parse_args()
    if args.display_caps and not args.ids:
        parser.error('--display-caps requires --ids')
    if args.qemu_zygote and not args.ids:
        parser.error('--qemu-zygote requires --ids')
    raise SystemExit(trace(args))

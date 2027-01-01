#!/usr/bin/env python3
"""Run the public broker with two separate Binder UAPI consumers."""
import os
import argparse
import errno
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--sanitize', action='store_true')
parser.add_argument('--hidl', action='store_true')
args = parser.parse_args()
OUT = HERE.parent / ('out/binder/host-asan' if args.sanitize else 'out/binder/host')
subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                '-I' + str(HERE), '-I' + str(HERE.parent / 'out/binder/generated'),
                str(HERE / 'guest_copy_test.c'), '-o', str(OUT / 'guest-copy-test')] +
               (['-fsanitize=address,undefined', '-fno-sanitize-recover=all'] if args.sanitize else []), check=True)
subprocess.run([str(OUT / 'guest-copy-test')], check=True)
subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-pthread',
                '-I' + str(HERE), '-I' + str(HERE.parent / 'out/binder/generated'),
                str(HERE / 'fda_lifetime_test.c'), '-o', str(OUT / 'fda-lifetime-test')] +
               (['-fsanitize=address,undefined', '-fno-sanitize-recover=all'] if args.sanitize else []), check=True)
subprocess.run([str(OUT / 'fda-lifetime-test')], check=True)
subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-include', 'stddef.h',
                str(HERE / 'transport_test.c'), '-L' + str(OUT), '-lcontainer_binder',
                '-Wl,-rpath,' + str(OUT), '-o', str(OUT / 'transport-test')] +
               (['-fsanitize=address,undefined', '-fno-sanitize=alignment', '-fno-sanitize-recover=all']
                if args.sanitize else []), check=True)
for copy_error, no_poll in ((0, False), (errno.ENOSYS, False), (errno.EPERM, False), (0, True)):
    with tempfile.TemporaryDirectory(prefix='acbinder-') as directory:
        env = dict(os.environ, AC_BINDER_NATIVE='1', AC_BINDER_DIR=directory)
        env['AC_BINDER_TEST_DEVICE'] = '/dev/hwbinder' if args.hidl else '/dev/vbinder'
        env.pop('AC_BINDER_TEST_COPY_ERRNO', None)
        env.pop('AC_BINDER_TEST_NO_PPOLL', None)
        if no_poll:
            env['AC_BINDER_TEST_NO_PPOLL'] = '1'
        if copy_error:
            env['AC_BINDER_TEST_COPY_ERRNO'] = str(copy_error)
        peers = []
        try:
            for role in ('broker', 'server'):
                process = subprocess.Popen([str(OUT / 'transport-test'), role], env=env,
                                           stdout=subprocess.PIPE, text=True)
                peers.append(process)
                if process.stdout.readline().strip() != 'READY':
                    raise RuntimeError(role + ' did not become ready')
            subprocess.run([str(OUT / 'transport-test'), 'client'], env=env, check=True, timeout=25)
            if peers[1].wait(timeout=5) != 0:
                raise RuntimeError('server failed')
        finally:
            for process in reversed(peers):
                if process.poll() is None:
                    process.terminate()
                process.wait(timeout=5)

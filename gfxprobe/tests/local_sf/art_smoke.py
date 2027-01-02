"""Computer-only ART smoke; no adb, network, display or Binder service.

Run baseline/candidate ZIPs under QEMU user mode in disposable namespaces.
This checks image acceptance and runtime behavior, not Android app-domain
seccomp/SELinux compatibility or phone boot time. Java heap is at most 384 MiB.
"""
import argparse
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import threading
import time
import zipfile

import boot33
import runtime33

APP = Path(__file__).resolve().parents[2]
SOURCE = Path(__file__).with_suffix('')


def build(root, work):
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/android-sdk'))
    ndk = Path(os.environ.get('ANDROID_NDK_HOME', str(sdk / 'ndk/28.2.13676358')))
    classes = work / 'classes'
    classes.mkdir()
    subprocess.run(['javac', '-J-Xmx384m', '--release', '11', '-d', classes,
                    SOURCE / 'ArtSmoke.java'], check=True)
    subprocess.run([sdk / 'build-tools/35.0.1/d8', '--min-api', '30', '--lib',
                    sdk / 'platforms/android-35/android.jar', '--output', root / 'data/art-smoke.jar',
                    *sorted(classes.rglob('*.class'))], check=True,
                   env=dict(os.environ, JAVA_TOOL_OPTIONS='-Xmx384m'))
    inc = runtime33.CACHE / 'vndk33/arm64/include'
    flags = ['-std=c++17', '-fno-exceptions', '-fno-rtti', '-D__ndk1=__1',
             '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()', '-nostdlib++',
             '-O2', '-Wall', '-Wextra', '-Werror']
    for path in (runtime33.CACHE / 'native13', inc / 'system/core/libutils/include',
                 inc / 'system/core/libcutils/include', inc / 'system/logging/liblog/include_vndk',
                 inc / 'system/core/libsystem/include'):
        if not path.is_dir():
            raise RuntimeError('Missing existing native build headers: ' + str(path))
        flags += ['-isystem', str(path)]
    compiler = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++'
    subprocess.run([compiler, *flags, SOURCE / 'runtime.cpp', '-L' + str(root / 'system/lib64'),
                    '-landroid_runtime', '-lutils', '-lc++', '-o', root / 'data/art-smoke'], check=True)


def command(root, logpath, zygote, execution_mode):
    args = ['bwrap', '--unshare-all', '--uid', '0', '--gid', '0', '--die-with-parent',
            '--new-session', '--clearenv', '--ro-bind', '/usr/bin/qemu-aarch64-static', '/qemu',
            '--proc', '/proc', '--dev', '/dev', '--tmpfs', '/tmp', '--dir', '/sys',
            '--bind', str(root / 'data'), '/data', '--chdir', '/',
            '--ro-bind', str(logpath), '/dev/socket/logdw',
            '--ro-bind', str(root / 'dev/__properties__'), '/dev/__properties__']
    for name in ('apex', 'system', 'vendor', 'linkerconfig', 'system_ext', 'product'):
        if (root / name).is_dir():
            args += ['--ro-bind', str(root / name), '/' + name]
    env = {
        'ANDROID_ROOT': '/system', 'ANDROID_DATA': '/data',
        'ANDROID_RUNTIME_ROOT': '/apex/com.android.runtime',
        'ANDROID_I18N_ROOT': '/apex/com.android.i18n', 'ANDROID_ART_ROOT': '/apex/com.android.art',
        'ANDROID_TZDATA_ROOT': '/apex/com.android.tzdata', 'ANDROID_SYSTEM_EXT_ROOT': '/system_ext',
        'ANDROID_CONSCRYPT_ROOT': '/apex/com.android.conscrypt',
        'ART_APEX_DATA': '/data/misc/apexdata/com.android.art', 'TZ': 'UTC', 'TMPDIR': '/data',
        'CLASSPATH': '/data/art-smoke.jar',
        'BOOTCLASSPATH': (root / 'data/bootclasspath').read_text().removeprefix('BOOTCLASSPATH='),
    }
    for key, value in env.items():
        args += ['--setenv', key, value]
    options = ['-Xusejit:false', '-Xuseprofiledjit:false', '-Xnoimage-dex2oat',
               '-Xms8m', '-Xmx128m']
    if execution_mode == 'interpreter':
        options.insert(0, '-Xint')
    if zygote:
        options.insert(0, '-Xzygote')
    return args + ['--', '/qemu', '-cpu', 'cortex-a76', '/data/art-smoke', *options]


def run(root, work, out, label, expected, zygote, execution_mode):
    result = root / 'data/art-smoke-result'
    result.unlink(missing_ok=True)
    logpath = work / 'logdw'
    logpath.unlink(missing_ok=True)
    captured = []
    stop = threading.Event()
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as log:
        log.bind(str(logpath))
        log.settimeout(.1)
        def read_logs():
            while not stop.is_set():
                try:
                    captured.append(log.recv(65536)[12:].replace(b'\0', b' '))
                except socket.timeout:
                    continue
        listener = threading.Thread(target=read_logs)
        listener.start()
        started = time.monotonic()
        try:
            proc = subprocess.run(command(root, logpath, zygote, execution_mode), stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=45)
        finally:
            stop.set()
            listener.join()
        elapsed = round((time.monotonic() - started) * 1000)
    text = (proc.stdout + b'\n'.join(captured)).decode(errors='replace')
    (out / (label + '.log')).write_text(text)
    report = result.read_text() if result.is_file() else ''
    if proc.returncode or not re.fullmatch(
            rf'ART_SMOKE images={expected} checksum=4073444695816706738 workMs=\d+', report):
        raise RuntimeError(f'{label}: ART main did not pass; see {out / (label + ".log")}')
    if expected and ('Could not create image space' in text or
                     "Using dalvik.vm.boot-image: '-Ximage:/system/framework/boot.art'" not in text):
        raise RuntimeError(label + ': configured boot image was not accepted')
    generated = [str(path.relative_to(root)) for path in (root / 'data').rglob('*')
                 if path.suffix in ('.art', '.oat', '.vdex') and path.is_file()]
    if generated:
        raise RuntimeError(label + ': unexpected on-start ART outputs: ' + str(generated))
    print(f'{label}: {report} qemuWallMs={elapsed}', flush=True)
    return {'label': label, 'report': report, 'qemu_wall_ms': elapsed,
            'execution_mode': execution_mode, 'jit': False, 'generated_art_files': generated}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archives', type=Path, nargs='+')
    parser.add_argument('--output', type=Path, default=APP / 'out/art-startup/smoke')
    parser.add_argument('--execution-mode', choices=('interpreter', 'precompiled'),
                        default='precompiled', help='JIT stays off; interpreter forces legacy -Xint')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    reports = []
    for index, archive in enumerate(args.archives):
        archive_sha = runtime33.digest(archive)
        with tempfile.TemporaryDirectory(prefix='art-smoke-', dir=args.output) as temp:
            work = Path(temp).resolve()
            root = work / 'root'
            with zipfile.ZipFile(archive) as z:
                # Inputs are pack.py outputs; never accept entries outside our
                # disposable root, even if a malformed archive is supplied.
                for entry in z.infolist():
                    if not (root / entry.filename).resolve().is_relative_to(root):
                        raise RuntimeError('Archive path outside smoke root: ' + entry.filename)
                z.extractall(root)
                expected = 5 if boot33.MANIFEST in z.namelist() else 0
            (root / 'dev/__properties__').chmod(0o444)
            for path in ('dalvik-cache/arm64', 'misc/apexdata/com.android.art/dalvik-cache/arm64'):
                (root / 'data' / path).mkdir(parents=True, exist_ok=True)
            build(root, work)
            for zygote in (False, True):
                label = f'{index}-' + ('core' if expected else 'imageless') + ('-zygote' if zygote else '-vm')
                row = run(root, work, args.output, label, expected, zygote, args.execution_mode)
                row.update(archive=str(archive.resolve()), archive_sha256=archive_sha)
                reports.append(row)
    (args.output / 'results.json').write_text(json.dumps({
        'environment': 'computer QEMU user mode, cortex-a76, isolated namespace',
        'phone_validation': False, 'results': reports,
    }, indent=2) + '\n')


if __name__ == '__main__':
    main()

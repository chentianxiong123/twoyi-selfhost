"""Local Linux x86_64 diagnostic only: run the system slice to its core or window checkpoint."""
import argparse
import ctypes
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import time
import zipfile

OUT = Path(__file__).resolve().parents[2] / 'out'
LOG = OUT / 'system-cpu.log'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--window', action='store_true', help='also require WMS initialization and a display-size transaction')
parser.add_argument('--archive', type=Path, default=OUT / 'local-system.zip',
                    help='system ZIP to execute (default: out/local-system.zip)')


def command(root, fd, af, hf, gf, hwfd):
    # dash closes the four legacy channels with single-digit redirections.
    # The new registry channel can be higher; its unused inherited copies live
    # only inside this disposable diagnostic namespace and are torn down with it.
    if max(fd, af, hf, gf) > 9:
        raise SystemExit('Run without extra inherited file descriptors')
    args = ['bwrap', '--unshare-all', '--uid', '0', '--gid', '0', '--die-with-parent', '--new-session',
            '--clearenv', '--ro-bind', '/usr/bin/qemu-aarch64-static', '/qemu', '--proc', '/proc', '--dev', '/dev',
            '--ro-bind', root/'prop', '/dev/socket/property_service', '--ro-bind', root/'log', '/dev/socket/logdw',
            '--ro-bind', root/'dev/__properties__', '/dev/__properties__', '--dir', '/dev/container-binder',
            '--tmpfs', '/tmp', '--dir', '/sys', '--bind', root/'data', '/data', '--chdir', '/']
    for path in ['/bin/dash', '/lib/x86_64-linux-gnu/libc.so.6', '/lib64/ld-linux-x86-64.so.2']:
        args += ['--ro-bind', path, path]
    for name in ['apex', 'system', 'vendor', 'linkerconfig', 'system_ext', 'product']:
        if (root/name).is_dir():
            args += ['--ro-bind', root/name, '/' + name]
    env = ['ANDROID_ROOT=/system', 'ANDROID_DATA=/data', 'ANDROID_RUNTIME_ROOT=/apex/com.android.runtime',
           'ANDROID_I18N_ROOT=/apex/com.android.i18n', 'ANDROID_ART_ROOT=/apex/com.android.art',
           'ANDROID_TZDATA_ROOT=/apex/com.android.tzdata', 'ANDROID_SYSTEM_EXT_ROOT=/system_ext',
           'ANDROID_CONSCRYPT_ROOT=/apex/com.android.conscrypt', 'ART_APEX_DATA=/data/misc/apexdata/com.android.art',
           'ANDROID_STORAGE=/storage', 'EXTERNAL_STORAGE=/sdcard', 'TZ=UTC', 'TMPDIR=/data',
           'AC_BINDER_NATIVE=1']
    env += [(root/'data'/f).read_text() for f in ['bootclasspath', 'serverclasspath', 'standalone']]
    env.append('CLASSPATH=/data/bootstrap.jar:' + env[-2].removeprefix('SYSTEMSERVERCLASSPATH='))
    for item in env:
        args += ['--setenv', *item.split('=', 1)]
    # Keep the PID handshake in the same namespace as the guest registry.
    return args + ['--', '/bin/dash', '-ec', f'''
AC_REGISTRY_FD={fd} /qemu -cpu cortex-a76 /system/bin/servicemanager {af}>&- {hf}>&- {gf}>&- >&2 &
exec {fd}>&-
AC_HWREGISTRY_FD={hwfd} /qemu -cpu cortex-a76 /system/bin/container-hwregistry {af}>&- {hf}>&- {gf}>&- >&2 &
read ready
AC_ALLOCATOR_FD={af} /qemu -cpu cortex-a76 /vendor/bin/hw/android.hardware.graphics.allocator@2.0-service {hf}>&- {gf}>&- >&2 &
alloc=$!
exec {af}>&-
AC_COMPOSER_FD={hf} /qemu -cpu cortex-a76 /vendor/bin/hw/android.hardware.graphics.composer@2.1-service {gf}>&- >&2 &
composer=$!
exec {hf}>&-
/qemu -cpu cortex-a76 /vendor/bin/hw/android.hardware.configstore@1.1-service {gf}>&- >&2 &
configstore=$!
AC_RENDER_FD={gf} /qemu -cpu cortex-a76 /system/bin/surfaceflinger >&2 &
sf=$!
exec {gf}>&-
/qemu -cpu cortex-a76 /system/bin/servicemanager --observe >&2 &
/qemu -cpu cortex-a76 /system/bin/app_process64 -Xusejit:false -Xuseprofiledjit:false -Xnoimage-dex2oat -Xms8m -Xmx256m /system/bin io.androidcontainer.server.Bootstrap >&2 &
pid=$!
echo "$sf $pid $alloc $composer $configstore"
wait "$pid"
''']


def run(root, window=False, archive_path=OUT / 'local-system.zip'):
    with zipfile.ZipFile(archive_path) as archive:
        archive.extractall(root)
    for path in ['system/users/0', 'system/heapdump', 'system_ce/0', 'system_de/0', 'misc/appcompat', 'misc/user/0',
                 'misc/profiles/cur/0', 'misc/profiles/ref', 'misc_ce/0', 'misc_de/0', 'user/0', 'user_de/0', 'app',
                 'local/tmp', 'vendor', 'property', 'anr', 'dalvik-cache/arm64', 'misc/apexdata/com.android.art/dalvik-cache/arm64']:
        (root/'data'/path).mkdir(exist_ok=True, parents=True)
    for folder in ['system/bin', 'vendor/bin/hw']:
        for f in (root/folder).iterdir():
            f.chmod(0o755)
    (root/'vendor/lib64/hw/gralloc.default.so').write_bytes((OUT/'gralloc.offline.so').read_bytes())
    lib = ctypes.CDLL(str(OUT/'properties.so'))
    lib.guest_properties_open.restype = ctypes.c_void_p
    directory = os.open(root, os.O_DIRECTORY)
    base = ctypes.c_void_p(lib.guest_properties_open(directory))
    os.close(directory)
    if not base.value:
        raise SystemExit('Cannot map guest properties')
    channels = [socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET) for _ in range(5)]
    registry, allocator, composer, render, hwregistry = [host for guest, host in channels]
    fds = [guest.fileno() for guest, host in channels]
    mask = ctypes.c_uint(0)
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as prop, socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as log, LOG.open('wb', buffering=0) as output:
        prop.bind(str(root/'prop'))
        prop.listen(32)
        log.bind(str(root/'log'))
        children = []
        try:
            proc = subprocess.Popen(command(root, *fds), pass_fds=fds, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=output)
            children.append(proc)
            for guest, host in channels:
                guest.close()
            env = dict(os.environ, EGL_PLATFORM='surfaceless', LIBGL_ALWAYS_SOFTWARE='1', GALLIUM_DRIVER='llvmpipe', LP_NUM_THREADS='2')
            children.append(subprocess.Popen([OUT/'render-host', str(render.fileno())], pass_fds=[render.fileno()], env=env, stderr=output))
            children.append(subprocess.Popen([OUT/'hidl-peer', str(allocator.fileno()), str(composer.fileno()), '--system', '0', '-1', '-1'],
                                             pass_fds=[allocator.fileno(), composer.fileno()], stderr=output))
            for endpoint in (render, allocator, composer):
                endpoint.close()
            readers = [log, prop, proc.stdout]
            started = False
            deadline = time.monotonic() + 60
            check_at = 0
            while time.monotonic() < deadline and all(child.poll() is None for child in children):
                ready = select.select(readers, [], [], .2)[0]
                if log in ready:
                    data = log.recv(8192)
                    if len(data) > 12 and data[0] not in (2, 5, 6):
                        output.write(data[12:].replace(b'\0', b' ') + b'\n')
                if prop in ready:
                    conn, _ = prop.accept()
                    with conn:
                        conn.setsockopt(socket.SOL_SOCKET, socket.SO_RCVTIMEO, struct.pack('ll', 1, 0))
                        lib.guest_property_request(base, conn.fileno(), ctypes.byref(mask))
                    if not started and mask.value == 3:
                        proc.stdin.write(b'ready\n')
                        proc.stdin.flush()
                        started = True
                if proc.stdout in ready:
                    line = proc.stdout.readline()
                    if not line:
                        break
                    sf, pid, alloc, composer_pid, configstore = map(int, line.split())
                    registry.send(struct.pack('iii', sf, pid, pid))
                    hwregistry.send(struct.pack('iiii', alloc, composer_pid, configstore, pid))
                    readers.remove(proc.stdout)
                if time.monotonic() >= check_at:
                    check_at = time.monotonic() + .5
                    text = LOG.read_bytes()
                    required = [b'query display default=0 ', b'query package android uid=1000\n',
                                b'remote activity android.app.IActivityManager ping=ok',
                                b'startBootstrapServices took', b'startCoreServices took',
                                b'query battery capacity=100\n', b'SystemServerTiming startOtherServices ']
                    if window:
                        required += [b'query window default=0 size=480x800\n',
                                     b'WindowManagerServiceOnInitReady took',
                                     b'EmptySensors: getSensorsList count=0',
                                     b'Bootstrap: standalone service loaders=6']
                    if b'FATAL EXCEPTION' in text or b'requires unavailable shared library' in text:
                        break
                    if all(key in text for key in required):
                        print('QEMU:', 'window' if window else 'core', 'services checkpoint reached;', LOG)
                        return
            raise SystemExit(f'Bootstrap checkpoint incomplete; inspect {LOG}')
        finally:
            for child in children:
                child.kill()
                child.wait()


if __name__ == '__main__':
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='boot13-') as tmp:
        run(Path(tmp), args.window, args.archive)

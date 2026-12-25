#!/usr/bin/env python3
"""Run Android 13's real allocator, mapper and composer in a disposable CPU-only namespace."""
import argparse
import os
from pathlib import Path
import resource
import socket
import struct
import subprocess
import tempfile
import time

OUT = Path(__file__).resolve().parents[1] / 'out'


def property_area(values):
    """Bionic single-file property area. Init is deliberately absent from this slice."""
    data = bytearray(128 * 1024)
    struct.pack_into('<IIII', data, 0, 20, 0, 0x504f5250, 0xfc6ed0ab)
    used = 20  # empty root node
    nodes = {}
    for key, value in values.items():
        link = 16  # root's children
        for name in key.split(b'.'):
            while link in nodes:
                other, offset = nodes[link]
                if name == other:
                    break
                link = offset + (8 if (len(name), name) < (len(other), other) else 12)
            else:
                offset = used
                nodes[link] = (name, offset)
                struct.pack_into('<I', data, 128 + link, offset)
                struct.pack_into('<I', data, 128 + offset, len(name))
                data[148 + offset:148 + offset + len(name)] = name
                used += (20 + len(name) + 4) & ~3
            link = offset + 16
        struct.pack_into('<I', data, 128 + offset + 4, used)
        struct.pack_into('<I92s', data, 128 + used, len(value) << 24, value)
        data[224 + used:224 + used + len(key)] = key
        used += (96 + len(key) + 4) & ~3
    struct.pack_into('<I', data, 0, used)
    return data


def run(root, qemu, tmp, mode):
    prop = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    prop.bind(str(tmp / 'property_service'))
    prop.listen()
    props = tmp / 'properties'
    values = {b'ro.vndk.version': b'33', b'sys.use_memfd': b'true'}
    publisher = props.open("w+b", buffering=0)
    publisher.write(property_area(values))
    props.chmod(0o444)  # bionic checks permissions on the legacy property file
    allocator, alloc_fd = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    composer, hwc_fd = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    cmd = ['bwrap', '--unshare-all', '--uid', '0', '--gid', '0', '--die-with-parent',
           '--new-session', '--clearenv', '--ro-bind', qemu, '/qemu', '--proc', '/proc',
           '--dev', '/dev', '--ro-bind', tmp / 'property_service', '/dev/socket/property_service',
           '--ro-bind', props, '/dev/__properties__', '--dir', '/dev/hwbinder', '--dir', '/dev/vbinder',
           '--tmpfs', '/data', '--ro-bind', OUT / 'hidl-client', '/data/hidl-client',
           '--tmpfs', '/tmp', '--dir', '/sys', '--chdir', '/']
    for part in ('system', 'vendor', 'product', 'system_ext', 'apex', 'linkerconfig'):
        src = (root / part).resolve(strict=True)
        if not src.is_relative_to(root):
            raise ValueError(f'partition outside guest: {src}')
        cmd += ['--ro-bind', src, '/' + part]
    # Hide all vendor hw modules except the two Android adapters and our own HALs.
    hw = '/vendor/lib64/hw/'
    cmd += ['--tmpfs', hw]
    for lib in ('android.hardware.graphics.allocator@2.0-impl.so',
                'android.hardware.graphics.mapper@2.0-impl-2.1.so'):
        cmd += ['--ro-bind', root / 'system/vendor/lib64/hw' / lib, hw + lib]
    cmd += ['--ro-bind', OUT / 'gralloc.offline.so', hw + 'gralloc.default.so',
            '--ro-bind', OUT / 'hwcomposer.container.so', hw + 'hwcomposer.default.so',
            '--ro-bind', '/bin/dash', '/dash']
    for path in ('/lib/x86_64-linux-gnu/libc.so.6', '/lib64/ld-linux-x86-64.so.2'):
        cmd += ['--ro-bind', path, path]
    # dash only accepts single-digit redirect descriptors. Do not pass the
    # host channels to the managers, painter, or client, even accidentally.
    alloc, hwc = alloc_fd.fileno(), hwc_fd.fileno()
    if max(alloc, hwc) > 9:
        raise RuntimeError('launch this test without extra inherited file descriptors')
    close_channels = f'{alloc}>&- {hwc}>&-'
    # Wait for both manager property writes before launching the HALs. getService
    # in the client then blocks for registration, without a fixed startup delay.
    cmd += ['--', '/dash', '-ec', f'''
        /qemu /system/bin/servicemanager /dev/vbinder {close_channels} &
        /qemu /system/bin/hwservicemanager {close_channels} &
        read ready
        AC_ALLOCATOR_FD={alloc} /qemu /vendor/bin/hw/android.hardware.graphics.allocator@2.0-service {hwc}>&- &
        AC_COMPOSER_FD={hwc} /qemu /vendor/bin/hw/android.hardware.graphics.composer@2.1-service {alloc}>&- &
        exec {close_channels}
        {"/qemu /data/hidl-client --painter &" if mode == "--remote" else ""}
        exec /qemu /data/hidl-client {mode}
    ''']
    with subprocess.Popen(cmd, pass_fds=(alloc, hwc), stdin=subprocess.PIPE) as guest:
        alloc_fd.close()
        hwc_fd.close()
        try:
            deadline = time.monotonic() + 8
            waiting = {b'servicemanager.ready', b'hwservicemanager.ready'}
            while waiting:
                prop.settimeout(max(0.01, deadline - time.monotonic()))
                with prop.accept()[0] as conn:
                    conn.settimeout(1)
                    message = conn.recv(128, socket.MSG_WAITALL)
                    op, key, value = struct.unpack('<I32s92s', message)
                    key = key.rstrip(b'\0')
                    if op == 1 and key in waiting and value.rstrip(b'\0') == b'true':
                        waiting.remove(key)
                        values[key] = b'true'
            publisher.seek(0)
            publisher.write(property_area(values))
            with subprocess.Popen([OUT / 'hidl-peer', str(allocator.fileno()), str(composer.fileno()),
                                   mode],
                                  pass_fds=(allocator.fileno(), composer.fileno())) as peer:
                allocator.close()
                composer.close()
                try:
                    guest.stdin.write(b'ready\n')
                    guest.stdin.close()
                    status = guest.wait(timeout=25)
                    if status or peer.wait(timeout=2):
                        raise SystemExit(f'HIDL failure: guest={status} peer={peer.poll()}')
                finally:
                    if peer.poll() is None:
                        peer.kill()
        finally:
            if guest.poll() is None:
                guest.kill()
            prop.close()
            publisher.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--window', dest='mode', action='store_const', const='--window', default='',
                      help='produce frames through Android BufferQueue')
    mode.add_argument('--remote', dest='mode', action='store_const', const='--remote',
                      help='hand the BufferQueue producer to a separate Android process')
    parser.add_argument('--qemu', type=Path, default=Path('/usr/bin/qemu-aarch64'))
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory() as work:
        run(args.root.resolve(strict=True), args.qemu, Path(work), args.mode)

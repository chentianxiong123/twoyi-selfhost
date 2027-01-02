#!/usr/bin/env python3
"""Run Android 13's real allocator, mapper and composer in a disposable CPU-only namespace."""
import argparse
import os
from pathlib import Path
import resource
import socket
import struct
import sys
import subprocess
import tempfile
import time
import threading

OUT = Path(__file__).resolve().parents[1] / 'out'


def property_area(values):
    """Bionic single-file property area. Init is deliberately absent from this slice."""
    data = bytearray(128 * 1024)
    used = 20 + 92  # root node followed by the dirty value backup for Bionic readers
    struct.pack_into('<IIII', data, 0, used, 0, 0x504f5250, 0xfc6ed0ab)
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


def run(root, qemu, tmp, mode, vulkan=None, render=False, phone=None, frames=1,
        direct=False, public_hals=False):
    sf = mode == "--surfaceflinger"
    prop = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    prop.bind(str(tmp / 'property_service'))
    prop.listen()
    props = tmp / 'properties'
    values = {b'ro.vndk.version': b'33', b'sys.use_memfd': b'true'}
    if sf:
        values.update({b'ro.hardware.egl': b'container' if render else b'angle', b'ro.opengles.version': b'196609',
                       b'ro.sf.lcd_density': b'200', b'debug.renderengine.backend': b'gles',
                       b'ro.hardware.vulkan': b'container' if render or vulkan else b'twoyi'})
    if phone or frames > 1:
        # Avoid thousands of serialized ADB round trips for unused shader variants.
        values[b'service.sf.prime_shader_cache'] = b'0'
    publisher = props.open("w+b", buffering=0)
    publisher.write(property_area(values))
    props.chmod(0o444)  # bionic checks permissions on the legacy property file
    allocator, alloc_fd = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    composer, hwc_fd = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    cmd = ['bwrap', '--unshare-all', '--uid', '0', '--gid', '0', '--die-with-parent',
           '--new-session', '--clearenv', '--ro-bind', qemu, '/qemu', '--proc', '/proc',
           '--dev', '/dev', '--ro-bind', tmp / 'property_service', '/dev/socket/property_service',
           '--ro-bind', props, '/dev/__properties__', '--dir', '/dev/hwbinder', '--dir', '/dev/vbinder',
           '--tmpfs', '/data', '--tmpfs', '/tmp', '--dir', '/sys', '--chdir', '/']
    step_fd = -1
    if frames > 1:
        os.mkfifo(tmp / 'next')
        cmd += ['--ro-bind', tmp / 'next', '/data/next']
    if not sf:
        cmd += ['--ro-bind', OUT / 'hidl-client', '/data/hidl-client']
    for part in ('system', 'vendor', 'product', 'system_ext', 'apex', 'linkerconfig'):
        src = (root / part).resolve(strict=True)
        if not src.is_relative_to(root):
            raise ValueError(f'partition outside guest: {src}')
        cmd += ['--ro-bind', src, '/' + part]
    if public_hals:
        public = OUT / 'public-hals'
        for name in ('android.hardware.graphics.allocator@2.0-service',
                     'android.hardware.graphics.composer@2.1-service'):
            cmd += ['--ro-bind', public / name, '/vendor/bin/hw/' + name]
    # Always hide the vendor gralloc and hwcomposer.
    hw = '/vendor/lib64/hw/'
    cmd += ['--tmpfs', hw]
    for lib in ('android.hardware.graphics.allocator@2.0-impl.so',
                'android.hardware.graphics.mapper@2.0-impl-2.1.so'):
        cmd += ['--ro-bind', root / 'system/vendor/lib64/hw' / lib, hw + lib]
    if public_hals:
        for name in ('android.hardware.graphics.allocator@2.0-impl.so',
                     'android.hardware.graphics.mapper@2.0-impl-2.1.so'):
            cmd += ['--ro-bind', OUT / 'public-hals' / name, hw + name]
    if render:
        cmd += ['--ro-bind', OUT / 'sf-scene', '/data/sf-scene']
        cmd += ['--tmpfs', '/vendor/lib64/egl', '--ro-bind', OUT / 'libGLES_sf.so',
                '/vendor/lib64/egl/libGLES_container.so']
    elif sf:
        driver = vulkan or root / 'system/vendor/lib64/hw/vulkan.twoyi.so'
        name = 'vulkan.' + values[b'ro.hardware.vulkan'].decode() + '.so'
        cmd += ['--ro-bind', driver.resolve(strict=True), hw + name]
    cmd += ['--ro-bind', OUT / 'gralloc.offline.so', hw + 'gralloc.default.so',
            '--ro-bind', OUT / 'hwcomposer.hidl.so', hw + 'hwcomposer.default.so',
            '--ro-bind', '/bin/dash', '/dash']
    for path in ('/lib/x86_64-linux-gnu/libc.so.6', '/lib64/ld-linux-x86-64.so.2'):
        cmd += ['--ro-bind', path, path]
    # dash only accepts single-digit redirect descriptors. Do not pass the
    # host channels to the managers, painter, or client, even accidentally.
    alloc, hwc = alloc_fd.fileno(), hwc_fd.fileno()
    if max(alloc, hwc) > 9:
        raise RuntimeError('launch this test without extra inherited file descriptors')
    close_channels = f'{alloc}>&- {hwc}>&-'
    channels = (alloc, hwc)
    extra_close = render_env = ''
    if render:
        client, server = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        fd = client.fileno()
        if fd > 9:
            raise RuntimeError('launch this test without extra inherited descriptors')
        extra_close = f'{fd}>&-'
        render_env = f'AC_RENDER_FD={fd}' + (' AC_RENDER_DIRECT=1' if direct else '')
        channels += (fd,)

    # Wait for both manager property writes before launching the HALs. getService
    # in the client then blocks for registration, without a fixed startup delay.
    cmd += ['--', '/dash', '-ec', f'''
        /qemu /system/bin/servicemanager /dev/vbinder {close_channels} {extra_close} &
        /qemu /system/bin/hwservicemanager {close_channels} {extra_close} &
        read ready
        AC_ALLOCATOR_FD={alloc} /qemu /vendor/bin/hw/android.hardware.graphics.allocator@2.0-service {hwc}>&- {extra_close} &
        AC_COMPOSER_FD={hwc} /qemu /vendor/bin/hw/android.hardware.graphics.composer@2.1-service {alloc}>&- {extra_close} &
        exec {close_channels}
        {"/qemu /data/hidl-client --painter &" if mode == "--remote" else ""}
        {f"/qemu /vendor/bin/hw/android.hardware.configstore@1.1-service {extra_close} &" if sf else ""}
        {f"/qemu /data/sf-scene {frames} {extra_close} &" if render else ""}
        {render_env} exec /qemu {"/system/bin/surfaceflinger" if sf else "/data/hidl-client " + mode}
    ''']
    with subprocess.Popen(cmd, pass_fds=channels, stdin=subprocess.PIPE) as guest:
        if frames > 1:
            step_fd = os.open(tmp / 'next', os.O_RDWR | os.O_NONBLOCK)
        if direct:
            control, submit = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        if render:
            client.close()
            endpoint = ([sys.executable, Path(__file__).parent / 'phone/relay.py',
                         str(server.fileno()), phone] if phone else [OUT / 'render-host', str(server.fileno())])
            if direct:
                endpoint.extend([str(control.fileno()), str(frames)])
            renderer = subprocess.Popen(endpoint,
                pass_fds=(server.fileno(),) + ((control.fileno(),) if direct else ()), env=dict(os.environ, EGL_PLATFORM='surfaceless',
                    LIBGL_ALWAYS_SOFTWARE='1', GALLIUM_DRIVER='llvmpipe', LP_NUM_THREADS='2'))
            server.close()
            if direct:
                control.close()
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

            # Acknowledge late legacy property connections. There is no init or
            # bootanimation daemon; never execute control messages.
            def drain():
                prop.settimeout(0.2)
                while guest.poll() is None:
                    try:
                        with prop.accept()[0] as conn:
                            conn.settimeout(1)
                            conn.recv(128, socket.MSG_WAITALL)
                    except TimeoutError:
                        continue
                    except OSError:
                        return
            if sf:
                threading.Thread(target=drain, daemon=True).start()
            submit_fd = submit.fileno() if direct else -1
            with subprocess.Popen([OUT / 'hidl-peer', str(allocator.fileno()), str(composer.fileno()),
                                   "--render" if render else mode, str(frames), str(step_fd), str(submit_fd)],
                                  pass_fds=tuple(fd for fd in (allocator.fileno(), composer.fileno(),
                                                               step_fd, submit_fd) if fd >= 0)) as peer:
                if direct:
                    submit.close()
                allocator.close()
                composer.close()
                try:
                    guest.stdin.write(b'ready\n')
                    guest.stdin.close()
                    if sf:
                        if peer.wait(timeout=25 + (frames - 1) * (6 if phone else 1)):
                            raise SystemExit('SurfaceFlinger did not complete the requested presents')
                        return
                    status = guest.wait(timeout=25)
                    if status or peer.wait(timeout=2):
                        raise SystemExit(f'HIDL failure: guest={status} peer={peer.poll()}')
                finally:
                    if peer.poll() is None:
                        peer.kill()
        finally:
            if step_fd >= 0:
                os.close(step_fd)
            if guest.poll() is None:
                guest.kill()
            if render:
                try:
                    renderer.wait(timeout=12 if phone else 2)
                except subprocess.TimeoutExpired:
                    renderer.kill()
                    renderer.wait()
            prop.close()
            publisher.close()
            if render and renderer.returncode and sys.exc_info()[0] is None:
                raise SystemExit(f'render endpoint exited with {renderer.returncode}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--window', dest='mode', action='store_const', const='--window', default='',
                      help='produce frames through Android BufferQueue')
    mode.add_argument('--remote', dest='mode', action='store_const', const='--remote',
                      help='hand the BufferQueue producer to a separate Android process')
    mode.add_argument('--surfaceflinger', dest='mode', action='store_const', const='--surfaceflinger',
                      help='start the guest SurfaceFlinger instead of the HIDL client')
    parser.add_argument('--render', action='store_true',
                        help='use the container GLES driver and check a two-layer SF scene')
    parser.add_argument('--phone', metavar='SERIAL', help='execute --render on the installed test APK')
    parser.add_argument('--frames', type=int, default=1, help='number of paced SurfaceFlinger transactions')
    parser.add_argument('--direct', action='store_true', help='submit phone AHBs only on matching HWC presents')
    parser.add_argument('--public-hals', action='store_true',
                        help='overlay the public AOSP graphics HIDL entry points')
    parser.add_argument('--vulkan-hal', type=Path, help='Android arm64 Vulkan HAL for --surfaceflinger')
    parser.add_argument('--qemu', type=Path, default=Path('/usr/bin/qemu-aarch64'))
    args = parser.parse_args()
    if not 1 <= args.frames <= 180 or (args.frames > 1 and not args.render):
        parser.error('--frames must be 1..180 and requires --render for multiple frames')
    if args.direct and not args.phone:
        parser.error('--direct requires --phone')
    if args.phone and not args.direct and args.frames > 1:
        parser.error('multiple phone frames require --direct')
    if args.phone and not args.render:
        parser.error('--phone requires --render')
    if args.render and (args.vulkan_hal or args.mode != '--surfaceflinger'):
        parser.error('--render requires --surfaceflinger without --vulkan-hal')
    if args.vulkan_hal and args.mode != '--surfaceflinger':
        parser.error('--vulkan-hal requires --surfaceflinger')
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory() as work:
        run(args.root.resolve(strict=True), args.qemu, Path(work), args.mode, args.vulkan_hal,
            args.render, args.phone, args.frames, args.direct, args.public_hals)

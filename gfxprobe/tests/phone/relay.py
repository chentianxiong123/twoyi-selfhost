"""Forward one guest RenderEngine session to the test APK over adb reverse."""
import secrets
import select
import socket
import struct
import subprocess
import sys

PACKAGE = 'io.androidcontainer.render'
HEADER = struct.Struct('<10I')
POST_TARGET = 0x10000


def receive(stream, length):
    data = bytearray()
    while len(data) < length:
        chunk = stream.recv(length - len(data))
        if not chunk:
            raise RuntimeError('phone renderer disconnected')
        data.extend(chunk)
    return bytes(data)


def relay(channel, phone, control, frames):
    completed = 0
    inputs = [channel] + ([control] if control else [])
    while True:
        ready, _, _ = select.select(inputs, [], [], 15)
        if not ready:
            raise TimeoutError('no GL or HWC request')
        source = ready[0]
        request = source.recv(HEADER.size + 32768)
        if not request:
            if control:
                raise RuntimeError(f'disconnected after {completed}/{frames} presents')
            return
        if source is control:
            seq, slot = struct.unpack('<II', request)
            if seq != completed:
                raise RuntimeError('out-of-order HWC submission')
            request = HEADER.pack(POST_TARGET, seq, slot, 0, 0, 0, 0, 0, 0, 0)
        elif len(request) < HEADER.size or struct.unpack_from('<I', request)[0] >= POST_TARGET:
            raise RuntimeError('unexpected GL request')
        phone.sendall(request)
        header = receive(phone, HEADER.size)
        fields = HEADER.unpack(header)
        if fields[-1] > 32768 or header[:4] != request[:4]:
            raise RuntimeError('invalid render reply')
        if source is control:
            if fields[-1] or fields[1:3] != (seq, slot):
                raise RuntimeError('wrong HWC completion')
            control.sendall(header[12:20])
            print(f'Phone HWC: frame={seq} slot={slot} latched', flush=True)
            # The launcher tears down the entire guest after the final HWC ACK.
            # Do not race that teardown by waiting for another GL command.
            completed += 1
            if completed == frames:
                return
        else:
            channel.sendall(header + receive(phone, fields[-1]) if fields[-1] else header)


def run(channel, serial, control, frames=1):
    def adb(*args):
        return subprocess.check_output(['adb', '-s', serial, *args], timeout=8)

    name = 'ac-render-' + secrets.token_hex(8)
    address = 'localabstract:' + name
    with socket.socket() as server:
        server.bind(('127.0.0.1', 0))
        server.listen(1)
        server.settimeout(8)
        adb('reverse', '--no-rebind', address, f'tcp:{server.getsockname()[1]}')
        try:
            adb('shell', 'am', 'start', '-S', '-n', PACKAGE + '/com.twoyi.gfxprobe.MainActivity',
                '--es', 'channel', name)
            with server.accept()[0] as phone:
                phone.settimeout(10)
                pid = adb('shell', 'pidof', PACKAGE).decode().strip()
                if not pid.isdecimal():
                    raise RuntimeError('missing renderer process')
                domain = adb('shell', 'cat', f'/proc/{pid}/attr/current').rstrip(b'\0\n')
                if not domain.startswith(b'u:r:untrusted_app'):
                    raise RuntimeError(f'unexpected application domain: {domain!r}')
                print(f'Phone renderer: pid={pid} {domain.decode()}', flush=True)
                relay(channel, phone, control, frames)
        finally:
            try:
                adb('reverse', '--remove', address)
            finally:
                adb('shell', 'am', 'force-stop', PACKAGE)


if __name__ == '__main__':
    with socket.socket(fileno=int(sys.argv[1])) as channel:
        if len(sys.argv) == 5:
            with socket.socket(fileno=int(sys.argv[3])) as control:
                run(channel, sys.argv[2], control, int(sys.argv[4]))
        else:
            run(channel, sys.argv[2], None)

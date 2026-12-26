"""Forward one guest RenderEngine session to the test APK over adb reverse."""
import secrets
import socket
import struct
import subprocess
import sys

PACKAGE = 'io.androidcontainer.render'
HEADER = struct.Struct('<10I')


def receive(stream, length):
    data = stream.recv(length, socket.MSG_WAITALL)
    if len(data) != length:
        raise RuntimeError('phone renderer disconnected')
    return data


def run(channel, serial):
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
                while request := channel.recv(HEADER.size + 32768):
                    phone.sendall(request)
                    header = receive(phone, HEADER.size)
                    fields = HEADER.unpack(header)
                    if fields[-1] > 32768 or header[:4] != request[:4]:
                        raise RuntimeError('invalid render reply')
                    channel.sendall(header + receive(phone, fields[-1]) if fields[-1] else header)
        finally:
            try:
                adb('reverse', '--remove', address)
            finally:
                adb('shell', 'am', 'force-stop', PACKAGE)


if __name__ == '__main__':
    with socket.socket(fileno=int(sys.argv[1])) as channel:
        run(channel, sys.argv[2])

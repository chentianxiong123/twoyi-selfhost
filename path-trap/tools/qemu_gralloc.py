"""Debian diagnostic endpoint for the guest's TWYIBF01 buffer protocol.

Provides sealed RGBA/RGBX memfds and registration lifetimes. Vulkan image
import is coordinated by qemu_gfxstream; CPU lock synchronization and
presentation remain unsupported.
"""
from array import array
from contextlib import contextmanager
import errno
import fcntl
import mmap
import os
import socket
import stat
import struct
import threading

HEADER = struct.Struct('<8sIIIIiI')
DESC = struct.Struct('<18I')
MAGIC = b'TWYIBF01'
FD_MARKER = b'TWYISM01'
ALIGNMENT = 16384
SEALS = fcntl.F_SEAL_SEAL | fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_GROW


def receive(conn, size, want_fd=False):
    data = bytearray()
    fds = []
    try:
        while len(data) < size:
            part, ancillary, flags, _ = conn.recvmsg(
                size - len(data), socket.CMSG_SPACE(16), socket.MSG_CMSG_CLOEXEC)
            for level, kind, raw in ancillary:
                if (level, kind) != (socket.SOL_SOCKET, socket.SCM_RIGHTS):
                    raise ValueError('unexpected ancillary message')
                values = array('i')
                values.frombytes(raw[:len(raw) // values.itemsize * values.itemsize])
                fds.extend(values)
            if flags & (socket.MSG_TRUNC | socket.MSG_CTRUNC):
                raise ValueError('truncated buffer message')
            if not part:
                raise EOFError(f'peer closed at {len(data)}/{size}')
            data.extend(part)
        if len(fds) != int(want_fd):
            raise ValueError(f'expected {int(want_fd)} fd, got {len(fds)}')
        return bytes(data), fds.pop() if want_fd else None
    finally:
        for fd in fds:
            os.close(fd)


def reply(conn, opcode, sequence, payload=b'', status=0, fd=None):
    conn.sendall(HEADER.pack(MAGIC, 1, opcode | 0x80000000, len(payload),
                             sequence, status, int(fd is not None)) + payload)
    if fd is not None:
        sent = conn.sendmsg([FD_MARKER],
                            [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array('i', [fd]))])
        if sent != len(FD_MARKER):
            raise OSError('incomplete gralloc fd marker')


class BufferStore:
    """Bounded storage for one trace. Allocation FDs live until trace end."""

    def __init__(self, budget=128 * 1024 * 1024):
        self.budget = budget
        self.used = 0
        self.buffers = {}
        self.lock = threading.Lock()
        self.next_token = 1

    def allocate(self, payload):
        width, height, layers, fmt, usage, reserved = struct.unpack('<6I', payload)
        if not (0 < width <= 8192 and 0 < height <= 8192 and layers == 1 and reserved == 0):
            raise OSError(errno.EINVAL, 'invalid buffer dimensions')
        if fmt not in (1, 2) or usage & ~0x1bff or usage & 0xf not in (0, 3) or usage & 0xf0 not in (0, 0x30):
            raise OSError(errno.ENOTSUP, 'only unprotected RGBA/RGBX buffers supported')
        # Lavapipe diagnostic linear images use 64-byte RGBA rows. Import
        # verifies VkSubresourceLayout before allowing any image binding.
        stride = (width + 15) // 16 * 16
        row_bytes = stride * 4
        data_size = row_bytes * height
        allocation = (data_size + ALIGNMENT - 1) // ALIGNMENT * ALIGNMENT
        with self.lock:
            if allocation > self.budget - self.used or len(self.buffers) >= 4096:
                raise OSError(errno.ENOMEM, 'diagnostic buffer budget exceeded')
            ident = len(self.buffers) + 1
            desc = DESC.pack(0x42475754, 1, ident, width, height, 1, fmt, usage, 0,
                             stride, row_bytes, 0, 0, data_size & 0xffffffff,
                             data_size >> 32, allocation & 0xffffffff, allocation >> 32, 0)
            fd = os.memfd_create('twoyi-gralloc-diagnostic', os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
            try:
                os.ftruncate(fd, allocation)
                fcntl.fcntl(fd, fcntl.F_ADD_SEALS, SEALS)
                info = os.fstat(fd)
                mapping = mmap.mmap(fd, allocation, flags=mmap.MAP_SHARED)
            except BaseException:
                os.close(fd)
                raise
            self.buffers[ident] = (desc, fd, info.st_dev, info.st_ino, mapping)
            self.used += allocation
            return desc, fd

    def register(self, desc, fd):
        fields = DESC.unpack(desc)
        ident = fields[2]
        info = os.fstat(fd)
        with self.lock:
            buffer = self.buffers.get(ident)
            if buffer is None or desc != buffer[0] or (info.st_dev, info.st_ino) != buffer[2:4]:
                raise OSError(errno.EINVAL, 'unknown buffer or mismatched backing')
            allocation = fields[15] | fields[16] << 32
            seals = fcntl.fcntl(fd, fcntl.F_GET_SEALS)
            if not stat.S_ISREG(info.st_mode) or info.st_size != allocation or seals & 0xf != SEALS:
                raise OSError(errno.EINVAL, 'invalid sealed backing')
            token = self.next_token
            self.next_token += 1
            return ident, token

    def close(self):
        for _, fd, _, _, mapping in self.buffers.values():
            mapping.close()
            os.close(fd)
        self.buffers.clear()
        self.used = 0


def serve_client(conn, store, out):
    imports = {}
    handshaken = False
    previous = 0
    try:
        while True:
            header, _ = receive(conn, HEADER.size)
            magic, version, opcode, size, sequence, status, fd_count = HEADER.unpack(header)
            if (magic != MAGIC or version != 1 or opcode & 0x80000000 or size > 256
                    or sequence != previous + 1 or status != 0 or fd_count not in (0, 1)):
                raise ValueError('invalid gralloc header')
            previous = sequence
            payload, _ = receive(conn, size)
            fd = None
            try:
                if fd_count:
                    marker, fd = receive(conn, len(FD_MARKER), want_fd=True)
                    if marker != FD_MARKER:
                        raise ValueError('invalid gralloc fd marker')
                print(f'request opcode={opcode} sequence={sequence} size={size} fd={fd_count}',
                      file=out, flush=True)
                if opcode == 1 and not handshaken and size == 16 and fd is None:
                    identity, features = struct.unpack('<QQ', payload)
                    if features != 31:
                        raise OSError(errno.ENOTSUP, 'unexpected protocol features')
                    reply(conn, opcode, sequence, struct.pack('<4I', 31, 1, DESC.size, ALIGNMENT))
                    handshaken = True
                    print(f'hello identity={identity} features=0x1f', file=out, flush=True)
                elif not handshaken:
                    raise ValueError('gralloc handshake required')
                elif opcode == 2 and size == 24 and fd is None:
                    desc, backing = store.allocate(payload)
                    reply(conn, opcode, sequence, desc, fd=backing)
                    values = DESC.unpack(desc)
                    print(f'allocate id={values[2]} {values[3]}x{values[4]} format={values[6]} '
                          f'usage={values[7]:#x} stride={values[9]} bytes={values[15]} seals=0x7',
                          file=out, flush=True)
                elif opcode == 3 and size == DESC.size and fd is not None:
                    ident, token = store.register(payload, fd)
                    imports[token] = ident
                    reply(conn, opcode, sequence, struct.pack('<Q', token))
                    print(f'register id={ident} token={token} backing=verified', file=out, flush=True)
                elif opcode == 4 and size == 8 and fd is None:
                    token, = struct.unpack('<Q', payload)
                    if token not in imports:
                        raise OSError(errno.EINVAL, 'unknown registration token')
                    ident = imports.pop(token)
                    reply(conn, opcode, sequence)
                    print(f'release id={ident} token={token}', file=out, flush=True)
                else:
                    raise OSError(errno.ENOTSUP, f'unsupported buffer opcode={opcode}')
            except OSError as exc:
                reply(conn, opcode, sequence, status=-(exc.errno or errno.EIO))
                print(f'rejected opcode={opcode}: {exc}', file=out, flush=True)
            finally:
                if fd is not None:
                    os.close(fd)
    finally:
        print(f'connection closed registrations={len(imports)}', file=out, flush=True)
        imports.clear()


@contextmanager
def gralloc_capture(cmd, tmp, capture):
    path = tmp + '/twoyi-gfx-buffer'
    store = BufferStore()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server, (capture / 'gralloc').open('x') as out:
        server.bind(path)
        server.listen(8)
        server.settimeout(0.1)
        cmd.extend(['--ro-bind', path, '/dev/socket/twoyi-gfx-buffer'])
        stop = threading.Event()
        lock = threading.Lock()
        active = set()
        workers = []

        def client(conn):
            with conn:
                try:
                    serve_client(conn, store, out)
                except (OSError, EOFError, ValueError, struct.error) as exc:
                    print(f'stream ended: {exc}', file=out, flush=True)
                finally:
                    with lock:
                        active.remove(conn)

        def accept():
            while not stop.is_set():
                try:
                    conn, _ = server.accept()
                except socket.timeout:
                    continue
                with lock:
                    if stop.is_set() or len(active) >= 16:
                        conn.close()
                        continue
                    active.add(conn)
                worker = threading.Thread(target=client, args=(conn,))
                workers.append(worker)
                worker.start()

        listener = threading.Thread(target=accept)
        listener.start()
        try:
            yield store
        finally:
            stop.set()
            listener.join()
            with lock:
                for conn in active:
                    try:
                        conn.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
            for worker in workers:
                worker.join()
            store.close()

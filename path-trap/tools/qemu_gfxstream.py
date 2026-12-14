"""Debian trace endpoint for the 1.5.1 guest. Vulkan instance diagnostics only."""
import ctypes as ct
import socket
import struct
import threading
from contextlib import contextmanager

FINGERPRINTS = bytes.fromhex(
    'c17121519526146d92c5078a1a650e7899224bdb52eb7b312cdd39cd84ee2dd8'
    '2eee228e25733b0065e21ee24aab72af19d5abc1b62cc433223f16ccfd65540c')


def read_exact(conn, size):
    data = bytearray()
    while len(data) < size:
        part = conn.recv(size - len(data))
        if not part:
            raise EOFError(f'peer closed at {len(data)}/{size}')
        data.extend(part)
    return bytes(data)


def instance_info():
    # VkExtensionProperties is a fixed char[256] followed by uint32_t specVersion.
    vk = ct.CDLL('libvulkan.so.1')
    vk.vkDestroyInstance.restype = None
    vk.vkCreateInstance.argtypes = [ct.POINTER(InstanceInfo), ct.c_void_p, ct.POINTER(ct.c_void_p)]
    vk.vkDestroyInstance.argtypes = [ct.c_void_p, ct.c_void_p]
    vk.vkEnumeratePhysicalDevices.argtypes = [ct.c_void_p, ct.POINTER(ct.c_uint32), ct.POINTER(ct.c_void_p)]
    version = ct.c_uint32()
    if vk.vkEnumerateInstanceVersion(ct.byref(version)):
        raise OSError('Vulkan version query failed')
    enum = vk.vkEnumerateInstanceExtensionProperties
    enum.argtypes = [ct.c_char_p, ct.POINTER(ct.c_uint32), ct.c_void_p]
    enum.restype = ct.c_int32
    count = ct.c_uint32()
    if enum(None, ct.byref(count), None) or not 0 < count.value <= 4096:
        raise OSError('Vulkan instance extension count failed')
    data = ct.create_string_buffer(260 * count.value)
    if enum(None, ct.byref(count), data):
        raise OSError('Vulkan instance extension query failed')
    raw = data.raw
    return vk, version.value, [raw[i * 260:(i + 1) * 260] for i in range(count.value)]


class ApplicationInfo(ct.Structure):
    _fields_ = [('type', ct.c_uint32), ('next', ct.c_void_p), ('name', ct.c_char_p),
                ('version', ct.c_uint32), ('engine', ct.c_char_p), ('engine_version', ct.c_uint32),
                ('api', ct.c_uint32)]


class InstanceInfo(ct.Structure):
    _fields_ = [('type', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('app', ct.POINTER(ApplicationInfo)), ('layer_count', ct.c_uint32),
                ('layers', ct.POINTER(ct.c_char_p)), ('count', ct.c_uint32),
                ('extensions', ct.POINTER(ct.c_char_p))]


def create_instance(vk, body, extensions, instance, out):
    # Restricted 1.5.1 wire layout: no pNext chains, custom allocators or layers.
    cursor = 0

    def take(fmt):
        nonlocal cursor
        fields = struct.unpack_from(fmt, body, cursor)
        cursor += struct.calcsize(fmt)
        return fields

    def string():
        size, = take('>I')
        if size > 256:
            raise ValueError('oversized instance string')
        value, = take(f'{size}s')
        if b'\0' in value:
            raise ValueError('invalid instance string')
        return value

    if take('<III') != (1, 0, 0) or not take('>Q')[0] or take('<II') != (0, 0):
        raise ValueError('unsupported instance or application header')
    name = string()
    app_version, = take('<I')
    engine = string()
    engine_version, api = take('<II')
    if take('<II') != (0, 0):
        raise ValueError('instance layers unsupported')
    count, = take('<I')
    if count > len(extensions) or take('>I') != (count,):
        raise ValueError('invalid extension count')
    names = [string() for _ in range(count)]
    if take('>QQ') != (0, 0) or cursor != len(body):
        raise ValueError('unsupported instance trailer')
    allowed = {b'VK_KHR_get_physical_device_properties2', b'VK_KHR_external_fence_capabilities',
               b'VK_KHR_external_semaphore_capabilities'}
    if not set(names) <= allowed or len(set(names)) != count:
        raise ValueError('unsupported instance extensions')
    app = ApplicationInfo(0, None, name, app_version, engine, engine_version, api)
    info = InstanceInfo(1, None, 0, ct.pointer(app), 0, None, count, (ct.c_char_p * count)(*names))
    result = vk.vkCreateInstance(ct.byref(info), None, ct.byref(instance))
    print(f'vkCreateInstance app={name!r} engine={engine!r} api={api:#x} extensions={count} result={result}',
          file=out, flush=True)
    return result


def inspect_stream(conn, out, vk, version, extensions, instance):
    conn.settimeout(2)
    query = read_exact(conn, 112)
    header = struct.unpack_from('<8sHHHBB', query)
    features, puid, sequence = struct.unpack_from('<QQQ', query, 24)
    if (header != (b'TWYIGFXQ', 1, 6, 112, 1, 64) or query[48:] != FINGERPRINTS
            or features not in (0x23, 0x63) or not puid):
        print('unsupported request', header, hex(features), file=out, flush=True)
        return
    print(f'TWYIGFXQ 1.6 bytes=112 features={features:#x} sequence={sequence}', file=out, flush=True)
    # Negotiate only the base transport. Do not enable direct shared buffers.
    reply = struct.pack('<8sHHHBBIIQ', b'TWYIGFXA', 1, 6, 96, 1, 0, 0, 1 << 20, 0x23)
    conn.sendall(reply + FINGERPRINTS)
    flags, = struct.unpack('<I', read_exact(conn, 4))
    print(f'TWYIGFXA bytes=96 features=0x23 client_flags={flags:#x}', file=out, flush=True)
    if flags:
        return
    devices = []
    bound = False
    for _ in range(128):
        opcode, length = struct.unpack('<II', read_exact(conn, 8))
        if not 8 <= length <= 1 << 20:
            print(f'invalid packet opcode={opcode} length={length}', file=out, flush=True)
            return
        body = read_exact(conn, length - 8)
        if opcode == 10003 and length == 20:  # rcGetGLString
            name, size, capacity = struct.unpack('<IIi', body)
            text = b'ANDROID_EMU_vulkan\0'
            if name == 0x1f03 and len(text) <= size == capacity <= 65536:
                # Return a padded buffer followed by its NUL-inclusive size.
                conn.sendall(text.ljust(size, b'\0') + struct.pack('<i', len(text)))
                print(f'rcGetGLString GL_EXTENSIONS size={size} ANDROID_EMU_vulkan', file=out, flush=True)
                continue
        if opcode == 10000 and length == 8:  # rcGetRendererVersion
            conn.sendall(struct.pack('<i', 0))
            print('rcGetRendererVersion version=0', file=out, flush=True)
            continue
        if opcode == 10033 and body == struct.pack('<Q', puid):  # rcSetPuid
            bound = True
            print('rcSetPuid matches handshake', file=out, flush=True)
            continue
        if bound and opcode == 20013 and length >= 32:
            # Null layer string, two big-endian pointer markers, LE scalar.
            # Markers are opaque guest values and never host addresses.
            layer, count_ptr, capacity, props_ptr = struct.unpack_from('>IQ4sQ', body)
            capacity, = struct.unpack('<I', capacity)
            expected = 32 + (capacity * 260 if props_ptr else 0)
            if not layer and count_ptr and capacity <= 4096 and length == expected:
                count = min(capacity, len(extensions)) if props_ptr else len(extensions)
                result = 5 if count < len(extensions) else 0  # VK_INCOMPLETE or VK_SUCCESS
                props = b''.join(extensions[:count]) if props_ptr else b''
                conn.sendall(body[4:12] + struct.pack('<I', count) + body[16:24] + props + struct.pack('<i', result))
                print(f'vkEnumerateInstanceExtensionProperties count={count} capacity={capacity} '
                      f'bytes={len(props)} result={result} request={length}', file=out, flush=True)
                continue
        if bound and opcode == 20137 and length == 12:
            conn.sendall(struct.pack('<Ii', version, 0))
            print(f'vkEnumerateInstanceVersion version={version:#x}', file=out, flush=True)
            continue
        if bound and opcode == 20000 and not instance.value:
            result = create_instance(vk, body, extensions, instance, out)
            # Scope opaque wire handles to this connection. Keep host pointers local.
            conn.sendall(struct.pack('<Qi', 1 if result == 0 else 0, result))
            continue
        if instance.value and opcode == 20002 and length >= 36:
            handle, marker, capacity, output = struct.unpack_from('<QQIQ', body)
            if handle != 1 or not marker or capacity > 256 or length != 36 + (8 * capacity if output else 0):
                raise ValueError('invalid device enumeration')
            count = ct.c_uint32(capacity)
            array = (ct.c_void_p * capacity)() if output else None
            result = vk.vkEnumeratePhysicalDevices(instance, ct.byref(count), array)
            handles = b''
            if output and result in (0, 5):
                devices = list(array[:count.value])
                handles = b''.join(struct.pack('<Q', i + 2) for i in range(len(devices)))
            conn.sendall(body[8:16] + struct.pack('<I', count.value) + body[20:28] + handles + struct.pack('<i', result))
            print(f'vkEnumeratePhysicalDevices count={count.value} capacity={capacity} '
                  f'handles={len(handles) // 8} result={result}', file=out, flush=True)
            continue
        print(f'unhandled opcode={opcode} length={length} prefix={body[:48].hex()}', file=out, flush=True)
        return


@contextmanager
def gfx_capture(cmd, tmp, capture):
    vk, version, extensions = instance_info()
    path = tmp + '/gfxstream-vulkan'
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server, (capture / 'gfxstream').open('x') as out:
        server.bind(path)
        server.listen(8)
        server.settimeout(0.1)
        cmd.extend(['--ro-bind', path, '/gfxstream-vulkan'])
        stop = threading.Event()

        def serve():
            while not stop.is_set():
                try:
                    conn, _ = server.accept()
                except socket.timeout:
                    continue
                with conn:
                    instance = ct.c_void_p()
                    try:
                        inspect_stream(conn, out, vk, version, extensions, instance)
                    except (OSError, EOFError, ValueError, struct.error) as exc:
                        print('stream ended', exc, file=out, flush=True)
                    finally:
                        if instance.value:
                            vk.vkDestroyInstance(instance, None)

        thread = threading.Thread(target=serve)
        thread.start()
        try:
            yield
        finally:
            stop.set()
            thread.join()

"""Debian trace endpoint for the 1.5.1 guest. Vulkan diagnostics only."""
import ctypes as ct
import mmap
import os
import socket
import struct
import threading
import xml.etree.ElementTree as ET
from functools import lru_cache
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
    return vk, version.value, enumerate_extensions(vk.vkEnumerateInstanceExtensionProperties)


def enumerate_extensions(enum, device=None):
    args = [] if device is None else [ct.c_void_p(device)]
    enum.argtypes = [ct.c_void_p] * len(args) + [ct.c_char_p, ct.POINTER(ct.c_uint32), ct.c_void_p]
    enum.restype = ct.c_int32
    count = ct.c_uint32()
    if enum(*args, None, ct.byref(count), None) or not 0 < count.value <= 4096:
        raise OSError('Vulkan extension count failed')
    data = ct.create_string_buffer(260 * count.value)
    if enum(*args, None, ct.byref(count), data):
        raise OSError('Vulkan extension query failed')
    raw = data.raw
    return [raw[i * 260:(i + 1) * 260] for i in range(count.value)]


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


@lru_cache(maxsize=1)
def property_layout():
    # Use the installed Vulkan registry to compute native offsets. gfxstream
    # serializes each member recursively, omitting all C struct padding.
    registry = ET.parse('/usr/share/vulkan/registry/vk.xml')
    types = {'uint32_t': ct.c_uint32, 'int32_t': ct.c_int32, 'float': ct.c_float,
             'VkDeviceSize': ct.c_uint64, 'size_t': ct.c_size_t, 'VkBool32': ct.c_uint32,
             'VkSampleCountFlags': ct.c_uint32, 'VkPhysicalDeviceType': ct.c_int32,
             'char': ct.c_char, 'uint8_t': ct.c_uint8}
    sizes = {'VK_MAX_PHYSICAL_DEVICE_NAME_SIZE': 256, 'VK_UUID_SIZE': 16}
    for name in ('VkPhysicalDeviceLimits', 'VkPhysicalDeviceSparseProperties', 'VkPhysicalDeviceProperties'):
        fields = []
        for member in registry.findall(f'./types/type[@name="{name}"]/member'):
            typ = types[member.findtext('type')]
            suffix = member.find('name').tail or ''
            if suffix.startswith('['):
                key = member.findtext('enum')
                typ *= sizes[key] if key else int(suffix.strip('[]'))
            fields.append((member.findtext('name'), typ))
        types[name] = type(name, (ct.Structure,), {'_fields_': fields})
    props = types['VkPhysicalDeviceProperties']
    if ct.sizeof(props) != 824:
        raise ValueError('unexpected VkPhysicalDeviceProperties ABI')
    return props


def packed_members(obj):
    for field, typ in obj._fields_:
        if issubclass(typ, ct.Structure):
            yield from packed_members(getattr(obj, field))
        else:
            yield ct.string_at(ct.addressof(obj) + getattr(type(obj), field).offset, ct.sizeof(typ))


class MemoryHeap(ct.Structure):
    _fields_ = [('size', ct.c_uint64), ('flags', ct.c_uint32)]


class MemoryProperties(ct.Structure):
    _fields_ = [('type_count', ct.c_uint32), ('types', ct.c_uint32 * 64),
                ('heap_count', ct.c_uint32), ('heaps', MemoryHeap * 16)]


@lru_cache(maxsize=1)
def feature_layouts():
    # This guest requests only fixed VkBool32 fields in its feature chain.
    registry = ET.parse('/usr/share/vulkan/registry/vk.xml')
    result = {1000059000: 55}
    for tag, name in (
        (1000284000, 'DeviceMemoryReport'),
        (1000261000, 'HostQueryReset'), (1000145001, 'ProtectedMemory'),
        (1000175000, 'ShaderSubgroupExtendedTypes'), (1000287002, 'CustomBorderColor'),
        (1000156004, 'SamplerYcbcrConversion'), (1000265000, 'IndexTypeUint8'),
        (1000028000, 'TransformFeedback'), (1000254000, 'ProvokingVertex'),
        (1000259000, 'LineRasterization'),
    ):
        for suffix in ('', 'EXT', 'KHR'):
            key = f'VkPhysicalDevice{name}Features{suffix}'
            fields = registry.findall(f'./types/type[@name="{key}"]/member')[2:]
            if fields and all(f.findtext('type') == 'VkBool32' for f in fields):
                result[tag] = len(fields)
                break
    return result


def query_chain(data, root):
    # Each pNext has a big-endian native size, a tag and the nested struct
    # (including its own tag). Fields follow the entire chain in reverse order.
    nodes = []
    seen = set()
    offset = 0
    tag, = struct.unpack_from('<I', data)
    if tag != root:
        raise ValueError(f'unexpected root {tag}')
    size = None
    while True:
        if tag in seen or len(seen) > 32:
            raise ValueError('invalid chain')
        seen.add(tag)
        if root == 3 and tag == root:
            layout = ct.c_uint32 * 0
        elif root == 1000059001 and tag == root:
            layout = property_layout()
        else:
            counts = {1000145002: 1, 1000094000: 4} if root == 1000059001 else feature_layouts()
            if tag not in counts:
                raise ValueError(f'unsupported extension {tag}')
            layout = ct.c_uint32 * counts[tag]
        fields = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('values', layout)]
        node = type('Feature', (ct.Structure,), {'_fields_': fields})(tag)
        if size is not None and ct.sizeof(node) != size:
            raise ValueError(f'invalid native size for {tag}')
        if nodes:
            nodes[-1].next = ct.addressof(node)
        nodes.append(node)
        size, = struct.unpack_from('>I', data, offset + 4)
        offset += 8
        if not size:
            break
        tag, repeat = struct.unpack_from('<II', data, offset)
        if repeat != tag:
            raise ValueError('inconsistent pNext tags')
        offset += 4
    return nodes, offset


def query_physical2(vk, device, data, properties):
    root = 1000059001 if properties else 1000059000
    nodes, offset = query_chain(data, root)
    func = vk.vkGetPhysicalDeviceProperties2 if properties else vk.vkGetPhysicalDeviceFeatures2
    func.restype = None
    func(device, ct.byref(nodes[0]))
    # This guest filters VK_EXT_host_query_reset from the Android device list.
    # ANGLE otherwise requests it based on the host's promoted core feature.
    for node in nodes[1:]:
        if node.tag == 1000261000:
            node.values[0] = 0
    values = b''.join(bytes(n.values) for n in reversed(nodes[1:]))
    values += b''.join(packed_members(nodes[0].values)) if properties else bytes(nodes[0].values)
    if offset + len(values) != len(data):
        raise ValueError('invalid physical device chain length')
    return data[:offset] + values, f'{func.__name__} chain={len(nodes)-1} bytes={len(data)}'


class ExternalInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('handle_type', ct.c_uint32)]


class ExternalProperties(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32 * 3)]


def physical_query(vk, device, opcode, data):
    if opcode in (20162, 20215) and len(data) == 32:
        tag, chain, handle_type, output, output_chain = struct.unpack_from('<5I', data)
        funcs = {1000112000: vk.vkGetPhysicalDeviceExternalFenceProperties,
                 1000076000: vk.vkGetPhysicalDeviceExternalSemaphoreProperties}
        if tag not in funcs or chain or output != tag + 1 or output_chain:
            raise ValueError(f'unsupported external handle query {tag}')
        info = ExternalInfo(tag, None, handle_type)
        props = ExternalProperties(output)
        func = funcs[tag]
        func.restype = None
        func(device, ct.byref(info), ct.byref(props))
        return data[12:20] + bytes(props.flags), f'{func.__name__} type={handle_type} flags={list(props.flags)}'
    if opcode in (20148, 20198, 20199):
        return query_physical2(vk, device, data, opcode != 20198)
    if opcode == 20007:
        marker, capacity, output = struct.unpack_from('<QIQ', data)
        if not marker or capacity > 256 or len(data) != 20 + (24 * capacity if output else 0):
            raise ValueError('invalid queue family request')
        count = ct.c_uint32(capacity)
        queues = (ct.c_uint32 * (6 * capacity))() if output else None
        vk.vkGetPhysicalDeviceQueueFamilyProperties.restype = None
        vk.vkGetPhysicalDeviceQueueFamilyProperties(device, ct.byref(count), queues)
        records = bytes(queues)[:24 * count.value] if output else b''
        payload = data[:8] + struct.pack('<I', count.value) + data[12:20] + records
        return payload, f'vkGetPhysicalDeviceQueueFamilyProperties count={count.value} bytes={len(records)}'
    if opcode == 20008 and len(data) == 456:
        mem = MemoryProperties()
        vk.vkGetPhysicalDeviceMemoryProperties.restype = None
        vk.vkGetPhysicalDeviceMemoryProperties(device, ct.byref(mem))
        # This diagnostic backend exposes a device-only guest alias for the
        # single unified Lavapipe memory type. Guest AHB allocation explicitly
        # excludes HOST_VISIBLE; both indices map back to host type zero.
        if mem.type_count != 1 or mem.types[0] != 15:
            raise ValueError('memory virtualization requires one unified host type')
        mem.type_count = 2
        mem.types[2], mem.types[3] = 1, mem.types[1]
        # All 32 types and 16 heaps go on the wire, without the heap tail padding.
        payload = struct.pack('<I', mem.type_count) + bytes(mem.types) + struct.pack('<I', mem.heap_count)
        payload += b''.join(struct.pack('<QI', h.size, h.flags) for h in mem.heaps)
        return payload, f'vkGetPhysicalDeviceMemoryProperties types={mem.type_count} heaps={mem.heap_count}'
    if opcode == 20004 and len(data) == 16:
        fmt, = struct.unpack_from('<i', data)
        props = (ct.c_uint32 * 3)()
        vk.vkGetPhysicalDeviceFormatProperties.restype = None
        vk.vkGetPhysicalDeviceFormatProperties(device, fmt, props)
        return bytes(props), f'vkGetPhysicalDeviceFormatProperties format={fmt}'
    if opcode == 20003 and len(data) == 220:
        features = (ct.c_uint32 * 55)()
        vk.vkGetPhysicalDeviceFeatures.restype = None
        vk.vkGetPhysicalDeviceFeatures(device, features)
        return bytes(features), f'vkGetPhysicalDeviceFeatures supported={sum(features)}/55'
    if opcode == 20006 and len(data) == 804:
        props = property_layout()()
        vk.vkGetPhysicalDeviceProperties.restype = None
        vk.vkGetPhysicalDeviceProperties(device, ct.byref(props))
        payload = b''.join(packed_members(props))
        if len(payload) != len(data):
            raise ValueError(f'unexpected packed properties size {len(payload)}')
        return payload, f'vkGetPhysicalDeviceProperties name={props.deviceName!r} bytes={len(payload)}'
    raise ValueError(f'invalid physical query {opcode} bytes={len(data)} prefix={data[:64].hex()}')


class QueueInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('family', ct.c_uint32), ('count', ct.c_uint32), ('priorities', ct.POINTER(ct.c_float))]


class DeviceInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('queue_count', ct.c_uint32), ('queues', ct.POINTER(QueueInfo)),
                ('layer_count', ct.c_uint32), ('layers', ct.c_void_p),
                ('ext_count', ct.c_uint32), ('extensions', ct.POINTER(ct.c_char_p)),
                ('features', ct.POINTER(ct.c_uint32))]


def create_device(vk, physical, data, device, out):
    nodes, cursor = query_chain(data, 3)
    for node in reversed(nodes[1:]):
        values = struct.unpack_from(f'<{len(node.values)}I', data, cursor)
        if max(values) > 1 or node.tag in (1000059000, 1000261000):
            raise ValueError('unsupported enabled feature')
        node.values[:] = values
        cursor += ct.sizeof(node.values)

    def take(fmt):
        nonlocal cursor
        values = struct.unpack_from(fmt, data, cursor)
        cursor += struct.calcsize(fmt)
        return values

    if take('<7I') != (0, 1, 2, 0, 0, 0, 1):
        raise ValueError('only one queue in family 0 is supported')
    priority, = take('<f')
    if not 0 <= priority <= 1 or take('<II') != (0, 0):
        raise ValueError('unsupported priority or device layers')
    count, = take('<I')
    if count > 256 or take('>I') != (count,):
        raise ValueError('invalid device extension count')
    names = []
    for _ in range(count):
        size, = take('>I')
        if not 0 < size < 256:
            raise ValueError('invalid device extension name length')
        name, = take(f'{size}s')
        if not name.startswith(b'VK_') or b'\0' in name or name in names:
            raise ValueError('invalid device extension name')
        names.append(name)
    if not take('>Q')[0]:
        raise ValueError('missing device features')
    features = (ct.c_uint32 * 55)(*take('<55I'))
    if max(features) > 1 or take('<QQ') != (0, 0) or cursor != len(data):
        raise ValueError('unsupported device trailer')
    # Android's native buffers need their own bridge. Never pass this guest
    # extension to the Linux driver or claim any buffer operation succeeded.
    native_buffer = b'VK_ANDROID_native_buffer' in names
    if native_buffer:
        names.remove(b'VK_ANDROID_native_buffer')
    # Debian diagnostic backing: import a mapped memfd into real Vulkan memory.
    # The guest receives that same fd; a separate anonymous allocation would
    # let initialization pass while silently losing all guest writes.
    shared = b'VK_EXT_external_memory_host'
    available = enumerate_extensions(vk.vkEnumerateDeviceExtensionProperties, physical)
    host_names = {e.split(b'\0', 1)[0] for e in available}
    missing = [name for name in names if name not in host_names]
    if not any(e.split(b'\0', 1)[0] == shared for e in available):
        raise ValueError('host cannot import shared backing')
    if shared not in names:
        names.append(shared)
    queue = QueueInfo(2, None, 0, 0, 1, ct.pointer(ct.c_float(priority)))
    info = DeviceInfo(3, nodes[0].next, 0, 1, ct.pointer(queue), 0, None,
                      len(names), (ct.c_char_p * len(names))(*names), features)
    vk.vkCreateDevice.argtypes = [ct.c_void_p, ct.POINTER(DeviceInfo), ct.c_void_p, ct.POINTER(ct.c_void_p)]
    result = vk.vkCreateDevice(physical, ct.byref(info), None, ct.byref(device))
    print(f'vkCreateDevice host_extensions={len(names)} guest_native_buffer={native_buffer} '
          f'features={sum(features)} chain={len(nodes)-1} missing={missing!r} '
          f'result={result}', file=out, flush=True)
    return result


class MemoryInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('size', ct.c_uint64), ('index', ct.c_uint32)]


class ImportHostPointer(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('handle_type', ct.c_uint32), ('pointer', ct.c_void_p)]


class HostPointerProperties(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('types', ct.c_uint32)]


class ExternalHostProperties(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('alignment', ct.c_uint64)]


class SharedBacking:
    def __init__(self, size, alignment):
        self.size = ((size + alignment - 1) // alignment) * alignment
        self.fd = os.memfd_create('twoyi-vulkan-diagnostic', os.MFD_CLOEXEC)
        self.mapping = None
        try:
            os.ftruncate(self.fd, self.size)
            self.mapping = mmap.mmap(self.fd, self.size)
            self.pointer = ct.addressof(ct.c_char.from_buffer(self.mapping))
            if self.pointer % alignment:
                raise ValueError('unaligned imported host pointer')
        except BaseException:
            self.close()
            raise

    def close(self):
        if self.mapping is not None:
            self.mapping.close()
            self.mapping = None
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1


class BufferInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('size', ct.c_uint64), ('usage', ct.c_uint32), ('sharing', ct.c_uint32),
                ('count', ct.c_uint32), ('families', ct.c_void_p)]


class ImageInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('kind', ct.c_uint32), ('format', ct.c_uint32), ('extent', ct.c_uint32 * 3),
                ('levels', ct.c_uint32), ('layers', ct.c_uint32), ('samples', ct.c_uint32),
                ('tiling', ct.c_uint32), ('usage', ct.c_uint32), ('sharing', ct.c_uint32),
                ('count', ct.c_uint32), ('families', ct.c_void_p), ('layout', ct.c_uint32)]


class ImageFormatInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('format', ct.c_uint32), ('kind', ct.c_uint32), ('tiling', ct.c_uint32),
                ('usage', ct.c_uint32), ('flags', ct.c_uint32)]


class ImageFormatProperties(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('extent', ct.c_uint32 * 3), ('levels', ct.c_uint32),
                ('layers', ct.c_uint32), ('samples', ct.c_uint32), ('size', ct.c_uint64)]


class SubresourceLayout(ct.Structure):
    _fields_ = [(field, ct.c_uint64) for field in ('offset', 'size', 'row', 'array', 'depth')]


class GrallocBacking(SharedBacking):
    def __init__(self, fd, size, alignment):
        self.size = size
        self.fd = os.dup(fd)
        self.mapping = None
        try:
            self.mapping = mmap.mmap(self.fd, size)
            self.pointer = ct.addressof(ct.c_char.from_buffer(self.mapping))
            if self.pointer % alignment or size % alignment:
                raise ValueError('unaligned gralloc backing')
        except BaseException:
            self.close()
            raise


class Requirements(ct.Structure):
    _fields_ = [('size', ct.c_uint64), ('alignment', ct.c_uint64), ('types', ct.c_uint32)]


class PoolInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32), ('family', ct.c_uint32)]


class CacheInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('size', ct.c_size_t), ('initial', ct.c_void_p)]


class AllocateInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('pool', ct.c_void_p),
                ('level', ct.c_uint32), ('count', ct.c_uint32)]


class DescriptorBinding(ct.Structure):
    _fields_ = [('binding', ct.c_uint32), ('type', ct.c_uint32), ('count', ct.c_uint32),
                ('stages', ct.c_uint32), ('samplers', ct.c_void_p)]


class DescriptorLayout(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('count', ct.c_uint32), ('bindings', ct.POINTER(DescriptorBinding))]


class DescriptorPool(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p), ('flags', ct.c_uint32),
                ('max_sets', ct.c_uint32), ('count', ct.c_uint32), ('sizes', ct.c_void_p)]


class DeviceObjects:
    def __init__(self, vk, device, buffer_store=None):
        self.vk = vk
        self.device = device
        self.buffers = {}
        self.objects = {}
        self.sizes = {}
        self.backings = {}
        self.images = {}
        self.buffer_store = buffer_store
        self.image_memories = {}
        self.next_id = 0x2000

    def shared_memory_setup(self, physical, out):
        self.physical = ct.c_void_p(physical)
        class Properties2(ct.Structure):
            _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                        ('properties', property_layout())]

        host = ExternalHostProperties(1000178002)
        props = Properties2(1000059001, ct.addressof(host))
        self.vk.vkGetPhysicalDeviceProperties2.restype = None
        self.vk.vkGetPhysicalDeviceProperties2(ct.c_void_p(physical), ct.byref(props))
        self.alignment = max(mmap.PAGESIZE, host.alignment)
        if not host.alignment or self.alignment & (self.alignment - 1):
            raise ValueError('invalid host pointer alignment')
        self.vk.vkGetDeviceProcAddr.argtypes = [ct.c_void_p, ct.c_char_p]
        self.vk.vkGetDeviceProcAddr.restype = ct.c_void_p
        addr = self.vk.vkGetDeviceProcAddr(self.device, b'vkGetMemoryHostPointerPropertiesEXT')
        if not addr:
            raise ValueError('host pointer import function unavailable')
        self.host_pointer_properties = ct.CFUNCTYPE(
            ct.c_int32, ct.c_void_p, ct.c_uint32, ct.c_void_p,
            ct.POINTER(HostPointerProperties))(addr)
        print(f'shared backing import=VK_EXT_external_memory_host alignment={self.alignment}',
              file=out, flush=True)

    def destroy(self, handle):
        kind, obj = self.objects.pop(handle)
        if kind == 'Image':
            self.images.pop(handle)
        if kind == 'Memory':
            self.sizes.pop(handle)
            self.image_memories.pop(handle, None)
            destroy = self.vk.vkFreeMemory
        else:
            destroy = getattr(self.vk, 'vkDestroy' + kind)
        destroy.restype = None
        destroy(self.device, obj, None)
        if kind == 'Memory' and handle in self.backings:
            self.backings.pop(handle).close()

    def close(self):
        for handle in reversed(list(self.objects)):
            if handle not in self.sizes:
                self.destroy(handle)
        for handle in list(self.sizes):
            self.destroy(handle)
        self.vk.vkDestroyDevice.restype = None
        self.vk.vkDestroyDevice(self.device, None)

    def lookup(self, handle, kind):
        if handle not in self.objects or self.objects[handle][0] != kind:
            raise ValueError(f'unknown {kind} handle')
        return self.objects[handle][1]

    def create(self, kind, info, out, detail=''):
        obj = ct.c_void_p()
        create = getattr(self.vk, 'vkCreate' + kind)
        result = create(self.device, ct.byref(info), None, ct.byref(obj))
        handle = 0
        if result == 0:
            handle = self.next_id
            self.next_id += 1
            self.objects[handle] = (kind, obj)
        print(f'vkCreate{kind}{detail} result={result}', file=out, flush=True)
        return struct.pack('<Qi', handle, result)

    def memory(self, opcode, body, out):
        if struct.unpack_from('<Q', body) != (0x1000,):
            raise ValueError('unknown logical device')
        if opcode == 20021:
            if len(body) != 44:
                return self.import_gralloc(body, out)
            tag, chain, size, index, alloc, output = struct.unpack('<IIQIQQ', body[8:])
            charged = ((size + self.alignment - 1) // self.alignment) * self.alignment
            if (tag != 5 or chain or index not in (0, 1) or alloc or output or not 0 < size
                    or charged > (128 << 20) - sum(b.size for b in self.backings.values())):
                raise ValueError(f'unsupported allocation prefix={body[:256].hex()}')
            backing = SharedBacking(size, self.alignment)
            props = HostPointerProperties(1000178001)
            result = self.host_pointer_properties(
                self.device, 0x80, backing.pointer, ct.byref(props))
            if result or not props.types & 1:
                backing.close()
                raise ValueError(f'host pointer memory type unsupported: result={result} bits={props.types:#x}')
            imported = ImportHostPointer(1000178000, None, 0x80, backing.pointer)
            info = MemoryInfo(5, ct.addressof(imported), backing.size, 0)
            memory = ct.c_void_p()
            result = self.vk.vkAllocateMemory(self.device, ct.byref(info), None, ct.byref(memory))
            handle = 0
            if result == 0:
                handle = self.next_id
                self.next_id += 1
                self.sizes[handle] = size
                self.objects[handle] = ('Memory', memory)
                self.backings[handle] = backing
            else:
                backing.close()
            print(f'vkAllocateMemory size={size} type={index} result={result} '
                  f'shared_bytes={backing.size if result == 0 else 0}', file=out, flush=True)
            # Guest VkEncoder 0x5e318..0x5e388 always reads size:u64, mode:i32
            # after the standard handle/result. Mode -3 calls readCoherentShadowFd.
            return (struct.pack('<QiQi', handle, result, backing.size if result == 0 else 0,
                                -3 if result == 0 else 0), backing.fd if result == 0 else None)
        if opcode == 20022:
            handle, allocator = struct.unpack('<QQ', body[8:])
            if allocator or handle not in self.sizes:
                raise ValueError('unsupported free')
            self.destroy(handle)
            return b'', None
        buffer, memory, offset = struct.unpack('<QQQ', body[8:])
        if opcode == 20029:
            obj = self.lookup(buffer, 'Image')
            if self.image_memories.get(memory) != buffer or offset:
                raise ValueError('image must bind its dedicated imported gralloc memory')
            result = self.vk.vkBindImageMemory(self.device, obj, self.lookup(memory, 'Memory'),
                                             ct.c_uint64(offset))
            print(f'vkBindImageMemory image={buffer:#x} memory={memory:#x} result={result}',
                  file=out, flush=True)
            return struct.pack('<i', result), None
        obj = self.lookup(buffer, 'Buffer')
        mem = self.lookup(memory, 'Memory')
        req = Requirements()
        self.vk.vkGetBufferMemoryRequirements.restype = None
        self.vk.vkGetBufferMemoryRequirements(self.device, obj, ct.byref(req))
        if offset % req.alignment or offset + req.size > self.sizes[memory] or not req.types & 1:
            raise ValueError('invalid buffer memory binding')
        result = self.vk.vkBindBufferMemory(self.device, obj, mem, ct.c_uint64(offset))
        print(f'vkBindBufferMemory offset={offset} result={result}', file=out, flush=True)
        return struct.pack('<i', result), None

    def import_gralloc(self, body, out):
        # VkMemoryDedicatedAllocateInfo -> VkImportColorBufferGOOGLE. The
        # latter's colorBuffer is exactly GetHostColorBuffer(desc[2]).
        if (len(body) != 88 or body[8:40] != struct.pack('<I', 5) + struct.pack('>I', 32)
                + struct.pack('<II', 1000127001, 1000127001) + struct.pack('>I', 24)
                + struct.pack('<III', 1000385000, 1000385000, 0)):
            raise ValueError(f'unsupported allocation chain body={body[:256].hex()}')
        color, image, buffer, size, index, allocator, output = struct.unpack_from('<IQQQIQQ', body, 40)
        if buffer or index != 1 or allocator or output or self.buffer_store is None:
            raise ValueError('unsupported gralloc import parameters')
        if (size > (128 << 20) - sum(b.size for b in self.backings.values())
                or len(self.backings) >= 4096):
            raise ValueError('gralloc import budget exceeded')
        metadata = self.images.get(image)
        if metadata is None or not metadata['ahb'] or image in self.image_memories.values():
            raise ValueError('gralloc import requires a fresh AHB image')
        obj = self.lookup(image, 'Image')
        with self.buffer_store.lock:
            entry = self.buffer_store.buffers.get(color)
            if entry is None:
                raise ValueError('unknown gralloc color id')
            desc, fd, _, _, _ = entry
            fields = struct.unpack('<18I', desc)
            if (fields[3:7] != (metadata['width'], metadata['height'], 1, 1)
                    or size != os.fstat(fd).st_size):
                raise ValueError('gralloc image dimensions, format or size mismatch')
            backing = GrallocBacking(fd, size, self.alignment)
        try:
            subresource = (ct.c_uint32 * 3)(1, 0, 0)
            layout = SubresourceLayout()
            self.vk.vkGetImageSubresourceLayout.restype = None
            self.vk.vkGetImageSubresourceLayout(self.device, obj, subresource, ct.byref(layout))
            req = Requirements()
            self.vk.vkGetImageMemoryRequirements.restype = None
            self.vk.vkGetImageMemoryRequirements(self.device, obj, ct.byref(req))
            props = HostPointerProperties(1000178001)
            result = self.host_pointer_properties(self.device, 0x80, backing.pointer, ct.byref(props))
            if (result or not props.types & req.types & 1 or size < req.size or layout.offset
                    or layout.row != fields[10] or layout.size > size):
                raise ValueError(f'incompatible gralloc image layout: row={layout.row} '
                                 f'desc_row={fields[10]} required={req.size} allocation={size}')
            imported = ImportHostPointer(1000178000, None, 0x80, backing.pointer)
            # The guest's dedicated-image association is enforced by our
            # handle table. Host dedicated allocation would require exact
            # image req.size (02964), incompatible with aligned memfd size.
            # Creation checks the host does not require dedicated allocation.
            info = MemoryInfo(5, ct.addressof(imported), size, 0)
            memory = ct.c_void_p()
            result = self.vk.vkAllocateMemory(self.device, ct.byref(info), None, ct.byref(memory))
            if result:
                raise OSError(f'gralloc Vulkan allocation failed: {result}')
        except BaseException:
            backing.close()
            raise
        handle = self.next_id
        self.next_id += 1
        self.objects[handle] = ('Memory', memory)
        self.sizes[handle] = size
        self.backings[handle] = backing
        self.image_memories[handle] = image
        metadata['color'] = color
        print(f'vkAllocateMemory import_color={color} image={image:#x} guest_type=1 host_type=0 '
              f'bytes={size} row={layout.row} backing=same-memfd result=0', file=out, flush=True)
        # AHB imports keep their native_handle storage; no coherent shadow FD
        # is needed. The encoder explicitly accepts size=0, mode=0.
        return struct.pack('<QiQi', handle, 0, 0, 0), None

    def image(self, opcode, body, out):
        device, = struct.unpack_from('<Q', body)
        if device != 0x1000:
            raise ValueError('unknown image device')
        if opcode == 20318:
            handle, color = struct.unpack('<QI', body[8:])
            self.lookup(handle, 'Image')
            if self.images[handle].get('color') != color or handle not in self.image_memories.values():
                raise ValueError('image/color registration does not match imported backing')
            print(f'vkRegisterImageColorBufferGOOGLE image={handle:#x} color={color} verified',
                  file=out, flush=True)
            return struct.pack('<i', 0)
        if opcode == 20055:
            handle, allocator = struct.unpack('<QQ', body[8:])
            if allocator:
                raise ValueError('image allocator unsupported')
            self.lookup(handle, 'Image')
            self.destroy(handle)
            print('vkDestroyImage', file=out, flush=True)
            return b''
        if opcode == 20031:
            handle, = struct.unpack_from('<Q', body, 8)
            if len(body) != 36 or any(body[16:]):
                raise ValueError('invalid image requirements request')
            if self.images[handle]['ahb']:
                raise ValueError('AHB image requirements require a completed import')
            req = Requirements()
            self.vk.vkGetImageMemoryRequirements.restype = None
            self.vk.vkGetImageMemoryRequirements(
                self.device, self.lookup(handle, 'Image'), ct.byref(req))
            print(f'vkGetImageMemoryRequirements size={req.size} alignment={req.alignment}',
                  file=out, flush=True)
            return struct.pack('<QQI', req.size, req.alignment, 3 if req.types & 1 else 0)
        tag, = struct.unpack_from('<I', body, 8)
        chain, = struct.unpack_from('>I', body, 12)
        cursor = 16
        ahb = False
        if chain:
            extension, repeat, nested, handle_type = struct.unpack_from('<4I', body, cursor)
            if (chain != ct.sizeof(ExternalInfo) or extension != 1000072001
                    or repeat != extension or nested or handle_type != 0x400):
                raise ValueError('unsupported image external memory chain')
            ahb = True
            cursor += 16
        fields = struct.unpack_from('<13I', body, cursor)
        flags, kind, fmt, width, height, depth, levels, layers, samples, tiling, usage, sharing, count = fields
        families, layout, allocator, output = struct.unpack_from('<QIQQ', body, cursor + 52)
        if (tag != 14 or len(body) != cursor + 80 or flags & ~8 or kind != 1 or fmt != 37
                or not 0 < width <= 8192 or not 0 < height <= 8192 or depth != 1
                or levels != 1 or layers != 1 or samples != 1 or tiling != 0
                or not usage or usage & ~0x97 or sharing or count or families
                or layout or allocator or output):
            raise ValueError('unsupported image create parameters')
        # An AHB declaration does not import backing. The Linux diagnostic
        # backend declares its own host-pointer handle type and keeps the AHB
        # requirement until an explicit, verified gralloc import completes.
        if ahb:
            external_query = ExternalInfo(1000071000, None, 0x80)
            query = ImageFormatInfo(1000059004, ct.addressof(external_query),
                                    fmt, kind, 1, usage, flags)
            external_properties = ExternalProperties(1000071001)
            properties = ImageFormatProperties(1000059003, ct.addressof(external_properties))
            result = self.vk.vkGetPhysicalDeviceImageFormatProperties2(
                self.physical, ct.byref(query), ct.byref(properties))
            features, _, compatible = external_properties.flags
            if result or not features & 4 or features & 1 or not compatible & 0x80:
                raise ValueError('host image cannot import non-dedicated shared storage')
        external = ExternalInfo(1000072001, None, 0x80)
        info = ImageInfo(tag, ct.addressof(external), flags, kind, fmt,
                         (ct.c_uint32 * 3)(width, height, depth), levels, layers,
                         samples, 1 if ahb else tiling, usage, sharing, count, None, layout)
        payload = self.create('Image', info, out,
                              f' {width}x{height} format={fmt} usage={usage:#x}'
                              f' guest_ahb={ahb} backing=unbound')
        handle, result = struct.unpack('<Qi', payload)
        if result == 0:
            self.images[handle] = dict(ahb=ahb, width=width, height=height, format=fmt)
        return payload

    def command(self, opcode, body, out):
        device, tag, chain = struct.unpack_from('<QII', body)
        if device != 0x1000 or chain:
            raise ValueError(f'invalid command device or chain opcode={opcode} body={body[:256].hex()}')
        if opcode == 20051 and body[16:] == bytes(8):
            self.lookup(tag, 'Buffer')
            self.destroy(tag)
            print('vkDestroyBuffer', file=out, flush=True)
            return b''
        if opcode == 20050:
            flags, size, usage, sharing, count, families, allocator, output = struct.unpack_from('<IQIIIQQQ', body, 16)
            if (tag != 12 or flags or sharing or count or families or allocator or output
                    or not 0 < size or len(body) != 64):
                raise ValueError(f'unsupported buffer body={body[:256].hex()}')
            # This endpoint has a strict 256 MiB per-buffer diagnostic bound.
            # Return Vulkan's ordinary out-of-device-memory result for a
            # well-formed request beyond it so the guest can handle the failed
            # optional allocation and continue using the same stream.
            if size > 1 << 28:
                print(f'vkCreateBuffer size={size} usage={usage:#x} '
                      'result=-2 reason=diagnostic_limit', file=out, flush=True)
                return struct.pack('<Qi', 0, -2)
            # Imported memory must match the external handle types declared at
            # buffer creation (VUID-vkBindBufferMemory-memory-02985).
            external = ExternalInfo(1000072000, None, 0x80)
            info = BufferInfo(12, ct.addressof(external), flags, size, usage, sharing, count, None)
            return self.create('Buffer', info, out, f' size={size} usage={usage:#x}')
        if opcode == 20030 and len(body) == 36:
            req = Requirements()
            self.vk.vkGetBufferMemoryRequirements.restype = None
            self.vk.vkGetBufferMemoryRequirements(self.device, self.lookup(tag, 'Buffer'), ct.byref(req))
            print(f'vkGetBufferMemoryRequirements size={req.size} alignment={req.alignment}', file=out, flush=True)
            return struct.pack('<QQI', req.size, req.alignment, 3 if req.types & 1 else 0)
        if opcode == 20061:
            if tag != 17 or body[16:] != bytes(28):
                raise ValueError('only empty pipeline caches supported')
            return self.create('PipelineCache', CacheInfo(17), out)
        if opcode == 20072:
            flags, count = struct.unpack_from('<II', body, 16)
            if tag != 32 or flags or count > 64 or len(body) != 40 + count * 24 or any(body[-16:]):
                raise ValueError('unsupported descriptor layout')
            bindings = (DescriptorBinding * count)()
            for i in range(count):
                binding, typ, num, stages, samplers = struct.unpack_from('<4IQ', body, 24 + 24 * i)
                if samplers or typ > 10 or not 0 < num <= 4096 or binding > 4096:
                    raise ValueError('invalid descriptor binding')
                bindings[i] = DescriptorBinding(binding, typ, num, stages, None)
            info = DescriptorLayout(32, None, 0, count, bindings)
            return self.create('DescriptorSetLayout', info, out, f' bindings={count}')
        if opcode == 20074:
            flags, sets, count = struct.unpack_from('<III', body, 16)
            if (tag != 33 or flags & ~1 or not 0 < sets <= 4096 or count > 64
                    or len(body) != 44 + 8 * count or any(body[-16:])):
                raise ValueError('unsupported descriptor pool')
            sizes = (ct.c_uint32 * (count * 2)).from_buffer_copy(body, 28)
            if any(t > 10 for t in sizes[::2]) or any(not 0 < n <= 65536 for n in sizes[1::2]):
                raise ValueError('invalid descriptor sizes')
            info = DescriptorPool(33, None, flags, sets, count, ct.addressof(sizes))
            return self.create('DescriptorPool', info, out, f' sets={sets}')
        if opcode == 20085:
            flags, family, allocator, output = struct.unpack_from('<IIQQ', body, 16)
            if tag != 39 or family or allocator or output or flags & ~3 or len(body) != 40:
                raise ValueError('unsupported command pool parameters')
            info = PoolInfo(39, None, flags, family)
            return self.create('CommandPool', info, out, f' flags={flags}')
        if opcode != 20088:
            raise ValueError('invalid device request')
        pool, level, count = struct.unpack_from('<QII', body, 16)
        if (tag != 40 or level > 1 or not 1 <= count <= 256
                or len(body) != 32 + 8 * count):
            raise ValueError('invalid command buffer allocation')
        info = AllocateInfo(40, None, self.lookup(pool, 'CommandPool'), level, count)
        buffers = (ct.c_void_p * count)()
        result = self.vk.vkAllocateCommandBuffers(self.device, ct.byref(info), buffers)
        ids = [0] * count
        if result == 0:
            for index, buffer in enumerate(buffers):
                ids[index] = self.next_id
                self.buffers[self.next_id] = (pool, ct.c_void_p(buffer))
                self.next_id += 1
        print(f'vkAllocateCommandBuffers level={level} count={count} result={result}', file=out, flush=True)
        return struct.pack(f'<{count}Qi', *ids, result)


def inspect_stream(conn, out, vk, version, extensions, instance, objects):
    device = objects.device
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
    for _ in range(4096):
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
            # SurfaceFlinger may spend seconds initializing Binder/HWC between
            # Vulkan calls. gfx_capture shuts down this socket at trace end.
            conn.settimeout(None)
            print('rcSetPuid matches handshake', file=out, flush=True)
            continue
        if bound and opcode in (20013, 20014) and length >= 32:
            available = extensions
            label = 'Instance'
            if opcode == 20014:
                handle, = struct.unpack_from('<Q', body)
                if not 2 <= handle < len(devices) + 2:
                    raise ValueError('unknown physical device')
                available = enumerate_extensions(vk.vkEnumerateDeviceExtensionProperties, devices[handle - 2])
                body = body[8:]
                label = 'Device'
            # Null layer string, two big-endian pointer markers, LE scalar.
            # Markers are opaque guest values and never host addresses.
            layer, count_ptr, capacity, props_ptr = struct.unpack_from('>IQ4sQ', body)
            capacity, = struct.unpack('<I', capacity)
            expected = 32 + (capacity * 260 if props_ptr else 0)
            if not layer and count_ptr and capacity <= 4096 and len(body) + 8 == expected:
                count = min(capacity, len(available)) if props_ptr else len(available)
                result = 5 if count < len(available) else 0  # VK_INCOMPLETE or VK_SUCCESS
                props = b''.join(available[:count]) if props_ptr else b''
                conn.sendall(body[4:12] + struct.pack('<I', count) + body[16:24] + props + struct.pack('<i', result))
                print(f'vkEnumerate{label}ExtensionProperties count={count} capacity={capacity} '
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
        if opcode in (20003, 20004, 20006, 20007, 20008, 20148, 20162, 20215, 20198, 20199):
            handle, = struct.unpack_from('<Q', body)
            if not 2 <= handle < len(devices) + 2:
                raise ValueError('unknown physical device')
            payload, detail = physical_query(vk, ct.c_void_p(devices[handle - 2]), opcode, body[8:])
            conn.sendall(payload)
            print(detail, file=out, flush=True)
            continue
        if opcode == 20011 and not device.value:
            handle, = struct.unpack_from('<Q', body)
            if not 2 <= handle < len(devices) + 2:
                raise ValueError('unknown physical device')
            result = create_device(vk, devices[handle-2], body[8:], device, out)
            if result == 0:
                objects.shared_memory_setup(devices[handle-2], out)
            conn.sendall(struct.pack('<Qi', 0x1000 if result == 0 else 0, result))
            continue
        if device.value and opcode == 20017 and body == struct.pack('<QIIQ', 0x1000, 0, 0, 0):
            queue = ct.c_void_p()
            vk.vkGetDeviceQueue.restype = None
            vk.vkGetDeviceQueue(device, 0, 0, ct.byref(queue))
            if not queue.value:
                raise ValueError('no device queue')
            conn.sendall(struct.pack('<Q', 0x1001))
            print('vkGetDeviceQueue family=0 index=0', file=out, flush=True)
            continue
        if device.value and opcode in (20021, 20022, 20028, 20029):
            payload, fd = objects.memory(opcode, body, out)
            conn.sendall(payload)
            if fd is not None:
                # Keep ancillary data on its own message so preceding recv()
                # calls cannot consume and discard the fd. Guest validates
                # TWYISM01, exactly one CLOEXEC fd, and fstat size == trailer.
                sent = conn.sendmsg([b'TWYISM01'],
                                    [(socket.SOL_SOCKET, socket.SCM_RIGHTS, struct.pack('i', fd))])
                if sent != 8:
                    raise OSError('incomplete shared backing fd marker')
                print('shared backing fd sent marker=TWYISM01', file=out, flush=True)
            continue
        if device.value and opcode in (20031, 20054, 20055, 20318):
            conn.sendall(objects.image(opcode, body, out))
            continue
        if device.value and opcode in (20030, 20050, 20051, 20061, 20072, 20074, 20085, 20088):
            conn.sendall(objects.command(opcode, body, out))
            continue
        print(f'unhandled opcode={opcode} length={length} prefix={body[:256].hex()}', file=out, flush=True)
        return


@contextmanager
def gfx_capture(cmd, tmp, capture, buffer_store=None):
    vk, version, extensions = instance_info()
    path = tmp + '/gfxstream-vulkan'
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server, (capture / 'gfxstream').open('x') as out:
        server.bind(path)
        server.listen(8)
        server.settimeout(0.1)
        cmd.extend(['--ro-bind', path, '/gfxstream-vulkan'])
        stop = threading.Event()
        active = []

        def serve():
            while not stop.is_set():
                try:
                    conn, _ = server.accept()
                except socket.timeout:
                    continue
                with conn:
                    active.append(conn)
                    if stop.is_set():
                        active.remove(conn)
                        break
                    instance = ct.c_void_p()
                    objects = DeviceObjects(vk, ct.c_void_p(), buffer_store)
                    try:
                        inspect_stream(conn, out, vk, version, extensions, instance, objects)
                    except (OSError, EOFError, ValueError, struct.error) as exc:
                        print('stream ended', exc, file=out, flush=True)
                    finally:
                        active.remove(conn)
                        if objects.device.value:
                            objects.close()
                        if instance.value:
                            vk.vkDestroyInstance(instance, None)

        thread = threading.Thread(target=serve)
        thread.start()
        try:
            yield
        finally:
            stop.set()
            for conn in active[:]:
                try:
                    conn.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
            thread.join()

#!/usr/bin/env python3
"""Debian integration check: SCM_RIGHTS memory is the actual Vulkan storage."""
import ctypes as ct
import socket
import struct
import subprocess
import sys

import qemu_gfxstream as gfx


class BeginInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('flags', ct.c_uint32), ('inheritance', ct.c_void_p)]


class SubmitInfo(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('wait_count', ct.c_uint32), ('waits', ct.c_void_p),
                ('stages', ct.c_void_p), ('count', ct.c_uint32),
                ('commands', ct.POINTER(ct.c_void_p)),
                ('signal_count', ct.c_uint32), ('signals', ct.c_void_p)]


class MemoryBarrier(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('source', ct.c_uint32), ('destination', ct.c_uint32)]


CHILD = r'''
import mmap, os, socket, struct, sys
with socket.socket(fileno=int(sys.argv[1])) as channel:
    channel.settimeout(5)
    marker, ancillary, flags, _ = channel.recvmsg(8, socket.CMSG_SPACE(4), socket.MSG_CMSG_CLOEXEC)
    assert marker == b'TWYISM01' and not flags & (socket.MSG_TRUNC | socket.MSG_CTRUNC)
    assert len(ancillary) == 1 and ancillary[0][:2] == (socket.SOL_SOCKET, socket.SCM_RIGHTS)
    fd, = struct.unpack('i', ancillary[0][2])
    assert not os.get_inheritable(fd)
    with mmap.mmap(fd, os.fstat(fd).st_size) as shared:
        os.close(fd)
        shared[:4] = struct.pack('<I', 0xb13dcafe)
        channel.sendall(b'W')
        assert channel.recv(1) == b'G'
        assert struct.unpack_from('<I', shared)[0] == 0x13b00f55
        channel.sendall(b'P')
'''


def success(result):
    if result != 0:
        raise RuntimeError(f'Vulkan result {result}')


def main():
    vk, _, _ = gfx.instance_info()
    instance = ct.c_void_p()
    app = gfx.ApplicationInfo(0, None, b'shared-memory-check', 0, None, 0, 0x401000)
    info = gfx.InstanceInfo(1, None, 0, ct.pointer(app), 0, None, 0, None)
    success(vk.vkCreateInstance(ct.byref(info), None, ct.byref(instance)))
    objects = gfx.DeviceObjects(vk, ct.c_void_p())
    try:
        count = ct.c_uint32(1)
        physical = ct.c_void_p()
        success(vk.vkEnumeratePhysicalDevices(instance, ct.byref(count), ct.byref(physical)))
        priority = ct.c_float(1)
        queue_info = gfx.QueueInfo(2, None, 0, 0, 1, ct.pointer(priority))
        extensions = (ct.c_char_p * 1)(b'VK_EXT_external_memory_host')
        info = gfx.DeviceInfo(3, None, 0, 1, ct.pointer(queue_info), 0, None, 1, extensions, None)
        vk.vkCreateDevice.argtypes = [ct.c_void_p, ct.POINTER(gfx.DeviceInfo), ct.c_void_p,
                                     ct.POINTER(ct.c_void_p)]
        success(vk.vkCreateDevice(physical, ct.byref(info), None, ct.byref(objects.device)))
        objects.shared_memory_setup(physical.value, sys.stdout)
        # Use the endpoint's decoding/allocation/binding paths, then submit an
        # actual Vulkan transfer and check its bytes from a second process.
        packet = struct.pack('<QIIIQIIIQQQ', 0x1000, 12, 0, 0, 16, 2, 0, 0, 0, 0, 0)
        buffer, result = struct.unpack('<Qi', objects.command(20050, packet, sys.stdout))
        success(result)
        packet = struct.pack('<QIIQIQQ', 0x1000, 5, 0, 16, 0, 0, 0)
        payload, fd = objects.memory(20021, packet, sys.stdout)
        memory, result, size, mode = struct.unpack('<QiQi', payload)
        success(result)
        if mode != -3 or size < 16 or fd is None:
            raise RuntimeError('missing shared memory descriptor')
        payload, _ = objects.memory(20028, struct.pack('<QQQQ', 0x1000, buffer, memory, 0), sys.stdout)
        success(struct.unpack('<i', payload)[0])
        host_memory = objects.lookup(memory, 'Memory')
        mapped = ct.c_void_p()
        success(vk.vkMapMemory(objects.device, host_memory, ct.c_uint64(0), ct.c_uint64(16),
                              0, ct.byref(mapped)))
        try:
            parent, child = socket.socketpair()
            with parent, child:
                parent.settimeout(5)
                process = subprocess.Popen([sys.executable, '-c', CHILD, str(child.fileno())],
                                           pass_fds=[child.fileno()])
                child.close()
                try:
                    parent.sendmsg([b'TWYISM01'],
                                   [(socket.SOL_SOCKET, socket.SCM_RIGHTS, struct.pack('i', fd))])
                    if parent.recv(1) != b'W' or ct.c_uint32.from_address(mapped.value).value != 0xb13dcafe:
                        raise RuntimeError('child writes did not reach Vulkan memory')
                    print('PASS child mmap write -> vkMapMemory read: b13dcafe')
                    pool_reply = objects.create('CommandPool', gfx.PoolInfo(39), sys.stdout)
                    pool, result = struct.unpack('<Qi', pool_reply)
                    success(result)
                    allocation = gfx.AllocateInfo(40, None, objects.lookup(pool, 'CommandPool'), 0, 1)
                    command = ct.c_void_p()
                    success(vk.vkAllocateCommandBuffers(objects.device, ct.byref(allocation), ct.byref(command)))
                    success(vk.vkBeginCommandBuffer(command, ct.byref(BeginInfo(42))))
                    vk.vkCmdFillBuffer.restype = None
                    vk.vkCmdFillBuffer(command, objects.lookup(buffer, 'Buffer'),
                                       ct.c_uint64(0), ct.c_uint64(16), ct.c_uint32(0x13b00f55))
                    barrier = MemoryBarrier(46, None, 0x1000, 0x2000)
                    vk.vkCmdPipelineBarrier.restype = None
                    vk.vkCmdPipelineBarrier(command, 0x1000, 0x4000, 0,
                                            1, ct.byref(barrier), 0, None, 0, None)
                    success(vk.vkEndCommandBuffer(command))
                    queue = ct.c_void_p()
                    vk.vkGetDeviceQueue.restype = None
                    vk.vkGetDeviceQueue(objects.device, 0, 0, ct.byref(queue))
                    submit = SubmitInfo(4, None, 0, None, None, 1, ct.pointer(command), 0, None)
                    success(vk.vkQueueSubmit(queue, 1, ct.byref(submit), None))
                    success(vk.vkQueueWaitIdle(queue))
                    parent.sendall(b'G')
                    if parent.recv(1) != b'P':
                        raise RuntimeError('Vulkan transfer did not reach child mmap')
                    if process.wait(timeout=5):
                        raise RuntimeError('shared memory child failed')
                    print('PASS vkCmdFillBuffer -> child mmap read: 13b00f55')
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()
        finally:
            vk.vkUnmapMemory.restype = None
            vk.vkUnmapMemory(objects.device, host_memory)
    finally:
        if objects.device.value:
            objects.close()
        vk.vkDestroyInstance(instance, None)


if __name__ == '__main__':
    main()

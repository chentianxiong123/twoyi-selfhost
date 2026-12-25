#!/usr/bin/env python3
"""Debian integration check: gralloc FD -> Vulkan image -> second process."""
import ctypes as ct
import errno
import io
import mmap
import os
import socket
import struct
import subprocess
import sys
import threading

import qemu_gfxstream as gfx
import qemu_gralloc as gralloc
from check_qemu_shared_memory import BeginInfo, SubmitInfo, success


class ImageBarrier(ct.Structure):
    _fields_ = [('tag', ct.c_uint32), ('next', ct.c_void_p),
                ('source', ct.c_uint32), ('destination', ct.c_uint32),
                ('old', ct.c_uint32), ('new', ct.c_uint32),
                ('src_family', ct.c_uint32), ('dst_family', ct.c_uint32),
                ('image', ct.c_void_p), ('range', ct.c_uint32 * 5)]


def call(channel, opcode, sequence, payload=b'', fd=None):
    channel.sendall(gralloc.HEADER.pack(gralloc.MAGIC, 1, opcode, len(payload),
                                        sequence, 0, int(fd is not None)) + payload)
    if fd is not None:
        assert channel.sendmsg([gralloc.FD_MARKER], [(socket.SOL_SOCKET, socket.SCM_RIGHTS,
                                                     struct.pack('i', fd))]) == 8
    header, _ = gralloc.receive(channel, 32)
    magic, version, response, size, received_sequence, status, count = gralloc.HEADER.unpack(header)
    assert (magic, version, response, received_sequence) == (gralloc.MAGIC, 1, opcode | 0x80000000, sequence)
    payload, _ = gralloc.receive(channel, size)
    result_fd = None
    if count:
        assert count == 1
        marker, result_fd = gralloc.receive(channel, 8, want_fd=True)
        assert marker == gralloc.FD_MARKER
    return status, payload, result_fd


def hello(channel):
    status, payload, fd = call(channel, 1, 1, struct.pack('<QQ', os.getpid(), 31))
    assert status == 0 and fd is None and struct.unpack('<4I', payload) == (31, 1, 72, 16384)


def child(channel_fd, control_fd, backing_fd, desc_hex):
    desc = bytes.fromhex(desc_hex)
    values = gralloc.DESC.unpack(desc)
    with socket.socket(fileno=channel_fd) as channel, socket.socket(fileno=control_fd) as control:
        channel.settimeout(10)
        control.settimeout(10)
        hello(channel)
        status, token, fd = call(channel, 3, 2, desc, backing_fd)
        assert status == 0 and fd is None and struct.unpack('<Q', token)[0]
        with mmap.mmap(backing_fd, os.fstat(backing_fd).st_size) as shared:
            os.close(backing_fd)
            shared[:4] = struct.pack('<I', 0xb13dcafe)
            control.sendall(b'W')
            assert control.recv(1) == b'G'
            for y in range(values[4]):
                for x in range(values[3]):
                    offset = y * values[10] + x * 4
                    assert shared[offset:offset + 4] == b'\xff\x00\xff\xff'
            control.sendall(b'P')
        assert call(channel, 4, 3, token) == (0, b'', None)
        assert call(channel, 4, 4, token) == (-errno.EINVAL, b'', None)
        assert call(channel, 5, 5, bytes(32)) == (-errno.ENOTSUP, b'', None)


def main():
    store = gralloc.BufferStore()
    out = io.StringIO()
    channels = []
    workers = []
    errors = []

    def client(server):
        with server:
            try:
                gralloc.serve_client(server, store, out)
            except EOFError:
                pass
            except BaseException as exc:
                errors.append(exc)

    def connect():
        channel, server = socket.socketpair()
        channel.settimeout(10)
        worker = threading.Thread(target=client, args=(server,))
        worker.start()
        workers.append(worker)
        channels.append(channel)
        return channel

    vk, _, _ = gfx.instance_info()
    instance = ct.c_void_p()
    objects = gfx.DeviceObjects(vk, ct.c_void_p(), store)
    fd = None
    process = None
    try:
        channel = connect()
        hello(channel)
        status, desc, fd = call(channel, 2, 2, struct.pack('<6I', 17, 3, 1, 1, 0x300, 0))
        assert status == 0 and fd is not None and not os.get_inheritable(fd)
        values = gralloc.DESC.unpack(desc)
        assert values[9] == 32 and values[10] == 128 and os.fstat(fd).st_size == 16384
        wrong = os.memfd_create('wrong-backing', os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
        try:
            os.ftruncate(wrong, 16384)
            assert call(channel, 3, 3, desc, wrong) == (-errno.EINVAL, b'', None)
        finally:
            os.close(wrong)
        print('PASS buffer allocation/SCM_RIGHTS/CLOEXEC; unrelated backing rejected')
        app = gfx.ApplicationInfo(0, None, b'gralloc-image-check', 0, None, 0, 0x401000)
        info = gfx.InstanceInfo(1, None, 0, ct.pointer(app), 0, None, 0, None)
        success(vk.vkCreateInstance(ct.byref(info), None, ct.byref(instance)))
        count = ct.c_uint32(1)
        physical = ct.c_void_p()
        success(vk.vkEnumeratePhysicalDevices(instance, ct.byref(count), ct.byref(physical)))
        queue_info = gfx.QueueInfo(2, None, 0, 0, 1, ct.pointer(ct.c_float(1)))
        extensions = (ct.c_char_p * 1)(b'VK_EXT_external_memory_host')
        info = gfx.DeviceInfo(3, None, 0, 1, ct.pointer(queue_info), 0, None, 1, extensions, None)
        vk.vkCreateDevice.argtypes = [ct.c_void_p, ct.POINTER(gfx.DeviceInfo), ct.c_void_p, ct.POINTER(ct.c_void_p)]
        success(vk.vkCreateDevice(physical, ct.byref(info), None, ct.byref(objects.device)))
        objects.shared_memory_setup(physical.value, sys.stdout)
        packet = (struct.pack('<QI', 0x1000, 14) + struct.pack('>I', 24)
                  + struct.pack('<4I', 1000072001, 1000072001, 0, 0x400)
                  + struct.pack('<13I', 8, 1, 37, 17, 3, 1, 1, 1, 1, 0, 3, 0, 0)
                  + struct.pack('<QIQQ', 0, 0, 0, 0))
        image, result = struct.unpack('<Qi', objects.image(20054, packet, sys.stdout))
        success(result)
        packet = (struct.pack('<QI', 0x1000, 5) + struct.pack('>I', 32)
                  + struct.pack('<II', 1000127001, 1000127001) + struct.pack('>I', 24)
                  + struct.pack('<4I', 1000385000, 1000385000, 0, values[2])
                  + struct.pack('<QQQIQQ', image, 0, 16384, 1, 0, 0))
        payload, response_fd = objects.memory(20021, packet, sys.stdout)
        memory, result, size, mode = struct.unpack('<QiQi', payload)
        success(result)
        assert size == mode == 0 and response_fd is None
        payload, _ = objects.memory(20029, struct.pack('<QQQQ', 0x1000, image, memory, 0), sys.stdout)
        success(struct.unpack('<i', payload)[0])
        success(struct.unpack('<i', objects.image(20318, struct.pack('<QQI', 0x1000, image, values[2]), sys.stdout))[0])
        parent, control = socket.socketpair()
        peer = connect()
        with parent, control:
            parent.settimeout(10)
            process = subprocess.Popen([sys.executable, __file__, '--child', str(peer.fileno()),
                                        str(control.fileno()), str(fd), desc.hex()],
                                       pass_fds=[peer.fileno(), control.fileno(), fd])
            peer.close()
            control.close()
            assert parent.recv(1) == b'W'
            mapped = ct.c_void_p()
            success(vk.vkMapMemory(objects.device, objects.lookup(memory, 'Memory'), ct.c_uint64(0),
                                  ct.c_uint64(16384), 0, ct.byref(mapped)))
            try:
                assert ct.c_uint32.from_address(mapped.value).value == 0xb13dcafe
                print('PASS registered child mmap write -> imported image memory read: b13dcafe')
            finally:
                vk.vkUnmapMemory.restype = None
                vk.vkUnmapMemory(objects.device, objects.lookup(memory, 'Memory'))
            pool, result = struct.unpack('<Qi', objects.create('CommandPool', gfx.PoolInfo(39), sys.stdout))
            success(result)
            allocation = gfx.AllocateInfo(40, None, objects.lookup(pool, 'CommandPool'), 0, 1)
            command = ct.c_void_p()
            success(vk.vkAllocateCommandBuffers(objects.device, ct.byref(allocation), ct.byref(command)))
            success(vk.vkBeginCommandBuffer(command, ct.byref(BeginInfo(42))))
            region = (ct.c_uint32 * 5)(1, 0, 1, 0, 1)
            image_obj = objects.lookup(image, 'Image')
            barrier = ImageBarrier(45, None, 0, 0x1000, 0, 1, 0xffffffff, 0xffffffff, image_obj, region)
            vk.vkCmdPipelineBarrier.restype = None
            vk.vkCmdPipelineBarrier(command, 1, 0x1000, 0, 0, None, 0, None, 1, ct.byref(barrier))
            vk.vkCmdClearColorImage.restype = None
            vk.vkCmdClearColorImage(command, image_obj, 1, (ct.c_float * 4)(1, 0, 1, 1), 1, region)
            barrier = ImageBarrier(45, None, 0x1000, 0x2000, 1, 1, 0xffffffff, 0xffffffff, image_obj, region)
            vk.vkCmdPipelineBarrier(command, 0x1000, 0x4000, 0, 0, None, 0, None, 1, ct.byref(barrier))
            success(vk.vkEndCommandBuffer(command))
            queue = ct.c_void_p()
            vk.vkGetDeviceQueue.restype = None
            vk.vkGetDeviceQueue(objects.device, 0, 0, ct.byref(queue))
            submit = SubmitInfo(4, None, 0, None, None, 1, ct.pointer(command), 0, None)
            success(vk.vkQueueSubmit(queue, 1, ct.byref(submit), None))
            success(vk.vkQueueWaitIdle(queue))
            parent.sendall(b'G')
            assert parent.recv(1) == b'P' and process.wait(timeout=10) == 0
            print('PASS vkCmdClearColorImage -> registered child: 51 RGBA pixels ff00ffff, row=128')
            print('PASS release, duplicate release rejection, unsupported lock rejection')
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait()
        for channel in channels:
            channel.close()
        for worker in workers:
            worker.join(timeout=10)
            assert not worker.is_alive()
        if objects.device.value:
            objects.close()
        if instance.value:
            vk.vkDestroyInstance(instance, None)
        if fd is not None:
            os.close(fd)
        store.close()
        assert not store.buffers and store.used == 0 and not errors, errors
    print('PASS Vulkan destroyed before gralloc backing cleanup')


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--child':
        child(*map(int, sys.argv[2:5]), sys.argv[5])
    else:
        main()

"""Cross-check the service directory against launcher roles and independent transactions."""
import re


def check_hwregistry(journal, logs, *, public=True):
    directory, observer = logs['1.log'], logs['7.log']
    roles = {int(role): (pid, exe) for role, pid, exe in
             re.findall(r'^role=(\d+) pid=(\d+) (\S+)$', journal, re.M)}
    if set(roles) != set(range(9)) or roles[1][1] != 'system/bin/container-hwregistry':
        raise RuntimeError('Missing self-hosted HIDL directory or incomplete launcher roles')
    transport = 'public-userspace-v1' if public else 'compatibility'
    if 'binder transport=' + transport not in journal.splitlines():
        raise RuntimeError('Missing selected Binder transport: ' + transport)
    for role in range(1, 8):
        marker = f'ContainerBinder: AOSP HIDL 33 connected pid={roles[role][0]}'
        if (marker in logs[f'{role}.log'].splitlines()) != public:
            raise RuntimeError(f'Unexpected HIDL driver for role {role}, public={public}')
    # The vendor and platform builds have the same SONAME. A vendor
    # connection alone cannot establish which library started SystemServer.
    for role in (0, 5, 6, 7):
        marker = f'ContainerBinder: AOSP Binder 33 connected pid={roles[role][0]} driver=/dev/binder'
        if (marker in logs[f'{role}.log'].splitlines()) != public:
            raise RuntimeError(f'Unexpected platform Binder for role {role}, public={public}')
    server = roles[5][0]
    if f'Registry: add permission pid={server} expected={server} uid=1000' not in logs['0.log'].splitlines():
        raise RuntimeError('SystemServer did not publish the guest permission service with UID 1000')
    children = set(re.findall(r'^GuestZygote: child pid=(\d+) ', logs['8.log'], re.M))
    connected = set(re.findall(r'^ContainerBinder: AOSP Binder 33 connected pid=(\d+) driver=/dev/binder$',
                               logs['8.log'], re.M))
    if (public and not children.intersection(connected)) or (not public and connected):
        raise RuntimeError(f'Unexpected Zygote child Binder, public={public}')
    vendor = f'ContainerBinder: AOSP Binder 33 connected pid={roles[3][0]} driver=/dev/vndbinder'
    if (vendor in logs['3.log'].splitlines()) != public:
        raise RuntimeError(f'Unexpected Composer vendor Binder, public={public}')
    required = {
        'android.hardware.graphics.allocator@2.0::IAllocator': 2,
        'android.hardware.graphics.composer@2.1::IComposer': 3,
        'android.hardware.configstore@1.0::ISurfaceFlingerConfigs': 4,
        'android.hardware.configstore@1.1::ISurfaceFlingerConfigs': 4,
        'android.hardware.sensors@1.0::ISensors': 5,
        'android.frameworks.sensorservice@1.0::ISensorManager': 5,
    }
    lines = directory.splitlines()
    for fq, role in required.items():
        if f'HWRegistry: registered {fq}/default pid={roles[role][0]}' not in lines:
            raise RuntimeError('Missing HIDL publication by expected role: ' + fq)
    if ('ContainerConfig: portrait SDR, separate allocator' not in logs['4.log'].splitlines() or
            'query display config portrait=1 hdr=0 allocator=separate' not in observer.splitlines()):
        raise RuntimeError('Guest display configuration transaction failed')
    if (f'HWRegistry: denied publisher pid={roles[7][0]}' not in lines or
            'query HIDL configstore inherited=ok mapper=passthrough absent=empty publisher=denied ping=ok notification=ok'
            not in observer.splitlines()):
        raise RuntimeError('HIDL permission, transport, inheritance or notification check failed')

"""Build Android 13 InputReader for a guest with no physical input devices."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import subprocess
import sys
import tempfile

import runtime33
import native_link_inputs

HERE = Path(__file__).resolve().parent
APP = HERE.parents[1]
sys.path.insert(0, str(APP / 'binder'))
from build_platform import INC, NDK, unpack


def build(root, work):
    sdk = runtime33.prepare() / 'system/lib64'
    unpack(work, ('services/inputflinger/', 'include/input/', 'include/ftl/'))
    flinger = work / 'services/inputflinger'
    reader = flinger / 'reader'
    # Only the virtual keyboard reaches InputReader. MotionEvents enter via
    # InputManager, so don't instantiate any physical device mappers.
    device = reader / 'InputDevice.cpp'
    text = device.read_text()
    for start, end in [('Switch-like devices.', 'Keyboard-like devices.'),
                       ('Cursor-like devices.', 'insert the context into the devices set')]:
        text = text[:text.index('    // ' + start)] + text[text.index('    // ' + end):]
    device.write_text(text)
    # PeripheralController's dump labels are the sole BatteryService dependency.
    battery = work / 'include/batteryservice/BatteryService.h'
    battery.parent.mkdir()
    battery.write_text('enum { BATTERY_STATUS_UNKNOWN=1, BATTERY_STATUS_CHARGING=2, '
                       'BATTERY_STATUS_DISCHARGING=3, BATTERY_STATUS_NOT_CHARGING=4, BATTERY_STATUS_FULL=5 };\n')
    sources = [reader / f for f in ('InputReader.cpp', 'InputDevice.cpp', 'mapper/InputMapper.cpp',
                                   'mapper/KeyboardInputMapper.cpp', 'controller/PeripheralController.cpp')]
    sources.append(HERE / 'server/virtual_hub.cpp')
    cc = NDK / 'toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++'
    flags = ['-std=c++20', '-O2', '-DNDEBUG', '-fPIC', '-fno-exceptions', '-fno-rtti', '-nostdlib++',
             '-D__ndk1=__1', '-DPAGE_SIZE=4096', '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()',
             '-DFMT_HEADER_ONLY', '-include', 'algorithm', '-include', 'limits',
             '-ffile-prefix-map=' + str(work) + '=frameworks/native', '-ffile-prefix-map=' + str(HERE) + '=container']
    includes = [work / 'include', flinger / 'include', reader / 'include', reader / 'mapper',
                reader / 'mapper/accumulator', reader / 'controller']
    includes += [INC / path for path in (
        'generated-headers/frameworks/native/libs/gui/libgui/android_vendor.33_arm64_armv8-a_shared/gen/aidl',
        'generated-headers/frameworks/native/libs/binder/libbinder/android_vendor.33_arm64_armv8-a_shared/gen/aidl',
        'external/fmtlib/include', 'system/core/libutils/include', 'system/core/libcutils/include',
        'system/core/libsystem/include', 'system/libbase/include', 'system/logging/liblog/include_vndk',
        'frameworks/native/libs/binder/ndk/include_cpp')]
    includes += [INC / 'frameworks/native/libs' / name / 'include' for name in
                 ('binder', 'gui', 'ui', 'math', 'nativebase', 'nativewindow', 'arect')]
    for path in includes:
        flags.extend(['-isystem', path])

    def compile_one(source):
        obj = work / (source.stem + '.o')
        subprocess.run([cc, *flags, '-c', source, '-o', obj], check=True)
        return obj

    with ThreadPoolExecutor(2) as pool:
        objects = list(pool.map(compile_one, sources))
    exports = work / 'exports.map'
    exports.write_text('{ global: _ZN7android17createInputReader*; local: *; };\n')
    lib = work / 'libinputreader.so'
    subprocess.run([cc, '-shared', '-nostdlib++', '-Wl,-z,defs', '-Wl,-soname,libinputreader.so', '-Wl,-s',
                    '-Wl,--version-script=' + str(exports), *objects, '-L', sdk, '-linputflinger_base', '-linput',
                    '-L', root / 'system/lib64', '-lbase', '-lcutils', '-lutils', '-llog', '-lui', '-lc++',
                    '-o', lib], check=True)
    def symbols(path, kind):
        return {line.split()[-1] for line in subprocess.check_output(['nm', '-D', kind, path], text=True).splitlines()}
    factory = {s for s in symbols(sdk / 'libinputflinger.so', '--undefined-only') if 'createInputReader' in s}
    if len(factory) != 1 or symbols(lib, '--defined-only') != factory:
        raise SystemExit('InputReader factory ABI mismatch')
    print('AOSP InputReader 33:', runtime33.digest(lib))
    lib.replace(APP / 'out' / lib.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('legacy_root', nargs='?', help='deprecated; ignored, public link inputs are always used')
    args = parser.parse_args()
    if args.legacy_root is not None:
        print('Ignoring legacy sample root; using pinned public link inputs', file=sys.stderr)
    root = native_link_inputs.prepare()
    (APP / 'out').mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=APP / 'out') as tmp:
        build(root, Path(tmp))

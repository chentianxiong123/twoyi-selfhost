"""Build only AOSP Android 13 platform libbinder against pinned public libraries."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import argparse

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / 'out/binder'
CACHE = Path(os.environ.get('XDG_CACHE_HOME') or Path.home() / '.cache') / 'android-container'
TAG = 'android-13.0.0_r1'  # frameworks/native 583dd3a83a7a969dd765b41c494468145bd1b4d9
DIGEST = 'c821e65cc51cfe34eab0a16f87ed9754f2539826b3f9cbf3ec0f1aeffa1ca6e7'
SDK = Path(os.environ.get('ANDROID_HOME', '/usr/local/android-sdk'))
NDK = Path(os.environ.get('ANDROID_NDK_HOME', SDK / 'ndk/28.2.13676358'))
INC = CACHE / 'vndk33/arm64/include'
sys.path.insert(0, str(HERE.parent / 'tests/local_sf'))
import native_link_inputs


def unpack(work, prefixes=('libs/binder/',)):
    archive = CACHE / 'binder' / f'native-{TAG}.tar.gz'
    if not archive.exists():
        archive.parent.mkdir(parents=True, exist_ok=True)
        url = 'https://codeload.github.com/aosp-mirror-neo/platform_frameworks_native/tar.gz/refs/tags/' + TAG
        tmp = work / 'native.tar.gz'
        subprocess.run(['curl', '-fsSL', '--retry', '2', '--max-time', '120', '-o', tmp, url], check=True)
        if hashlib.sha256(tmp.read_bytes()).hexdigest() != DIGEST:
            raise SystemExit('Invalid frameworks/native archive')
        shutil.copyfile(tmp, archive)
    with archive.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != DIGEST:
            raise SystemExit('Bad cached input: ' + str(archive))
        stream.seek(0)
        with tarfile.open(fileobj=stream, mode='r|gz') as tar:
            for entry in tar:
                name = entry.name.partition('/')[2]
                if entry.isfile() and (name.startswith(prefixes) or name == 'NOTICE'):
                    entry.name = name
                    tar.extract(entry, work, filter='data')


def adapt(src):
    # Redirect only driver calls in the two users of binder_module.h. Leave
    # ordinary opens, Parcel blobs, permissions and the platform wire ABI alone.
    for name, count in [('ProcessState.cpp', 9), ('IPCThreadState.cpp', 4)]:
        file = src / name
        text = file.read_text()
        text, n = re.subn(r'\bioctl\((?=[^\n]*BINDER_)', 'acBi(', text)
        if n != count:
            raise SystemExit('Unexpected Binder ioctl sites in ' + name)
        if name == 'ProcessState.cpp':
            for old, new in [('access(driver,', 'acBa(driver,'), ('open(driver,', 'acBo(driver,'),
                             ('mVMStart = mmap(', 'mVMStart = acBm(')]:
                if text.count(old) != 1:
                    raise SystemExit('Unexpected Binder driver site: ' + old)
                text = text.replace(old, new)
        file.write_text('''#include <sys/types.h>
extern "C" int acBi(int, unsigned, void*);
extern "C" int acBa(const char*, int);
extern "C" int acBo(const char*, int);
extern "C" void* acBm(void*, size_t, int, int, int, off_t);
''' + text)


def build(root, work):
    unpack(work)
    src = work / 'libs/binder'
    adapt(src)
    # Include the platform-only permission sources as specified by Android.bp.
    names = re.findall(r'"(\w+\.cpp)"', (src / 'Android.bp').read_text().split(':libbinder_aidl')[0])
    if len(names) != 32 or not {'IPermissionController.cpp', 'PermissionController.cpp', 'PermissionCache.cpp'} <= set(names):
        raise SystemExit('Unexpected platform Binder source list')
    aidls = sorted((src / 'aidl/android/os').glob('*.aidl'))
    gen = work / 'generated'
    # Use the SDK compiler for the implementation and the matching 33 interface
    # declarations used by our registry (34's Delegator requires Delegate.h).
    subprocess.run([SDK / 'build-tools/34.0.0/aidl', '--lang=cpp', '--out=' + str(gen),
                    '--header_out=' + str(work / 'unused'), '-Iaidl',
                    *[f.relative_to(src) for f in aidls]], cwd=src, check=True)
    headers = work / 'headers'
    (headers / 'linux/android').mkdir(parents=True)
    shutil.copyfile(INC / 'bionic/libc/kernel/uapi/linux/android/binder.h', headers / 'linux/android/binder.h')
    # RpcSession only takes decltype of this runtime symbol before dlsym.
    (headers / 'android_runtime').mkdir()
    (headers / 'android_runtime/vm.h').write_text('#include <jni.h>\nextern "C" JavaVM* AndroidRuntimeGetJavaVM();\n')
    # API 33 libc++ predates NDK 28's extern template declarations. Keep these
    # instantiations private; no second C++ runtime in the guest namespace.
    stream = work / 'stream.cpp'
    stream.write_text('#include <sstream>\ntemplate class std::basic_stringbuf<char>;\n'
                      'template class std::basic_stringstream<char>;\n')
    sources = [src / name for name in names] + sorted(gen.rglob('*.cpp')) + [stream]
    cc = NDK / 'toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++'
    flags = ['-std=c++17', '-O2', '-DNDEBUG', '-fPIC', '-fno-exceptions', '-fno-rtti', '-nostdlib++',
             '-DANDROID_BASE_UNIQUE_FD_DISABLE_IMPLICIT_CONVERSION', '-DANDROID_UTILS_REF_BASE_DISABLE_IMPLICIT_CONSTRUCTION',
             '-DPAGE_SIZE=4096', '-D__ndk1=__1', '-D_LIBCPP_VERBOSE_ABORT(...)=__builtin_abort()', '-DFMT_HEADER_ONLY',
             '-include', 'limits', '-include', 'algorithm', '-I', src / 'include', '-I', headers,
             '-ffile-prefix-map=' + str(work) + '=frameworks/native', '-Wno-c99-designator']
    for path in ['generated-headers/frameworks/native/libs/binder/libbinder/android_vendor.33_arm64_armv8-a_shared/gen/aidl',
                 'system/unwinding/libbacktrace/include', 'external/fmtlib/include', 'system/core/libprocessgroup/include',
                 'system/core/libutils/include', 'system/core/libcutils/include', 'system/core/libsystem/include',
                 'system/libbase/include', 'system/logging/liblog/include_vndk', 'frameworks/native/libs/binder/ndk/include_cpp']:
        flags.extend(['-isystem', INC / path])

    def compile_one(item):
        index, file = item
        obj = work / f'{index}.o'
        subprocess.run([cc, *flags, '-c', file, '-o', obj], check=True)
        return obj

    with ThreadPoolExecutor(2) as pool:
        objects = list(pool.map(compile_one, enumerate(sources)))
    # Hide template instantiations from every other guest library.
    exports = work / 'exports.map'
    exports.write_text('LIBBINDER { global: *; local: _Z*St3__1*basic_stringstream*; _Z*St3__1*basic_stringbuf*; };\n')
    # SurfaceFlinger, libhwui and libstagefright import this compiler-rt
    # helper specifically at LIBBINDER. The NDK driver hides archive exports,
    # so link only this original object explicitly under the AOSP symbol map.
    builtins = Path(subprocess.check_output([cc, '--print-libgcc-file-name'], text=True).strip())
    tls = work / 'emutls.c.o'
    tls.write_bytes(subprocess.check_output([cc.parent / 'llvm-ar', 'p', builtins, tls.name]))
    lib = work / 'libbinder.so'
    subprocess.run([cc, '-shared', '-nostdlib++', '-Wl,-z,defs', '-Wl,-soname,libbinder.so', '-Wl,-s',
                    '-Wl,--version-script=' + str(exports), *objects, tls, '-L', OUT / 'ndk', '-lcontainer_binder',
                    '-L', root / 'system/lib64', '-lbase', '-lutils', '-lcutils', '-llog', '-lc++', '-o', lib], check=True)
    symbols = subprocess.check_output(['readelf', '--dyn-syms', '-W', lib], text=True)
    if '__emutls_get_address@@LIBBINDER' not in symbols or 'virtual_binder_' in symbols or any(
            ' UND ' + name + '@LIBBINDER' not in symbols for name in ('acBi', 'acBo', 'acBa', 'acBm')):
        raise SystemExit('Platform Binder ABI check failed')
    dest = OUT / 'platform33'
    dest.mkdir(exist_ok=True)
    shutil.copyfile(work / 'NOTICE', dest / 'NOTICE')
    lib.replace(dest / lib.name)
    print('AOSP platform Binder 33:', hashlib.sha256((dest / lib.name).read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('legacy_root', nargs='?', help='deprecated; ignored, public link inputs are always used')
    args = parser.parse_args()
    if args.legacy_root is not None:
        print('Ignoring legacy sample root; using pinned public link inputs', file=sys.stderr)
    root = native_link_inputs.prepare()
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        build(root, Path(tmp))

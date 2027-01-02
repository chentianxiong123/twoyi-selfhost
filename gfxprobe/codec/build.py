#!/usr/bin/env python3
"""Build only the paired GLES codec. Third-party sources remain outside Git."""
import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parent
CACHE = Path.home() / '.cache/android-container/codec'
OUT = ROOT.parent / 'out/codec'
GFX_COMMIT = 'f2a035a1d2cbc05f77c235b4ea6654f0c2610ae5'
PB_SHA = '22fdaf641b31655d4b2297f9981fa5203b2866f8332d3c6333f6b0107bb320de'
IO_SHA = '6e215b288e62ce7f9fd8d3ca629e9c7696b894db48dd56cc5cac56561feb41eb'
GFX_SHA = 'd0f4e01af8b7fccb5f316fb31f1c2e1cd3cc4e2c41fc27b7eff711e4d95a496c'


def run(*args, **kwargs):
    print('+', ' '.join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), check=True, **kwargs)


def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument('mode', choices=('host', 'ndk', 'all'), default='all', nargs='?')
    p.add_argument('--run', action='store_true', help='run host pixel roundtrip with software Mesa')
    p.add_argument('--gfxstream', type=Path, default=Path('/mnt/shared/gfxstream'))
    p.add_argument('--mesa-include', type=Path, default=Path('/mnt/shared/mesa-iostream/include'))
    p.add_argument('--ndk', type=Path, default=Path('/usr/local/android-sdk/ndk/28.2.13676358'))
    a = p.parse_args()
    if a.mode == 'ndk' and a.run:
        p.error('--run requires host or all; this script never operates the phone')
    a.gfxstream = a.gfxstream.resolve()
    a.mesa_include = a.mesa_include.resolve()
    a.ndk = a.ndk.resolve()
    protoc = shutil.which('protoc')
    if not protoc or subprocess.check_output([protoc, '--version'], text=True).strip() != 'libprotoc 3.21.12':
        p.error('host protoc 3.21.12 is required to match protobuf v21.12')
    io = a.mesa_include / 'gfxstream/guest/IOStream.h'
    if hashlib.sha256(io.read_bytes()).hexdigest() != IO_SHA:
        p.error('Mesa IOStream.h differs from the pinned study input')
    if (a.gfxstream / '.git').exists():
        rev = subprocess.check_output(['git', '-C', str(a.gfxstream), 'rev-parse', 'HEAD'], text=True).strip()
        if rev != GFX_COMMIT:
            p.error(f'gfxstream must be at {GFX_COMMIT}, got {rev}')
        if subprocess.check_output(['git', '-C', str(a.gfxstream), 'diff', 'HEAD', '--'], text=True):
            p.error('gfxstream checkout has tracked modifications')
    else:
        archive = CACHE / 'gfxstream-f2a035a.tar.gz'
        if not archive.exists():
            archive = Path('/mnt/shared') / archive.name
        if not archive.exists():
            p.error('non-Git gfxstream source requires the pinned archive for verification')
        if hashlib.sha256(archive.read_bytes()).hexdigest() != GFX_SHA:
            p.error('gfxstream archive SHA256 mismatch')
        with tarfile.open(archive) as t:
            prefix = t.getmembers()[0].name.split('/')[0] + '/'
            checked = 0
            for m in t:
                rel = m.name.removeprefix(prefix)
                if not m.isfile() or not rel.endswith(('.h', '.cpp', '.proto')):
                    continue
                if not rel.startswith(('guest/GLESv2_enc/', 'guest/OpenglCodecCommon/', 'guest/android-emu/',
                                       'host/gl/gles2_dec/', 'host/decoder_common/', 'host/iostream/',
                                       'host/include/', 'common/', 'third_party/opengl/')):
                    continue
                if (a.gfxstream / rel).read_bytes() != t.extractfile(m).read():
                    p.error(f'gfxstream source differs from pinned archive: {rel}')
                checked += 1
            if checked < 50:
                p.error('invalid gfxstream archive')
            print(f'Verified {checked} gfxstream inputs against {archive}', flush=True)
    CACHE.mkdir(parents=True, exist_ok=True)
    pb_tar = CACHE / 'protobuf-v21.12.tar.gz'
    if hashlib.sha256(pb_tar.read_bytes()).hexdigest() != PB_SHA:
        p.error('protobuf tarball SHA256 mismatch; see README for download URL')
    pb = CACHE / 'protobuf-21.12'
    if not (pb / 'CMakeLists.txt').exists():
        with tarfile.open(pb_tar) as t:
            t.extractall(CACHE, filter='data')
    for target in (('host', 'ndk') if a.mode == 'all' else (a.mode,)):
        android_args = []
        if target == 'ndk':
            android_args = [f'-DCMAKE_TOOLCHAIN_FILE={a.ndk}/build/cmake/android.toolchain.cmake',
                            '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-33',
                            '-DANDROID_STL=c++_shared']
        pb_build = OUT / f'protobuf-{target}'
        run('cmake', '-S', pb, '-B', pb_build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-Dprotobuf_BUILD_TESTS=OFF',
            '-Dprotobuf_BUILD_PROTOC_BINARIES=OFF', '-Dprotobuf_BUILD_LIBPROTOC=OFF',
            '-Dprotobuf_BUILD_EXAMPLES=OFF', '-Dprotobuf_WITH_ZLIB=OFF', *android_args)
        run('cmake', '--build', pb_build, '--target', 'libprotobuf-lite', '--parallel', '2')
        build = OUT / target
        run('cmake', '-S', ROOT, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            f'-DGFXSTREAM_ROOT={a.gfxstream}', f'-DMESA_IOSTREAM_INCLUDE={a.mesa_include}',
            f'-DPROTOBUF_ROOT={pb}', f'-DPROTOBUF_LITE_LIBRARY={pb_build}/libprotobuf-lite.a',
            f'-DPROTOC={protoc}', *android_args)
        run('cmake', '--build', build, '--parallel', '2')
        if target == 'host' and a.run:
            env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE='1', EGL_PLATFORM='surfaceless')
            run(build / 'codec_roundtrip', env=env, timeout=60)
            run(build / 'codec_roundtrip', env=dict(env, CODEC_FRAGMENT_BYTES='37'), timeout=60)
            run(build / 'codec_protocol_test', env=env, timeout=30)
            run(build / 'codec_image_lifetime_test', env=env, timeout=30)
            run(build / 'codec_texture_image_test', env=env, timeout=30)


if __name__ == '__main__':
    OUT.mkdir(parents=True, exist_ok=True)
    # Prevent simultaneous invocations from exceeding two compiler processes
    # or racing on Ninja's outputs. The lock lives in the ignored output tree.
    with (OUT / '.build.lock').open('w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        main()

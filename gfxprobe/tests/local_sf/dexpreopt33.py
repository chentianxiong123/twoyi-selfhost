"""Offline SystemUI dexpreopt with the exact public SDK ART; no phone operations.

This compiles one unchanged APK, not AOSP or a new boot image. All outputs are
bound to the actual boot classpath, runtime and selected native inputs. The
compiler and its extra libraries stay on the computer.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import zipfile

import art_smoke
import boot33
import runtime33

APK = 'system_ext/priv-app/SystemUI/SystemUI.apk'
DEST = 'system_ext/priv-app/SystemUI/oat/arm64/'
MANIFEST = 'system/etc/container/dexpreopt33.json'
COMPILER = {path: sha for sha, path in (line.split() for line in
            Path(__file__).with_suffix('.sha256').read_text().splitlines())}
FEATURES = '-a53,-crc,-lse,-fp16,-dotprod,-sve'


def prepare_compiler():
    output = runtime33.CACHE / 'sdk33-dexpreopt'
    if all((output / name).is_file() for name in COMPILER):
        for name, sha in COMPILER.items():
            if runtime33.digest(output / name) != sha:
                raise RuntimeError('Corrupt SDK compiler cache: ' + name)
        return output
    archive = runtime33.CACHE / runtime33.ARCHIVE
    if not archive.is_file():
        runtime33.prepare()
    if runtime33.digest(archive) != runtime33.SHA256:
        raise RuntimeError('Invalid SDK archive for dexpreopt')
    debugfs = shutil.which('debugfs') or '/usr/sbin/debugfs'
    with tempfile.TemporaryDirectory(prefix='sdk33-compiler-', dir=runtime33.CACHE) as temp:
        work = Path(temp)
        image = work / 'system.img'
        with zipfile.ZipFile(archive) as z, z.open('arm64-v8a/system.img') as src, image.open('wb') as dst:
            src.seek(runtime33.START)
            left = runtime33.LENGTH
            while left:
                data = src.read(min(left, 1024 * 1024))
                if not data:
                    raise RuntimeError('Truncated SDK partition')
                dst.write(data)
                left -= len(data)
        subprocess.run([debugfs, '-R', f'dump /system/apex/com.android.art.capex {work / "art.capex"}',
                        image], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        with zipfile.ZipFile(work / 'art.capex') as z:
            (work / 'art.apex').write_bytes(z.read('original_apex'))
        with zipfile.ZipFile(work / 'art.apex') as z, z.open('apex_payload.img') as src, (work / 'art.img').open('wb') as dst:
            shutil.copyfileobj(src, dst)
        for name, sha in COMPILER.items():
            target = work / name
            target.parent.mkdir(parents=True, exist_ok=True)
            source = '/' + name.removeprefix('apex/com.android.art/')
            subprocess.run([debugfs, '-R', f'dump {source} {target}', work / 'art.img'],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if not target.is_file() or runtime33.digest(target) != sha:
                raise RuntimeError('Unexpected SDK compiler input: ' + name)
        for name in COMPILER:
            (output / name).parent.mkdir(parents=True, exist_ok=True)
            (work / name).replace(output / name)
    return output


def inputs(archive):
    """Reject incompatible runtime/image sets before starting any compiler."""
    with zipfile.ZipFile(archive) as z:
        names = z.namelist()
        if len(names) != len(set(names)) or any(
                name.startswith('/') or '..' in Path(name).parts for name in names):
            raise RuntimeError('Unsafe or duplicate system ZIP entries')
        boot = z.read('data/bootclasspath').decode()
        if not boot.startswith('BOOTCLASSPATH='):
            raise RuntimeError('Missing boot classpath')
        entries = boot.removeprefix('BOOTCLASSPATH=').split(':')
        if entries[:len(boot33.CORE)] != ['/' + p for p in boot33.CORE] or len(entries) != len(set(entries)):
            raise RuntimeError('Unexpected SDK boot classpath prefix or duplicate')
        selected = {n for n in names if n.endswith('.so')}
        selected.update((*boot33.INPUTS, *boot33.IMAGES, APK, 'data/bootclasspath',
                         'linkerconfig/ld.config.txt', 'dev/__properties__'))
        selected.update(n.lstrip('/') for n in entries)
        hashes = {name: hashlib.sha256(z.read(name)).hexdigest() for name in sorted(selected)}
        for name, sha in {**boot33.INPUTS, **boot33.IMAGES}.items():
            if hashes[name] != sha:
                raise RuntimeError('SDK ART/boot image mismatch: ' + name)
        if any(n.startswith('system/framework/arm64/boot') and n not in boot33.IMAGES for n in names):
            raise RuntimeError('Unexpected framework image extension')
    return {'format': 1, 'generator_sha256': runtime33.digest(Path(__file__)),
            'apk': APK, 'boot_classpath': entries,
            'input_sha256': hashes, 'compiler_sha256': COMPILER,
            'isa': 'arm64', 'features': FEATURES, 'compiler_filter': 'speed',
            'class_loader_context': 'PCL[]', 'threads': 2, 'heap_mib': 384,
            'framework_image_extension': False, 'app_image': False}


def run_tool(root, work, tool, options, logfile):
    # A /data entry selects the same generated system linker namespace used by
    # our other computer ART tools. The input runtime is otherwise unchanged.
    executable = root / 'data' / tool
    shutil.copyfile(root / 'apex/com.android.art/bin' / tool, executable)
    executable.chmod(0o755)
    records, stop = [], threading.Event()
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as log:
        path = work / 'logdw'
        path.unlink(missing_ok=True)
        log.bind(str(path))
        log.settimeout(.1)
        def receive():
            while not stop.is_set():
                try:
                    records.append(log.recv(65536)[12:].replace(bytes([0]), b' '))
                except socket.timeout:
                    pass
        reader = threading.Thread(target=receive)
        reader.start()
        command = art_smoke.command(root, path, False, 'precompiled')
        command = command[:command.index('--')] + [
            '--setenv', 'LD_LIBRARY_PATH', '/apex/com.android.art/lib64:/system/lib64',
            '--', '/qemu', '-cpu', 'cortex-a76', '/data/' + tool, *options]
        try:
            proc = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
        finally:
            stop.set()
            reader.join()
        text = (proc.stdout + bytes([10]).join(records)).decode(errors='replace')
        logfile.write_text(text)
        if proc.returncode:
            raise RuntimeError(tool + ' failed; see ' + str(logfile))
        return text


def prepare(archive, output):
    signature = inputs(archive)
    key = hashlib.sha256(json.dumps(signature, sort_keys=True).encode()).hexdigest()
    output = Path(output) / key
    output.mkdir(parents=True, exist_ok=True)
    marker = output / 'manifest.json'
    if marker.is_file():
        report = json.loads(marker.read_text())
        if (report['inputs'] == signature and all(
                (output / Path(name).name).is_file() and
                runtime33.digest(output / Path(name).name) == sha
                for name, sha in report['output_sha256'].items()) and
                set(report['output_sha256']) == {DEST + 'SystemUI.odex', DEST + 'SystemUI.vdex'}):
            print('SystemUI dexpreopt: cache hit', key[:12], flush=True)
            return {**{name: output / Path(name).name for name in report['output_sha256']}, MANIFEST: marker}
        raise RuntimeError('Corrupt SystemUI dexpreopt cache: ' + str(output))
    compiler = prepare_compiler()
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix='dexpreopt33-') as temp:
        work = Path(temp)
        root = work / 'root'
        with zipfile.ZipFile(archive) as z:
            z.extractall(root)
        for name in COMPILER:
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(compiler / name, target)
        boot = ':'.join(signature['boot_classpath'])
        options = [f'--dex-file=/{APK}', '--oat-file=/data/SystemUI.odex',
                   f'--oat-location=/{DEST}SystemUI.odex', '--compiler-filter=speed',
                   '--instruction-set=arm64', '--instruction-set-variant=generic',
                   '--instruction-set-features=' + FEATURES,
                   '--boot-image=/system/framework/boot.art', '--class-loader-context=PCL[]',
                   '--runtime-arg', '-Xms32m', '--runtime-arg', '-Xmx384m',
                   '--runtime-arg', '-Xnoimage-dex2oat',
                   '--runtime-arg', '-Xbootclasspath:' + boot,
                   '--runtime-arg', '-Xbootclasspath-locations:' + boot,
                   '--compilation-reason=prebuilt', '--copy-dex-files=false',
                   '--generate-build-id', '--force-determinism', '-j2', '--watchdog-timeout=600000']
        print('SystemUI dexpreopt: compiling unchanged APK, threads=2 heap<=384MiB', flush=True)
        run_tool(root, work, 'dex2oat64', options, output / 'compiler.log')
        header = run_tool(root, work, 'oatdump', ['--oat-file=/data/SystemUI.odex', '--header-only'],
                          output / 'oat-header.txt')
        if 'speed' not in header or 'PCL[]' not in header:
            raise RuntimeError('Unexpected SystemUI OAT metadata')
        artifacts = {}
        for suffix, magic in (('odex', bytes([127]) + b'ELF'), ('vdex', b'vdex')):
            source = root / ('data/SystemUI.' + suffix)
            with source.open('rb') as f:
                if f.read(4) != magic:
                    raise RuntimeError('Invalid SystemUI ' + suffix)
            target = output / source.name
            shutil.copyfile(source, target)
            artifacts[DEST + target.name] = target
    report = {'inputs': signature, 'source': {'url': runtime33.URL, 'sha256': runtime33.SHA256},
              'seconds': round(time.monotonic() - started, 3),
              'output_sha256': {name: runtime33.digest(path) for name, path in artifacts.items()}}
    marker.write_text(json.dumps(report, indent=2, sort_keys=True) + chr(10))
    return {**artifacts, MANIFEST: marker}


def augment(archive):
    artifacts = prepare(archive, archive.parent / 'dexpreopt33')
    with zipfile.ZipFile(archive, 'a', zipfile.ZIP_DEFLATED, compresslevel=2) as z:
        z.filelist = [i for i in z.filelist if i.filename not in artifacts]
        z.NameToInfo = {i.filename: i for i in z.filelist}
        for name, source in artifacts.items():
            z.write(source, name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.archive.resolve() == args.output.resolve():
        parser.error('output must preserve the original archive')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(args.archive, args.output)
    augment(args.output)

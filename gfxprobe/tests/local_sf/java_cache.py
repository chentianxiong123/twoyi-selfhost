"""Content-checked local Java build stages; never trust an output timestamp."""
import fcntl
import json
import os
from pathlib import Path
import shutil
import sys
import zipfile

from runtime33 import digest

HERE = Path(__file__).resolve().parent
CP = '/usr/share/java/dexlib2.jar:/usr/share/java/guava.jar'


def jar_inputs(paths):
    """Include manifest Class-Path dependencies (smali's launcher uses them)."""
    pending = list(paths)
    found = set()
    while pending:
        path = Path(pending.pop()).absolute()
        if path in found:
            continue
        found.add(path)
        if path.is_dir():
            pending.extend(p for p in path.rglob('*') if p.is_file())
        elif path.suffix == '.jar':
            with zipfile.ZipFile(path) as archive:
                try:
                    manifest = archive.read('META-INF/MANIFEST.MF').decode()
                except KeyError:
                    continue
            manifest = manifest.replace('\r\n', '\n').replace('\n ', '')
            for line in manifest.splitlines():
                if line.startswith('Class-Path: '):
                    for entry in line[len('Class-Path: '):].split():
                        # Fail closed for URL/escaped paths rather than silently
                        # omitting a dependency that Java may load.
                        if ':' in entry or '%' in entry:
                            raise RuntimeError('Unsupported Java manifest path: ' + entry)
                        pending.append(path.parent / entry)
    return sorted(p for p in found if not p.is_dir())


def java_inputs(*, dex=True, compiler=False):
    java = Path(shutil.which('java') or 'java').resolve(strict=True)
    jdk = java.parent.parent
    inputs = [java, jdk / 'release', jdk / 'lib/modules']
    if compiler:
        inputs.append(Path(shutil.which('javac') or 'javac').resolve(strict=True))
    if dex:
        paths = [Path('/usr/share/java/smali.jar'), Path('/usr/share/java/baksmali.jar')]
        for entry in os.environ.get('DEXLIB2_CP', CP).split(os.pathsep):
            if entry.endswith('/*'):
                paths.extend(sorted(Path(entry[:-2]).glob('*.jar')))
            else:
                paths.append(Path(entry or '.'))
        inputs.extend(jar_inputs(paths))
    return inputs


def snapshot(paths):
    return {str(p.absolute()): digest(p) for p in sorted(set(map(Path, paths)))}


def run(output_dir, *, inputs, outputs, build):
    """Serialize a stage and commit its cache only after successful generation."""
    output_dir.mkdir(parents=True, exist_ok=True)
    stamp = output_dir / 'build-cache.json'
    inputs = [Path(__file__), HERE / 'runtime33.py', HERE / 'framework33.py', *inputs]
    with (output_dir / '.build.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        key = {'python': sys.version, 'inputs': snapshot(inputs),
               'environment': {name: os.environ.get(name) for name in
                               ('DEXLIB2_CP', 'JAVA_TOOL_OPTIONS', 'JDK_JAVA_OPTIONS',
                                '_JAVA_OPTIONS', 'CLASSPATH')}}
        try:
            previous = json.loads(stamp.read_text())
        except (OSError, ValueError):
            previous = {}
        if not isinstance(previous, dict):
            previous = {}
        if (os.environ.get('AC_JAVA_REBUILD') != '1' and previous.get('key') == key
                and all(path.is_file() for path in outputs)
                and previous.get('outputs') == snapshot(outputs)):
            print('Java cache hit:', output_dir.name, flush=True)
            return
        # A failed/partial build must not leave a reusable previous stamp.
        stamp.unlink(missing_ok=True)
        print('Java build:', output_dir.name, flush=True)
        build()
        if snapshot(inputs) != key['inputs']:
            raise RuntimeError('Java inputs changed during build: ' + output_dir.name)
        record = {'key': key, 'outputs': snapshot(outputs)}
        temp = stamp.with_suffix('.tmp')
        temp.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
        temp.replace(stamp)

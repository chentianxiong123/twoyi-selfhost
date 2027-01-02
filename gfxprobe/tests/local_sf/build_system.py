"""Build the public-input Android 13 system and host APK; never deploy a phone."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from runtime33 import digest

APP = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', type=Path, default=APP / 'out/system-build',
                        help='separate output directory (default: gfxprobe/out/system-build)')
    parser.add_argument('--pack-only', action='store_true',
                        help='reuse already built native components and host; rebuild/verify Java and pack')
    parser.add_argument('--rebuild-java', action='store_true',
                        help='ignore Java cache hits for this build')
    parser.add_argument('--precompile-systemui', action='store_true',
                        help='offline SystemUI AOT, matching public ART, 2 threads and 384MiB Java heap')
    args = parser.parse_args()
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    (output / 'build.json').unlink(missing_ok=True)
    env = dict(os.environ)
    env.setdefault('JAVA_TOOL_OPTIONS', '-Xmx384m')
    if args.rebuild_java:
        env['AC_JAVA_REBUILD'] = '1'
    stages = []

    def run(name, command):
        print('System build:', name, flush=True)
        start = time.monotonic()
        subprocess.run(command, cwd=APP, env=env, check=True)
        stages.append({'name': name, 'seconds': round(time.monotonic() - start, 3)})

    if not args.pack_only:
        run('native', ['bash', 'tests/build_hidl.sh'])
        run('host-and-apps', ['bash', 'tests/local_sf/build.sh', '--bundle'])
    run('system', [sys.executable, '-B', 'tests/local_sf/pack.py', '--system',
                   '--core-boot-image', '--output', str(output / 'system.zip'),
                   *(['--precompile-systemui'] if args.precompile_systemui else [])])
    artifacts = {'system': output / 'system.zip'}
    if not args.pack_only:
        host = output / 'container.apk'
        source = APP / 'out/local/container.apk'
        if source.resolve() != host.resolve():
            shutil.copyfile(source, host)
        artifacts['host'] = host
    report = {'mode': 'pack-only' if args.pack_only else 'full', 'stages': stages,
              'artifacts': {name: {'path': str(path), 'size': path.stat().st_size,
                                   'sha256': digest(path)} for name, path in artifacts.items()}}
    (output / 'build.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2), flush=True)


if __name__ == '__main__':
    main()

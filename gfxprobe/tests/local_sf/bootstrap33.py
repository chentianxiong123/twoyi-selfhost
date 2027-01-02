"""Compile only changed guest-owned SystemServer boundaries."""
import os
from pathlib import Path
import shutil
import subprocess

import java_cache

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/local/server'


def prepare():
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/android-sdk'))
    jar = sdk / 'platforms/android-35/android.jar'
    d8 = sdk / 'build-tools/35.0.1/d8'
    sources = [*sorted((HERE / 'server').glob('*.java')),
               HERE / 'network/NetworkSnapshot.java', HERE / 'input/ImeProtocol.java']
    output = OUT / 'bootstrap.jar'

    def build():
        # Deleted/renamed sources must not leave obsolete classes in the DEX.
        classes = OUT / 'classes'
        shutil.rmtree(classes, ignore_errors=True)
        classes.mkdir()
        subprocess.run(['javac', '--release', '11', '-classpath', jar,
                        '-d', classes, *sources], check=True)
        subprocess.run([d8, '-JXmx384m', '--min-api', '30', '--lib', jar, '--output', output,
                        *sorted(classes.rglob('*.class'))], check=True)

    java_cache.run(OUT, inputs=[Path(__file__), *sources, jar, d8,
                              d8.parent / 'lib/d8.jar',
                              *java_cache.java_inputs(dex=False, compiler=True)],
                   outputs=[output], build=build)
    return output

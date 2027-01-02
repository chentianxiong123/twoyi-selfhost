"""Reject stale/incompatible AOT artifacts without invoking a compiler."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import dexpreopt33 as aot


def sha(data):
    return hashlib.sha256(data).hexdigest()


class DexpreoptTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.archive = self.root / 'system.zip'
        self.core = 'apex/com.android.art/javalib/core-oj.jar'
        self.art = 'apex/com.android.art/lib64/libart.so'
        self.image = 'system/framework/arm64/boot.art'
        self.framework = 'system/framework/framework.jar'
        self.payload = {self.core: b'core', self.art: b'runtime', self.image: b'image',
                        self.framework: b'framework', aot.APK: b'apk',
                        'data/bootclasspath': ('BOOTCLASSPATH=/' + self.core + ':/' + self.framework).encode(),
                        'linkerconfig/ld.config.txt': b'config', 'dev/__properties__': b'properties'}
        for name, value in [('CORE', (self.core,)),
                            ('INPUTS', {self.core: sha(b'core'), self.art: sha(b'runtime')}),
                            ('IMAGES', {self.image: sha(b'image')})]:
            p = patch.object(aot.boot33, name, value)
            p.start()
            self.addCleanup(p.stop)

    def write(self):
        with zipfile.ZipFile(self.archive, 'w') as z:
            for name, data in self.payload.items():
                z.writestr(name, data)

    def test_modified_runtime_or_image_is_rejected(self):
        for name in (self.core, self.art, self.image):
            with self.subTest(name=name):
                original = self.payload[name]
                self.payload[name] = b'incompatible'
                self.write()
                with self.assertRaisesRegex(RuntimeError, 'SDK ART/boot image mismatch'):
                    aot.inputs(self.archive)
                self.payload[name] = original

    def test_framework_and_apk_changes_invalidate_signature(self):
        self.write()
        before = aot.inputs(self.archive)
        for name in (self.framework, aot.APK, 'dev/__properties__'):
            with self.subTest(name=name):
                original = self.payload[name]
                self.payload[name] = b'new contents'
                self.write()
                self.assertNotEqual(before, aot.inputs(self.archive))
                self.payload[name] = original

    def test_unsafe_paths_and_extra_boot_image_are_rejected(self):
        for name in ('../escaped', '/absolute', 'system/framework/arm64/boot-framework.art'):
            self.payload[name] = b'bad'
            self.write()
            with self.assertRaises(RuntimeError):
                aot.inputs(self.archive)
            del self.payload[name]

    def test_corrupt_output_cannot_reuse_valid_input_signature(self):
        self.write()
        signature = aot.inputs(self.archive)
        key = sha(json.dumps(signature, sort_keys=True).encode())
        output = self.root / 'cache' / key
        output.mkdir(parents=True)
        hashes = {}
        for suffix in ('odex', 'vdex'):
            name = 'SystemUI.' + suffix
            (output / name).write_bytes(name.encode())
            hashes[aot.DEST + name] = sha(name.encode())
        (output / 'manifest.json').write_text(json.dumps({'inputs': signature, 'output_sha256': hashes}))
        with patch.object(aot, 'prepare_compiler') as compiler:
            paths = aot.prepare(self.archive, self.root / 'cache')
            self.assertEqual(set(paths), {*hashes, aot.MANIFEST})
            compiler.assert_not_called()
            (output / 'SystemUI.odex').write_bytes(b'corrupt code')
            with self.assertRaisesRegex(RuntimeError, 'Corrupt SystemUI dexpreopt cache'):
                aot.prepare(self.archive, self.root / 'cache')
            compiler.assert_not_called()


if __name__ == '__main__':
    unittest.main()

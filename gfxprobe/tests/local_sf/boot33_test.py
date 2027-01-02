"""Compatibility guards before a public boot image can enter a candidate."""
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import boot33


class BootImageTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.files = {}
        self.expected = {}
        for name in (*boot33.CORE, 'apex/com.android.art/lib64/libart.so'):
            source = self.root / name
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_bytes(name.encode())
            self.files[name] = source
            self.expected[name] = hashlib.sha256(source.read_bytes()).hexdigest()
        self.input_patch = patch.object(boot33, 'INPUTS', self.expected)
        self.input_patch.start()
        self.addCleanup(self.input_patch.stop)
        self.boot = ('BOOTCLASSPATH=' + ':'.join('/' + n for n in
                     (*boot33.CORE, 'system/framework/container-camera.jar',
                      'system/framework/framework.jar'))).encode()

    def test_core_only_and_existing_properties_preserved(self):
        values = {b'ro.container.startup': b'app-data-v1'}
        with patch.object(boot33, 'prepare', return_value=self.root):
            import json
            report = json.loads(boot33.configure(self.files, self.boot, values))
        self.assertEqual(values[b'ro.container.startup'], b'app-data-v1')
        self.assertEqual(values[b'dalvik.vm.boot-image'], b'/system/framework/boot.art')
        self.assertEqual(len(report['images_sha256']), 15)
        self.assertFalse(report['framework_image_extension'])
        self.assertFalse(report['xint'])
        self.assertFalse(report['jit'])
        self.assertTrue(all('framework' not in Path(n).name for n in report['images_sha256']))

    def test_reordered_or_modified_core_jar_rejected_before_preparation(self):
        entries = self.boot.decode().removeprefix('BOOTCLASSPATH=').split(':')
        entries[0], entries[1] = entries[1], entries[0]
        with patch.object(boot33, 'prepare') as prepare:
            with self.assertRaisesRegex(RuntimeError, 'five-JAR BCP prefix'):
                boot33.configure(self.files, ('BOOTCLASSPATH=' + ':'.join(entries)).encode(), {})
            self.files[boot33.CORE[0]].write_bytes(b'changed core DEX')
            with self.assertRaisesRegex(RuntimeError, 'runtime mismatch'):
                boot33.configure(self.files, self.boot, {})
            prepare.assert_not_called()

    def test_changed_art_or_extra_framework_image_rejected(self):
        art = self.files['apex/com.android.art/lib64/libart.so']
        art.write_bytes(b'wrong ART build')
        with self.assertRaisesRegex(RuntimeError, 'runtime mismatch'):
            boot33.validate(self.files, self.boot)
        art.write_bytes(b'apex/com.android.art/lib64/libart.so')
        self.files['system/framework/arm64/boot-framework.art'] = art
        with self.assertRaisesRegex(RuntimeError, 'framework image extensions'):
            boot33.validate(self.files, self.boot)

    def test_partial_or_duplicate_classpath_rejected(self):
        for boot in (b'BOOTCLASSPATH=/apex/com.android.art/javalib/core-oj.jar',
                     self.boot + b':/' + boot33.CORE[0].encode()):
            with self.assertRaises(RuntimeError):
                boot33.validate(self.files, boot)

    def test_corrupt_cached_image_rejected(self):
        cache = self.root / 'sdk33-core-boot'
        for name in boot33.IMAGES:
            source = cache / name
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_bytes(b'corrupt image')
        with patch.object(boot33.runtime33, 'CACHE', self.root):
            with self.assertRaisesRegex(RuntimeError, 'Corrupt SDK core boot image cache'):
                boot33.prepare()


if __name__ == '__main__':
    unittest.main()

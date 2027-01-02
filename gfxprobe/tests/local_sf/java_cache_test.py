"""Cache safety checks: stale inputs/outputs must never skip generation."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import java_cache


class JavaCacheTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.source = self.root / 'source'
        self.source.write_text('first')
        self.output = self.root / 'out/result'
        self.calls = 0
        env = patch.dict(os.environ, {'AC_JAVA_REBUILD': '0'})
        env.start()
        self.addCleanup(env.stop)

    def build(self):
        self.calls += 1
        self.output.write_text(self.source.read_text())

    def run_stage(self, build=None):
        java_cache.run(self.output.parent, inputs=[self.source],
                       outputs=[self.output], build=build or self.build)

    def test_same_timestamp_content_changes_and_bad_outputs_rebuild(self):
        self.run_stage()
        self.run_stage()
        self.assertEqual(self.calls, 1)
        stamp = self.source.stat()
        self.source.write_text('other')
        os.utime(self.source, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        self.run_stage()
        self.assertEqual(self.output.read_text(), 'other')
        self.output.write_text('broken')
        self.run_stage()
        self.assertEqual(self.output.read_text(), 'other')
        self.output.unlink()
        self.run_stage()
        self.assertEqual(self.calls, 4)

    def test_failure_cannot_reuse_previous_stamp(self):
        self.run_stage()
        self.source.write_text('second')

        def fail():
            self.output.write_text('partial')
            raise RuntimeError('compiler failed')

        with self.assertRaisesRegex(RuntimeError, 'compiler failed'):
            self.run_stage(fail)
        self.assertFalse((self.output.parent / 'build-cache.json').exists())
        self.source.write_text('first')
        self.run_stage()
        self.assertEqual(self.output.read_text(), 'first')
        self.assertEqual(self.calls, 2)

    def test_inputs_changing_during_build_rejected(self):
        def change():
            self.build()
            self.source.write_text('changed while building')

        with self.assertRaisesRegex(RuntimeError, 'inputs changed'):
            self.run_stage(change)
        self.assertFalse((self.output.parent / 'build-cache.json').exists())

    def test_missing_input_is_not_a_hit(self):
        self.run_stage()
        self.source.unlink()
        with self.assertRaises(FileNotFoundError):
            self.run_stage()

    def test_force_rebuild_and_corrupt_metadata(self):
        self.run_stage()
        with patch.dict(os.environ, {'AC_JAVA_REBUILD': '1'}):
            self.run_stage()
        (self.output.parent / 'build-cache.json').write_text('{')
        self.run_stage()
        self.assertEqual(self.calls, 3)

    def test_manifest_dependencies_include_continuations_and_cycles(self):
        jar = self.root / 'a.jar'
        nested = self.root / 'b.jar'
        with zipfile.ZipFile(jar, 'w') as z:
            z.writestr('META-INF/MANIFEST.MF', 'Class-Path: b.\n jar\n')
        with zipfile.ZipFile(nested, 'w') as z:
            z.writestr('META-INF/MANIFEST.MF', 'Class-Path: a.jar\n')
        self.assertEqual(set(java_cache.jar_inputs([jar])), {jar, nested})
        before = java_cache.snapshot(java_cache.jar_inputs([jar]))
        with zipfile.ZipFile(nested, 'a') as z:
            z.writestr('New.class', b'new dependency bytecode')
        self.assertNotEqual(before, java_cache.snapshot(java_cache.jar_inputs([jar])))


if __name__ == '__main__':
    unittest.main()

"""Check upload decisions without contacting a phone."""
import hashlib
from pathlib import Path
import tempfile
import unittest

from stage_system import stage_system


class StageSystemTest(unittest.TestCase):
    def exercise(self, remote, *, corrupt=False):
        with tempfile.TemporaryDirectory() as scratch:
            archive = Path(scratch) / 'system.zip'
            archive.write_bytes(b'new archive')
            uploads = []

            def adb(*parts, stdin=None):
                nonlocal remote
                if stdin is not None:
                    uploads.append(stdin.read())
                    remote = b'bad transfer' if corrupt else uploads[-1]
                    return ''
                return (hashlib.sha256(remote).hexdigest() + '  files/local-system.zip\n'
                        if remote is not None else '')

            changed = stage_system(adb, 'io.androidcontainer.localsf', archive)
            self.assertEqual(remote, archive.read_bytes())
            return changed, uploads

    def test_unchanged_is_not_uploaded(self):
        self.assertEqual(self.exercise(b'new archive'), (False, []))

    def test_absent_or_changed_is_uploaded_once(self):
        for value in (None, b'old archive'):
            with self.subTest(remote=value):
                self.assertEqual(self.exercise(value), (True, [b'new archive']))

    def test_corrupt_upload_stops_before_boot(self):
        with self.assertRaisesRegex(RuntimeError, 'differs after upload'):
            self.exercise(b'old archive', corrupt=True)


if __name__ == '__main__':
    unittest.main()

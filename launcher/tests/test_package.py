"""Packaging rejects a wrong region and reads the actual Ninja object path."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package


class ReleasePackage(unittest.TestCase):
    def test_ninja_object_spelling_with_spaces_in_source_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            obj = 'build CMakeFiles/GabrielRecomp.dir/generated_USA/recomp_0000.c.obj:'
            (build / 'build.ninja').write_text(
                obj + ' C_COMPILER__GabrielRecomp_Release C$:/repo/generated$ USA/recomp_0000.c\n'
                '  FLAGS = -O3\n', encoding='utf-8')
            self.assertEqual(package.generated_object_line(build), obj)

    def test_wrong_region_cannot_be_packaged_as_reference(self):
        with tempfile.TemporaryDirectory() as tmp:
            gen = Path(tmp)
            src = gen / 'recomp_0000.c'
            src.write_bytes(b'Europe/Australia generated C')
            with mock.patch.object(package, 'read_profile_hashes', return_value={src.name: '0' * 64}, create=True):
                with self.assertRaisesRegex(SystemExit, 'reference.*741'):
                    package.validate_reference_gen(gen)
                with mock.patch.object(package, 'read_profile_hashes', return_value={src.name: package.sha256(src)}):
                    self.assertEqual(package.validate_reference_gen(gen), {src.name: package.sha256(src)})

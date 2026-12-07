"""Partition-root wiring checks; these never start the game or access real saves."""
import sys
import unittest
from pathlib import Path

HARNESS = Path(__file__).resolve().parents[1]
ROOT = HARNESS.parent
sys.path.insert(0, str(HARNESS))
from vhlib import runner


class PartitionRoot(unittest.TestCase):
    def test_main_passes_opt_in_root_to_path_init(self):
        source = (ROOT / 'src' / 'main.c').read_text(encoding='utf-8')
        self.assertIn('xbox_path_init(game_dir, getenv("RECOMP_PARTITION_ROOT"))', source)
        self.assertIn('vh_check_partition_root_env', source)

    def test_marker_in_source_matches_the_gate(self):
        source = (ROOT / 'src' / 'vh_launch.c').read_text(encoding='utf-8')
        self.assertIn(runner.ISOLATION_MARKER.decode('ascii'), source)

    def test_gate_accepts_only_an_exe_with_the_isolation_marker(self):
        import tempfile
        from vhlib.common import HarnessError
        with tempfile.TemporaryDirectory() as tmp:
            old = Path(tmp) / 'old.exe'
            old.write_bytes(b'MZ' + b'\0' * 5000)
            new = Path(tmp) / 'new.exe'
            # marker straddling the read-chunk boundary must still be found
            new.write_bytes(b'MZ' + b'\0' * (runner.MARKER_CHUNK - 5) + runner.ISOLATION_MARKER + b'\0' * 10)
            with self.assertRaisesRegex(HarnessError, '(?i)partition'):
                runner.partition_preflight(old)
            with self.assertRaisesRegex(HarnessError, '(?i)partition'):
                runner.partition_preflight(Path(tmp) / 'missing.exe')
            with self.assertRaisesRegex(HarnessError, '(?i)partition'):
                runner.partition_preflight(new, exe_cmd=['arbitrary.exe'])
            runner.partition_preflight(new)          # does not raise

    def test_harness_owns_a_separate_partition_root(self):
        save = Path('isolated') / 'save'
        env = runner.build_env({'env': {'RECOMP_PARTITION_ROOT': 'hostile'}}, 'dev', save, host={})
        self.assertEqual(env['RECOMP_PARTITION_ROOT'], str(save.parent / 'partitions'))

    def test_session_extra_env_cannot_choose_partition_root(self):
        from unittest import mock
        from vhlib import session
        from vhlib.common import HarnessError
        import tempfile
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(runner, 'partition_preflight'), \
             mock.patch.object(session.subprocess, 'Popen') as popen:
            with self.assertRaises(HarnessError):
                session.start('case', preflight=False, sessions_dir=Path(tmp),
                              extra_env={'RECOMP_PARTITION_ROOT': 'elsewhere'})
            popen.assert_not_called()
            self.assertFalse((Path(tmp) / 'case').exists(), 'invalid settings must not create a session')

    def test_scenario_cannot_choose_partition_root(self):
        scn = {'id': 'x', 'duration_s': 10, 'env': {'RECOMP_PARTITION_ROOT': 'elsewhere'}}
        self.assertTrue(any('RECOMP_PARTITION_ROOT' in e for e in runner.validate_scenario(scn)))


if __name__ == '__main__':
    unittest.main()

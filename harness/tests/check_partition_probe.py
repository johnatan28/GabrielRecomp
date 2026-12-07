"""Run the separately compiled partition_probe against disposable data only.

Usage: python harness/tests/check_partition_probe.py PATH_TO_PROBE
The binary must be compiled from partition_probe.c and the current kernel_path.c.
This is not a game binary or a proof of the full game's write isolation.
"""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    probe = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix='vh-path-', dir=os.environ['TEMP']) as tmp:
        base = Path(tmp)
        game = base / 'game'
        game.mkdir()
        old = base / 'default' / 'xboxrecomp'
        old.mkdir(parents=True)
        sentinel = old / 'Partition1.img'
        sentinel.write_bytes(b'fixture: do not change')
        before = digest(sentinel)
        user = base / 'user'
        root = base / 'partitions'
        env = dict(os.environ, RECOMP_PARTITION_ROOT=str(root), RECOMP_SAVE_DIR=str(user),
                   LOCALAPPDATA=str(base / 'default'), APPDATA=str(base / 'default'))
        result = subprocess.run([str(probe), str(game)], env=env, cwd=base,
                                capture_output=True, text=True, check=True, timeout=60)
        actual = [Path(line.strip()).resolve() for line in result.stdout.splitlines()]
        expected = [(root / f'Partition{i}.img').resolve() for i in range(6)]
        assert actual == expected, (actual, expected)
        assert all(p.is_file() for p in expected), 'missing image'
        assert all(p.stat().st_size > 0 for p in expected), 'empty image'
        assert digest(sentinel) == before, 'default fixture modified'
        assert list(old.iterdir()) == [sentinel], 'unexpected default fixture file'
        assert user.is_dir(), 'title root not created'
        print('PASS: six real kernel_path images and translations in disposable partition root')
        print('PASS: disposable default sentinel unchanged; separate title root created')
        print('Scope: standalone probe only; no game executable, real saves, or full-process isolation verified')


if __name__ == '__main__':
    main()

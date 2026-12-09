"""Tests for launcher/prepare.py that need neither the disc nor a release.

    py -3 -m unittest discover -s launcher/tests
"""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import prepare  # noqa: E402


def runtime_with_id(root: Path, bid: str = "0.1.0-abc") -> Path:
    rt = root / "runtime"
    rt.mkdir(parents=True)
    (rt / "build_id.txt").write_text(bid + "\n", encoding="utf-8")
    return rt


class PrepareTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, *args):
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = prepare.main(list(args))
        return rc, buf.getvalue()

    def test_disc_names_cannot_escape_the_game_folder(self):
        for bad in ("..", ".", "", "a/b", "a\\b", "C:x"):
            self.assertFalse(prepare.safe_component(bad), bad)
        self.assertTrue(prepare.safe_component("default.xbe"))

    def test_relative_paths_are_refused(self):
        rc, out = self.run_main("--game=game", "--data", "data", "--runtime", "rt")
        self.assertEqual(rc, prepare.EXIT_FAILED)
        self.assertIn("absolute", out)

    def test_another_xbe_is_wrong_input_and_writes_nothing_but_the_log(self):
        rt = runtime_with_id(self.root)
        game = self.root / "other"
        game.mkdir()
        (game / "default.xbe").write_bytes(b"XBEH not van helsing")
        data = self.root / "data"
        rc, out = self.run_main("--game=" + str(game), "--data", str(data), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
        self.assertRegex(out.strip().splitlines()[-1], r"^wrong-input game .*not the supported release")
        self.assertEqual(sorted(p.name for p in data.iterdir()), ["logs"])

    def test_missing_game_is_wrong_input(self):
        rt = runtime_with_id(self.root)
        rc, out = self.run_main("--game=" + str(self.root / "nope.iso"), "--data", str(self.root / "d"),
                                "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
        self.assertIn("wrong-input game", out)

    def test_progress_lines_follow_the_protocol(self):
        rt = runtime_with_id(self.root)
        rc, out = self.run_main("--game=" + str(self.root / "nope"), "--data", str(self.root / "d"),
                                "--runtime", str(rt))
        prog = [l for l in out.splitlines() if l.startswith("progress ")]
        self.assertTrue(prog)
        for line in prog:
            frac = float(line.split()[1])
            self.assertTrue(0.0 <= frac <= 1.0, line)

    def _built(self, bid="0.1.0-abc"):
        data = self.root / "data"
        (data / "build").mkdir(parents=True)
        (data / "game").mkdir()
        (data / "game" / "default.xbe").write_bytes(b"x")
        (data / "build" / prepare.GAME_EXE).write_bytes(b"MZ")
        (data / "build" / prepare.MARKER).write_text(json.dumps(
            {"build_id": bid, "xbe_sha256": prepare.sha256_file(data / "game" / "default.xbe")}),
            encoding="utf-8")
        return data

    def test_same_build_from_the_kept_copy_is_already_built(self):
        rt = runtime_with_id(self.root)
        data = self._built()
        digest = prepare.sha256_file(data / "game" / "default.xbe")
        with mock.patch.object(prepare, "SUPPORTED_XBE_SHA256", digest):
            rc, out = self.run_main("--game=" + str(data / "game"), "--data", str(data), "--runtime", str(rt))
        self.assertEqual(rc, 0)
        self.assertTrue(out.strip().endswith("progress 1.000 Already built"))

    def test_reuse_requires_selected_xbe_to_match_the_cached_copy(self):
        rt = runtime_with_id(self.root)
        data = self._built()
        other = self.root / "other"
        other.mkdir()
        (other / "default.xbe").write_bytes(b"second supported build")
        digest = prepare.sha256_file(other / "default.xbe")
        with mock.patch.object(prepare, "check_input", return_value=digest):
            self.assertFalse(prepare._input_matches(other, rt, data))
            (data / "build" / prepare.MARKER).write_text(json.dumps(
                {"build_id": "0.1.0-abc", "xbe_sha256": digest}), encoding="utf-8")
            self.assertTrue(prepare._input_matches(other, rt, data))

    def test_unreadable_cached_xbe_does_not_block_a_valid_replacement(self):
        rt = runtime_with_id(self.root)
        data = self._built()
        cached = data / "game" / "default.xbe"
        old_digest = prepare.sha256_file(cached)
        replacement = self.root / "replacement"
        replacement.mkdir()
        (replacement / "default.xbe").write_bytes(b"alternate XBE")
        real_hash = prepare.sha256_file
        new_digest = real_hash(replacement / "default.xbe")

        def read_hash(path):
            if path == cached:
                raise PermissionError("cannot read cached executable")
            return real_hash(path)

        with mock.patch.object(prepare, "SUPPORTED_XBE_SHA256", old_digest), \
             mock.patch.object(prepare, "USA_XBE_SHA256", new_digest), \
             mock.patch.object(prepare, "sha256_file", side_effect=read_hash), \
             mock.patch.object(prepare, "recompile", side_effect=prepare.StepError("reached rebuild")):
            rc, out = self.run_main("--game", str(replacement), "--data", str(data), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_FAILED)
        self.assertIn("reached rebuild", out)
        self.assertEqual(real_hash(cached), new_digest)
        self.assertFalse((data / "build" / prepare.MARKER).exists())
        self.assertFalse((data / "build" / prepare.GAME_EXE).exists())

    def test_copy_records_selected_digest_and_rejects_a_different_known_build(self):
        rt = runtime_with_id(self.root)
        game = self.root / "game"
        game.mkdir()
        (game / "default.xbe").write_bytes(b"alternate XBE")
        data = self.root / "data"
        digest = prepare.sha256_file(game / "default.xbe")
        with mock.patch.object(prepare, "USA_XBE_SHA256", digest):
            rc, out = self.run_main("--check", "--game", str(game), "--runtime", str(rt))
            self.assertEqual(rc, prepare.EXIT_OK, out)
            self.assertTrue(out.strip().splitlines()[-1].startswith("ok "))
            with self.assertRaisesRegex(prepare.StepError, "changed while they were copied"):
                prepare.copy_game(game, data, rt, 0.0, prepare.SUPPORTED_XBE_SHA256)
            self.assertFalse((data / "game").exists())
            prepare.copy_game(game, data, rt, 0.0, digest)
            self.assertEqual(prepare.sha256_file(data / "game" / "default.xbe"), digest)

    def test_europe_uses_its_own_hashed_sources_and_host_object(self):
        rt = runtime_with_id(self.root)
        game = self.root / "eu"
        game.mkdir()
        (game / "default.xbe").write_bytes(b"European build")
        digest = prepare.sha256_file(game / "default.xbe")
        gen = self.root / "generated"
        gen.mkdir()
        src = gen / "recomp_0000.c"
        src.write_bytes(b"int eu;")
        sdk = rt / "sdk" / "lib"
        sdk.mkdir(parents=True)
        (sdk / "main-eu-au.o").write_bytes(b"european host")
        (rt / "gen_hashes-eu-au.json").write_text(json.dumps({src.name: prepare.sha256_file(src)}))
        (rt / "gen_hashes.json").write_text(json.dumps({src.name: "0" * 64}))
        with mock.patch.object(prepare, "EU_XBE_SHA256", digest, create=True):
            rc, out = self.run_main("--check", "--game", str(game), "--runtime", str(rt))
            self.assertEqual(rc, prepare.EXIT_OK, out)
            self.assertIn("Europe/Australia", out)
            self.assertEqual(prepare.verify_generated(gen, rt, digest), [src])
            with self.assertRaisesRegex(prepare.StepError, "1 different"):
                prepare.verify_generated(gen, rt, prepare.USA_XBE_SHA256)
            self.assertEqual(prepare.profile_link_objects(["main.o", "common.o"], digest),
                             ["main-eu-au.o", "common.o"])
            self.assertEqual(prepare.profile_link_objects(["main.o", "common.o"], prepare.USA_XBE_SHA256),
                             ["main.o", "common.o"])
            (sdk / "main-eu-au.o").unlink()
            rc, out = self.run_main("--game", str(game), "--runtime", str(rt), "--data", str(self.root / "data"))
            self.assertEqual(rc, prepare.EXIT_FAILED, out)
            self.assertIn("incomplete", out)
            self.assertFalse((self.root / "data" / "build").exists())

    def test_new_release_removes_the_old_marker_before_building(self):
        rt = runtime_with_id(self.root, "0.2.0-new")
        data = self._built("0.1.0-old")
        with mock.patch.object(prepare, "check_input"), \
             mock.patch.object(prepare, "copy_game"), \
             mock.patch.object(prepare, "recompile", side_effect=prepare.StepError("stop here")):
            rc, out = self.run_main("--game=" + str(data / "game"), "--data", str(data), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_FAILED)
        self.assertFalse((data / "build" / prepare.MARKER).exists(), "a cut-short build must not look finished")

    def test_generated_code_must_match_the_tested_hashes(self):
        rt = runtime_with_id(self.root)
        gen = self.root / "gen"
        gen.mkdir()
        (gen / "recomp_0000.c").write_bytes(b"int a;")
        (rt / "gen_hashes.json").write_text(json.dumps(
            {"recomp_0000.c": prepare.hashlib.sha256(b"int b;").hexdigest()}), encoding="utf-8")
        with redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(prepare.StepError, "1 different"):
                prepare.verify_generated(gen, rt)
        (rt / "gen_hashes.json").write_text(json.dumps(
            {"recomp_0000.c": prepare.hashlib.sha256(b"int a;").hexdigest()}), encoding="utf-8")
        self.assertEqual([p.name for p in prepare.verify_generated(gen, rt)], ["recomp_0000.c"])

    def _xiso(self, files):
        """A minimal XDVDFS image: descriptor at sector 32, flat root at 33, data from 40."""
        import struct
        sector, blobs, dirents = 40, [], b""
        for name, body in files:
            n = name.encode("ascii")
            ent = struct.pack("<HHIIBB", 0, 0, sector, len(body), 0, len(n)) + n
            dirents += ent + b"\0" * (-len(ent) % 4)
            blobs.append((sector, body))
            sector += (len(body) + 2047) // 2048 or 1
        img = bytearray(sector * 2048)
        img[32 * 2048:32 * 2048 + 20] = b"MICROSOFT*XBOX*MEDIA"
        img[32 * 2048 + 0x14:32 * 2048 + 0x1C] = struct.pack("<II", 33, 2048)
        root = dirents + b"\xff" * (2048 - len(dirents))
        img[33 * 2048:34 * 2048] = root
        for s, body in blobs:
            img[s * 2048:s * 2048 + len(body)] = body
        p = self.root / "disc.iso"
        p.write_bytes(bytes(img))
        return p

    def _runtime_with_toolkit(self):
        rt = runtime_with_id(self.root)
        tk = Path(__file__).resolve().parents[2] / "tools" / "xboxrecomp"
        if not (tk / "tools" / "xiso" / "xdvdfs.py").is_file():
            self.skipTest("tools/xboxrecomp is not checked out")
        import shutil
        shutil.copytree(tk / "tools" / "xiso", rt / "toolkit" / "tools" / "xiso")
        (rt / "toolkit" / "tools" / "__init__.py").write_text("", encoding="utf-8")
        return rt

    def test_disc_image_of_another_game_is_wrong_input(self):
        rt = self._runtime_with_toolkit()
        iso = self._xiso([("default.xbe", b"XBEH other game")])
        rc, out = self.run_main("--game=" + str(iso), "--data", str(self.root / "d"), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
        self.assertIn("not the supported release", out)

    def test_unknown_xbe_reports_the_same_digest_from_image_and_folder(self):
        rt = self._runtime_with_toolkit()
        xbe = b"XBEH unrecognized revision"
        digest = prepare.hashlib.sha256(xbe).hexdigest()
        iso = self._xiso([("default.xbe", xbe)])
        folder = self.root / "private folder"
        folder.mkdir()
        (folder / "default.xbe").write_bytes(xbe)
        for source, kind in ((iso, "disc-image"), (folder, "folder")):
            with self.subTest(kind=kind):
                data = self.root / (kind + "-data")
                args = ("--game=" + str(source), "--runtime", str(rt))
                diagnostic = f"Copy check: input={kind} xbe_bytes={len(xbe)} xbe_sha256={digest}"
                if kind == "disc-image":
                    diagnostic += f" image_bytes={iso.stat().st_size}"
                rc, out = self.run_main(*args, "--data", str(data))
                self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
                self.assertNotIn("Copy check:", out)
                log = (data / "logs" / "prepare.log").read_text(encoding="utf-8")
                self.assertIn(diagnostic, log)
                self.assertNotIn(str(source), log)
                self.assertNotIn("worldwide", log.lower())
                self.assertEqual([p.name for p in data.iterdir()], ["logs"])
                rc, out = self.run_main("--check", *args)
                self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
                self.assertIn(diagnostic, out.splitlines()[0])
                self.assertTrue(out.splitlines()[-1].startswith("wrong-input game "))
                self.assertNotIn(str(source), out)

    def test_not_a_disc_image_is_wrong_input(self):
        rt = self._runtime_with_toolkit()
        junk = self.root / "junk.iso"
        junk.write_bytes(b"\0" * 100000)
        rc, out = self.run_main("--game=" + str(junk), "--data", str(self.root / "d"), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
        self.assertIn("not an Xbox disc image", out)

    def test_disc_image_is_unpacked_and_unsafe_names_are_skipped(self):
        rt = self._runtime_with_toolkit()
        xbe = b"XBEH pretend supported"
        iso = self._xiso([("default.xbe", xbe), ("..", b"escape"), ("readme.txt", b"hi" * 3000)])
        data = self.root / "d"
        data.mkdir()
        digest = prepare.hashlib.sha256(xbe).hexdigest()
        with mock.patch.object(prepare, "SUPPORTED_XBE_SHA256", digest), redirect_stdout(io.StringIO()) as buf:
            prepare.check_input(iso, rt, self.root / "tmp")
            prepare.copy_game(iso, data, rt, 0.0, digest)
        self.assertEqual((data / "game" / "default.xbe").read_bytes(), xbe)
        self.assertEqual((data / "game" / "readme.txt").read_bytes(), b"hi" * 3000)
        self.assertFalse((data / "game.partial").exists())
        self.assertIn("skipping unsafe disc path", buf.getvalue())
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ["d", "disc.iso", "runtime", "tmp"])

    def test_check_only_refuses_another_game_and_writes_nothing(self):
        rt = self._runtime_with_toolkit()
        iso = self._xiso([("default.xbe", b"XBEH other game")])
        before = sorted(p.name for p in self.root.iterdir())
        rc, out = self.run_main("--check", "--game=" + str(iso), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_WRONG_INPUT)
        self.assertRegex(out.strip().splitlines()[-1], r"^wrong-input game .*not the supported release")
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), before)

    def test_check_only_accepts_the_supported_copy(self):
        rt = self._runtime_with_toolkit()
        xbe = b"XBEH pretend supported"
        iso = self._xiso([("default.xbe", xbe)])
        before = sorted(p.name for p in self.root.iterdir())
        with mock.patch.object(prepare, "SUPPORTED_XBE_SHA256", prepare.hashlib.sha256(xbe).hexdigest()):
            rc, out = self.run_main("--check", "--game=" + str(iso), "--runtime", str(rt))
        self.assertEqual(rc, prepare.EXIT_OK)
        self.assertEqual(out.strip().splitlines()[-1], "ok " + prepare.RELEASE_NAME)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), before)

    def test_check_only_needs_no_data_folder_but_a_full_run_does(self):
        rc, out = self.run_main("--game=" + str(self.root / "x.iso"), "--runtime", str(self.root))
        self.assertEqual(rc, prepare.EXIT_FAILED)
        self.assertIn("--data", out)

    def test_manifest_done_file_is_the_marker_written_last(self):
        m = json.loads((Path(__file__).resolve().parents[2] / "recomplauncher.json").read_text(encoding="utf-8"))
        self.assertEqual(m["prepare"]["done"], ["{data}/build/" + prepare.MARKER])
        self.assertTrue(m["prepare"]["keeps_copy"])
        self.assertEqual(m["folders"]["game"][0]["path"], "{data}/game")

    def test_manifest_play_opens_the_options_window(self):
        m = json.loads((Path(__file__).resolve().parents[2] / "recomplauncher.json").read_text(encoding="utf-8"))
        self.assertEqual(m["start"]["args"], ["--options", "--game={data}/game", "--data", "{data}"])


if __name__ == "__main__":
    unittest.main()

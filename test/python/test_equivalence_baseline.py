"""Manifest resolution with authored archives, never an implicit game install."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence.baseline import build_baseline, normalize_virtual, ARCHIVES, BINARIES
from scripts.equivalence.contracts import validate_baseline


class FakeArchive:
    def __init__(self, contents=None, listed=None, broken=False):
        self.contents = contents or {}
        self.listed = list(self.contents) if listed is None else listed
        self.broken = broken
        self.has_listfile = not broken
        self.closed = False

    def namelist(self, extra_names=()):
        if self.broken:
            raise OSError("unreadable listfile")
        return self.listed + [n for n in extra_names if self.has(n)]

    def has(self, name):
        return name.lower() in {n.lower() for n in self.contents}

    def read(self, name, required=False):
        return next((v for k, v in self.contents.items() if k.lower() == name.lower()), None)

    def close(self):
        self.closed = True


class BaselineTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="authored game ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for name in ARCHIVES + BINARIES:
            (self.root / name).write_bytes(name.encode())
        # Authored identity marker; no executable code is present or executed.
        (self.root / "Game.exe").write_bytes(struct.pack("<IIII", 0xFEEF04BD, 0x10000,
                                                      0x10000, (13 << 16) | 60))
        self.archives = {n: FakeArchive() for n in ARCHIVES}

    def build(self, extra=()):
        with patch.dict(sys.modules, {"mpyq": None}):
            return build_baseline(self.root, list(extra),
                                  reader_factory=lambda path: self.archives[path.name.lower()])

    def test_patch_wins_and_case_variants_deduplicate(self):
        name = r"data\global\tiles\test.dt1"
        self.archives[ARCHIVES[0]] = FakeArchive({name.upper(): b"patch"})
        self.archives[ARCHIVES[2]] = FakeArchive({name: b"base"})
        manifest = self.build()
        validate_baseline(manifest)
        self.assertEqual(1, len(manifest["assets"]))
        asset = manifest["assets"][name]
        self.assertEqual(ARCHIVES[0], asset["archive"])
        self.assertEqual(hashlib.sha256(b"patch").hexdigest(), asset["sha256"])
        self.assertIn(name.upper(), asset["spellings"])
        self.assertTrue(all(a.closed for a in self.archives.values()))

    def test_overlays_and_mixed_repository_assets_are_not_read(self):
        (self.root / "mod.mpq").write_bytes(b"overlay")
        (self.root / "data").mkdir()
        (self.root / "data" / "fake.ds1").write_bytes(b"loose override")
        result = self.build()
        self.assertEqual(list(ARCHIVES), [a["name"] for a in result["archives"]])
        self.assertEqual({}, result["assets"])
        self.assertFalse(result["render"]["overlays"])
        self.assertFalse(result["render"]["preferences"])

    def test_changed_binary_or_archive_changes_identity(self):
        original = self.build()["digest"]
        for name in ("D2CMP.dll", ARCHIVES[0]):
            path = self.root / name
            before = path.read_bytes()
            path.write_bytes(before + b"changed")
            self.assertNotEqual(original, self.build()["digest"])
            path.write_bytes(before)

    def test_missing_required_files_fail(self):
        for name in (ARCHIVES[0], "D2Common.dll"):
            with self.subTest(name=name):
                path = self.root / name
                before = path.read_bytes()
                path.unlink()
                with self.assertRaises(ValueError):
                    self.build()
                path.write_bytes(before)

    def test_wrong_game_version_is_refused(self):
        (self.root / "Game.exe").write_bytes(b"not the identified version")
        with self.assertRaises(ValueError):
            self.build()

    def test_unreadable_listfile_is_partial_and_named_paths_still_resolve(self):
        name = r"data\global\tiles\unlisted.dt1"
        self.archives[ARCHIVES[0]] = FakeArchive({name: b"known"}, broken=True)
        result = self.build([name])
        self.assertIn(name, result["assets"])
        self.assertFalse(result["enumeration"]["complete"])
        self.assertFalse(result["required_ready"])
        self.assertTrue(result["enumeration"]["limitations"])

    def test_supplementary_path_can_resolve_without_being_listed(self):
        name = r"data\global\tiles\hidden.dt1"
        self.archives[ARCHIVES[0]] = FakeArchive({name: b"hidden"}, listed=[])
        self.assertIn(name, self.build([name])["assets"])

    def test_unsafe_member_names_are_refused(self):
        for name in (r"..\escape.ds1", r"C:\escape.ds1", "/escape.ds1", r"data\..\escape.ds1"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                normalize_virtual(name)
        self.archives[ARCHIVES[0]] = FakeArchive({r"..\escape.ds1": b"bad"})
        with self.assertRaises(ValueError):
            self.build()
        self.assertFalse((self.root.parent / "escape.ds1").exists())

    def test_ds1_dimensions_and_dependency_inventory(self):
        name = r"data\global\tiles\test.ds1"
        dependency = r"data\global\tiles\act1\test.dt1"
        ds1 = struct.pack("<6i", 18, 1, 2, 0, 0, 1) + dependency.encode() + b"\0"
        self.archives[ARCHIVES[2]] = FakeArchive({name: ds1, dependency: b"tile"})
        result = self.build()
        self.assertEqual({"version": 18, "width": 2, "height": 3}, result["assets"][name]["dimensions"])
        self.assertEqual([dependency], result["assets"][name]["dependencies"])
        self.assertEqual(1, result["counts"][".ds1"])

    def test_declared_missing_input_is_visible(self):
        name = r"data\global\tiles\missing.ds1"
        result = self.build([name])
        self.assertIn(name, result["unresolved"])
        self.assertFalse(result["required_ready"])

    def test_table_file_count_is_not_a_filename(self):
        table = r"data\global\excel\lvlprest.txt"
        name = r"data\global\tiles\act1\test.ds1"
        self.archives[ARCHIVES[2]] = FakeArchive({
            table: b"Name\tFiles\tFile1\r\nexample\t1\tact1/test.ds1\r\n",
            name: struct.pack("<3i", 1, 0, 0)})
        result = self.build()
        self.assertEqual([name], result["assets"][table]["dependencies"])
        self.assertEqual([], result["unresolved"])


if __name__ == "__main__":
    unittest.main()

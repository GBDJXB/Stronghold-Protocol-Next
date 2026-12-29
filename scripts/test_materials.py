"""Synthetic checks for scripts/materials.py. Run: python -X utf8 -m unittest scripts/test_materials.py"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import materials as m  # noqa: E402


class MaterialsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.captures, self.drive = self.root / "captures", self.root / "drive"
        self.drive.mkdir()
        self.pkg = self.captures / "packs" / "a"
        (self.pkg / "frames").mkdir(parents=True)
        (self.pkg / "manifest.json").write_bytes(b"{}")
        (self.pkg / "frames" / "图 1.jpg").write_bytes(b"\xff" * 5000)
        self.store = m.Store(self.captures, self.root / "materials", self.drive)
        self.offline = m.Store(self.captures, self.root / "materials", None)

    def archived(self):
        self.store.index("packs/a")
        self.store.archive("packs/a")

    def test_archived_folder_stays_readable_at_its_old_path(self):
        self.archived()
        self.assertTrue(self.pkg.is_junction())
        self.assertEqual((self.pkg / "frames" / "图 1.jpg").read_bytes(), b"\xff" * 5000)
        self.assertEqual([p.name for p in self.pkg.parent.iterdir()], ["a"])
        self.assertEqual(self.store.status(True), [("packs/a", "drive", [])])
        self.store.archive("packs/a")  # repeating it is harmless

    def test_archived_file_leaves_no_local_copy(self):
        (self.captures / "z.zip").write_bytes(b"zip")
        self.store.index("z.zip")
        self.store.archive("z.zip")
        self.assertFalse((self.captures / "z.zip").exists())
        self.assertEqual(self.store.status(True), [("z.zip", "drive", [])])

    def test_original_survives_when_it_no_longer_matches_the_manifest(self):
        self.store.index("packs/a")
        (self.pkg / "manifest.json").write_bytes(b"[]")
        with self.assertRaisesRegex(m.Refused, "changed file manifest.json"):
            self.store.archive("packs/a")
        self.assertFalse(self.pkg.is_junction())
        self.assertEqual((self.pkg / "manifest.json").read_bytes(), b"[]")

    def test_original_survives_a_damaged_copy(self):
        self.store.index("packs/a")
        real = m.subprocess.run

        def damaged(*args, **kwargs):
            result = real(*args, **kwargs)
            (self.drive / "packs/a/manifest.json").write_bytes(b"[]")
            return result
        m.subprocess.run = damaged
        self.addCleanup(setattr, m.subprocess, "run", real)
        with self.assertRaisesRegex(m.Refused, "original is untouched"):
            self.store.archive("packs/a")
        self.assertFalse(self.pkg.is_junction())
        self.assertEqual((self.pkg / "manifest.json").read_bytes(), b"{}")

    def test_unknown_files_on_the_drive_are_not_overwritten(self):
        self.store.index("packs/a")
        (self.drive / "packs/a").mkdir(parents=True)
        (self.drive / "packs/a/other.txt").write_bytes(b"x")
        with self.assertRaisesRegex(m.Refused, "not in the manifest"):
            self.store.archive("packs/a")
        self.assertTrue((self.pkg / "manifest.json").is_file())

    def test_disconnected_drive_is_offline_not_missing(self):
        self.archived()
        self.drive.rename(self.root / "unplugged")
        self.assertEqual(self.offline.status(False), [("packs/a", "offline", [])])
        with self.assertRaisesRegex(m.Refused, "not connected"):
            self.offline.archive("packs/a")

    def test_link_follows_a_new_drive_letter(self):
        self.archived()
        moved = self.root / "other-letter"
        self.drive.rename(moved)
        store = m.Store(self.captures, self.root / "materials", moved)
        self.assertEqual(store.status(False)[0][2], ["junction is broken; run link"])
        self.assertEqual(store.link(), ["packs/a"])
        self.assertEqual(store.status(True), [("packs/a", "drive", [])])

    def test_verify_finds_a_damaged_file_of_the_same_size(self):
        self.archived()
        (self.drive / "packs/a/manifest.json").write_bytes(b"[]")
        self.assertEqual(self.store.status(False)[0][2], [])
        self.assertEqual(self.store.status(True)[0][2], ["changed file manifest.json"])

    def test_paths_outside_captures_are_refused(self):
        for item in ("../x", "a/../../x", "C:/x", "", "/x"):
            with self.subTest(item=item), self.assertRaises(m.Refused):
                self.store.index(item)


if __name__ == "__main__":
    unittest.main()

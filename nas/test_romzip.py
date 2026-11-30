"""Run from the repository with python nas/test_romzip.py."""
import tempfile
import unittest
import warnings
import zipfile
from pathlib import Path

from romzip import ZipProblem, index_zip, read_member


class ZipCartridges(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "合集.ZIP"
        self.rom = (Path(__file__).resolve().parents[1] / "demo" / "StarTrail.nes").read_bytes()

    def test_multiple_entries_are_read_individually(self):
        with warnings.catch_warnings(), zipfile.ZipFile(self.path, "w", zipfile.ZIP_DEFLATED) as archive:
            warnings.simplefilter("ignore", UserWarning)
            archive.writestr("一组/测试.NES", self.rom)
            archive.writestr("二组/测试.NES", self.rom + b"second")
            archive.writestr("二组/测试.NES", self.rom + b"third")
            archive.writestr("说明.txt", "demo")
            archive.writestr("__MACOSX/._测试.nes", b"metadata")
        with self.path.open("rb") as handle:
            members, issues = index_zip(handle)
            self.assertEqual(issues, [])
            self.assertEqual([m.name for m in members], ["一组/测试.NES", "二组/测试.NES", "二组/测试.NES"])
            self.assertEqual([read_member(handle, m) for m in members], [self.rom, self.rom+b"second", self.rom+b"third"])
        with zipfile.ZipFile(self.path, "w") as archive:
            archive.writestr("新游戏.nes", self.rom)
        with self.path.open("rb") as handle, self.assertRaisesRegex(ZipProblem, "重新扫描"):
            read_member(handle, members[0])

    def test_legacy_chinese_name_and_stored_member(self):
        with zipfile.ZipFile(self.path, "w") as archive:
            archive.writestr("AAAA.nes", self.rom)
        self.path.write_bytes(self.path.read_bytes().replace(b"AAAA.nes", "中文.nes".encode("gbk")))
        with self.path.open("rb") as handle:
            members, issues = index_zip(handle)
            self.assertEqual((members[0].name, issues), ("中文.nes", []))
            self.assertEqual(read_member(handle, members[0]), self.rom)

    def test_bad_or_unsupported_games_leave_other_entries_available(self):
        with zipfile.ZipFile(self.path, "w") as archive:
            archive.writestr("可以启动.nes", self.rom)
            archive.writestr("空文件.nes", b"")
            archive.writestr("其他方式.nes", self.rom, compress_type=zipfile.ZIP_BZIP2)
        with self.path.open("rb") as handle:
            members, issues = index_zip(handle)
            self.assertEqual(len(issues), 2)
            self.assertEqual([m.name for m in members], ["可以启动.nes"])
        self.path.write_bytes(b"unfinished copy")
        with self.path.open("rb") as handle, self.assertRaises(ZipProblem):
            index_zip(handle)


if __name__ == "__main__":
    unittest.main()

"""Tests for scripts/equivalence/sw_runtime.py (fake trees; no game data, no editor)."""

import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts.equivalence import sw_runtime as sw  # noqa: E402


class IniTests(unittest.TestCase):
    def test_ini_is_windowed_and_names_the_renderer(self):
        t = sw.ini_text(archives={"d2data": r"C:\x\d2data.mpq"}, renderer="software",
                        zoom="1:16", width=1920, height=1080)
        self.assertIn("full_screen = NO\n", t)
        self.assertIn("renderer = software\n", t)
        self.assertIn("default_zoom = 1:16\n", t)
        self.assertIn("screen_width = 1920\n", t)
        self.assertIn("screen_height = 1080\n", t)
        self.assertIn("d2data = C:\\x\\d2data.mpq\n", t)
        self.assertIn("d2exp = \n", t)
        sw.assert_windowed(t)

    def test_ini_never_enables_project_diablo_2_unless_asked(self):
        t = sw.ini_text(archives={}, renderer="gpu")
        self.assertIn("use_pd2 = no\n", t)
        self.assertIn("pd2_dir =\n", t)
        self.assertIn("use_pd2 = yes\n", sw.ini_text(archives={}, renderer="gpu", use_pd2="yes"))
        with self.assertRaises(sw.RuntimeSetupError):
            sw.ini_text(archives={}, renderer="gpu", use_pd2="maybe")

    def test_assert_windowed_refuses_fullscreen_or_missing(self):
        for bad in ("full_screen = YES\n", "screen_width = 800\n",
                    "full_screen = NO\nfull_screen = YES\n", "full_screen =\n"):
            with self.assertRaises(sw.RuntimeSetupError, msg=bad):
                sw.assert_windowed(bad)

    def test_bad_renderer_or_zoom_is_refused(self):
        with self.assertRaises(sw.RuntimeSetupError):
            sw.ini_text(archives={}, renderer="vulkan")
        with self.assertRaises(sw.RuntimeSetupError):
            sw.ini_text(archives={}, renderer="gpu", zoom="3:1")


class BuildTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        base = Path(self.tmp.name)
        self.bin = base / "bin"
        self.bin.mkdir()
        self.exe = self.bin / "ds1edit.exe"
        self.exe.write_bytes(b"MZ")
        (self.bin / "a.dll").write_bytes(b"dll")
        (self.bin / "notes.txt").write_text("not copied")
        (self.bin / "allegro5.cfg").write_text("[graphics]\ndriver=direct3d\n")
        self.assets = base / "assets"
        (self.assets / "editor").mkdir(parents=True)
        (self.assets / "editor" / "ds1edit.dt1").write_bytes(b"dt1")
        (self.assets / "editor" / "pal0.bin").write_bytes(b"stale")
        (self.assets / "editor" / "cmap2_0_0_x_g22.bin").write_bytes(b"stale")
        (self.assets / "tiles" / "ACT1").mkdir(parents=True)
        (self.assets / "tiles" / "ACT1" / "x.ds1").write_bytes(b"big")
        (self.assets / "act1_town.ini").write_text("; comment\n1 1 assets/tiles/ACT1/TOWN/townE1.ds1\n")
        self.rt = base / "rt"
        self.ini = sw.ini_text(archives={}, renderer="software")

    def tearDown(self):
        self.tmp.cleanup()

    def test_build_copies_exe_libs_assets_and_writes_the_ini(self):
        exe, env = sw.build(self.rt, self.exe, self.ini, assets_dir=self.assets)
        self.assertEqual(self.rt / "ds1edit.exe", exe)
        self.assertTrue((self.rt / "a.dll").is_file())
        self.assertFalse((self.rt / "notes.txt").exists())
        self.assertTrue((self.rt / "assets" / "editor" / "ds1edit.dt1").is_file())
        self.assertFalse((self.rt / "assets" / "editor" / "pal0.bin").exists())
        self.assertFalse((self.rt / "assets" / "editor" / "cmap2_0_0_x_g22.bin").exists())
        self.assertFalse((self.rt / "assets" / "tiles").exists())
        self.assertEqual(self.ini, (self.rt / sw.INI_NAME).read_text(encoding="ascii"))
        self.assertIn("direct3d", (self.rt / "allegro5.cfg").read_text())
        self.assertEqual(str(self.rt / "appdata"), env["APPDATA"])

    def test_build_refuses_a_fullscreen_ini_before_touching_disk(self):
        with self.assertRaises(sw.RuntimeSetupError):
            sw.build(self.rt, self.exe, "full_screen = YES\n", assets_dir=self.assets)
        self.assertFalse(self.rt.exists())

    def test_soft_device_forces_opengl(self):
        if os.name == "nt":
            with self.assertRaises(sw.RuntimeSetupError):
                sw.build(self.rt, self.exe, self.ini, device="llvmpipe", assets_dir=self.assets)
            gl = Path(self.tmp.name) / "mesa"
            gl.mkdir()
            (gl / "opengl32.dll").write_bytes(b"mesa")
            (gl / "libgallium_wgl.dll").write_bytes(b"mesa")
            _, env = sw.build(self.rt, self.exe, self.ini, device="llvmpipe",
                              soft_gl_dir=gl, assets_dir=self.assets)
            self.assertEqual(b"mesa", (self.rt / "opengl32.dll").read_bytes())
            self.assertTrue((self.rt / "libgallium_wgl.dll").is_file())
        else:
            _, env = sw.build(self.rt, self.exe, self.ini, device="llvmpipe",
                              assets_dir=self.assets)
            self.assertEqual("1", env["LIBGL_ALWAYS_SOFTWARE"])
        self.assertIn("driver=opengl", (self.rt / "allegro5.cfg").read_text())
        self.assertEqual("llvmpipe", env["GALLIUM_DRIVER"])

    def test_headless_args_use_the_first_map_entry(self):
        args = sw.headless_args("act1_town", "1:1", "out.bmp", indices="out.idx",
                                assets_dir=self.assets)
        self.assertEqual(["assets/tiles/ACT1/TOWN/townE1.ds1", "1", "1", "--zoom=1:1",
                          "--headless", "out.bmp", "--headless-indices=out.idx"], args)


class ParseTests(unittest.TestCase):
    def test_parse_renderer_line(self):
        text = 'x\nrenderer: software (renderer = auto, device "llvmpipe (LLVM 15, 256 bits)")\ny\n'
        self.assertEqual({"active": "software", "setting": "auto",
                          "device": "llvmpipe (LLVM 15, 256 bits)"}, sw.parse_renderer(text))
        self.assertIsNone(sw.parse_renderer("nothing here"))

    def test_device_ok(self):
        info = {"active": "software", "setting": "software", "device": "llvmpipe (LLVM 15)"}
        self.assertTrue(sw.device_ok("native", None)[0])
        self.assertTrue(sw.device_ok("llvmpipe", info)[0])
        self.assertFalse(sw.device_ok("warp", info)[0])
        self.assertFalse(sw.device_ok("llvmpipe", None)[0])
        warp = dict(info, device="D3D12 (Microsoft Basic Render Driver)")
        self.assertTrue(sw.device_ok("warp", warp)[0])

    def test_selftest_args(self):
        self.assertEqual(["assets/act1_town.ini", "--selftest=30", "--selftest-shot=s.png",
                          "--selftest-indices=f.idx", "--deterministic", "--uncapped",
                          "--zoom=1:16"],
                         sw.selftest_args("act1_town", 30, "s.png", indices="f.idx",
                                          deterministic=True, uncapped=True, zoom="1:16"))

    def test_find_archives_is_case_insensitive(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "D2DATA.MPQ").write_bytes(b"x")
            (Path(d) / "d2exp.mpq").write_bytes(b"x")
            found = sw.find_archives(Path(d))
            self.assertEqual({"d2data", "d2exp"}, set(found))
        self.assertEqual({}, sw.find_archives(Path(d) / "missing"))


if __name__ == "__main__":
    unittest.main()

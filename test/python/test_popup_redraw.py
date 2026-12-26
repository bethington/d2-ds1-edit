"""A right-click popup must redraw the frame behind it on every pass.

After al_flip_display() the backbuffer holds an older frame or nothing at all.
The quick tile menu and the area browser's right-click menu drew only themselves
before each flip, so on Linux the window alternated between two pictures: the
highlight jumped between two cells (#51), or the map blinked to black (#52).
Both loops need a display and a held button, which no headless test has, so the
order is pinned in the source, as test_delete_key_routing.py does.
"""

import pathlib
import re
import unittest

SRC = pathlib.Path(__file__).resolve().parents[2] / "src"
COMMENTS = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)


def code(path):
    """The file's text with C comments removed."""
    return COMMENTS.sub("", (SRC / path).read_text(encoding="utf-8"))


def popup_loops(text):
    """The bodies of the `while (!menu_done)` loops, found by their indent."""
    return [match.group(2) for match in re.finditer(
        r"^( *)while \(!menu_done\)\n\1\{\n(.*?)^\1\}", text, re.MULTILINE | re.DOTALL)]


class PopupRedrawTests(unittest.TestCase):
    def check_loop(self, path):
        loops = popup_loops(code(path))
        self.assertEqual(len(loops), 1, f"expected one popup loop in {path}")
        body = loops[0]
        self.assertEqual(body.count("al_flip_display("), 1)
        self.assertIn("misc_compose_screen(", body)
        compose = body.index("misc_compose_screen(")
        self.assertLess(compose, body.index("al_draw_"))
        self.assertLess(compose, body.index("al_flip_display("))

    def test_quick_tile_menu(self):
        self.check_loop("ui/tile_picker.c")

    def test_area_browser_right_click_menu(self):
        self.check_loop("ui/interface.c")

    def test_composing_a_frame_does_not_show_it(self):
        match = re.search(r"^void misc_compose_screen\([^)]*\)\n\{\n(.*?)^\}", code("misc.c"),
                          re.MULTILINE | re.DOTALL)
        self.assertIsNotNone(match)
        body = match.group(1)
        self.assertNotIn("al_flip_display(", body)
        self.assertLess(body.index("al_set_target_backbuffer("),
                        body.index("al_clear_to_color("))
        self.assertIn("glb_ds1edit.screen_buff", body)


if __name__ == "__main__":
    unittest.main()

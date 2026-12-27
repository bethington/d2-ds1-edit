"""A click on a side panel or bar must not reach the map behind it.

test_input_edges.c covers who owns a press. The main loop that asks needs a
display, so this pins that it asks before anything acts on either button.
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
INTERFACE = re.sub(r"/\*.*?\*/|//[^\n]*", "",
                   (ROOT / "src" / "ui" / "interface.c").read_text(encoding="utf-8"),
                   flags=re.DOTALL)
LOOP = INTERFACE[INTERFACE.index("void interfac_user_handler("):]


class PanelClickTests(unittest.TestCase):
    def test_a_press_on_a_panel_is_dropped_before_the_map_sees_it(self):
        sampled = LOOP.index("old_mouse_b = a5_mouse_b;")
        for button, bit in (("left", 1), ("right", 2)):
            with self.subTest(button=button):
                asked = LOOP.index(f"{button}_on_map = input_press_on_map(", sampled)
                dropped = re.search(rf"if \(!{button}_on_map\)\s*old_mouse_b &= ~{bit};", LOOP)
                self.assertIsNotNone(dropped)
                self.assertLess(asked, dropped.start())
                for user in ("editobj_handler(", "tile_picker_place_brush(",
                             "edittile_paste_final(", "tile_picker_popup_run(",
                             "wedit_test(", "wbits_main("):
                    self.assertLess(dropped.end(), LOOP.index(user), user)

    def test_painting_uses_the_press_the_map_owns(self):
        paint = LOOP[LOOP.index("tp_last_paint_x = -1"):LOOP.index("tile_picker_place_brush(")]
        self.assertIn("old_mouse_b & 1", paint)
        self.assertNotIn("a5_mouse_b", paint)
        self.assertIn("!interface_pointer_over_ui()", paint)

    def test_the_panel_is_looked_up_before_its_click_can_close_it(self):
        looked_up = LOOP.index("over_ui = interface_pointer_over_ui();")
        self.assertLess(looked_up, LOOP.index("area_browser_sidebar_click("))
        self.assertLess(looked_up, LOOP.index("props_panel_click("))

    def test_both_side_panels_and_every_bar_count(self):
        body = re.search(r"^static int interface_pointer_over_ui\(void\)\n\{\n(.*?)^\}",
                         INTERFACE, re.MULTILINE | re.DOTALL)
        self.assertIsNotNone(body)
        for part in ("sidebar_visible", "props_panel_visible", "y < ui_top_bar_height()",
                     "y >= ui_h() - UI_BAR_H"):
            self.assertIn(part, body.group(1))


if __name__ == "__main__":
    unittest.main()

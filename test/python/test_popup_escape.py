"""Escape in a right-click popup closes the popup and nothing else.

The main loop quits on key_hit(KEY_ESC). The quick tile menu polled the keyboard
without draining the queue, so the press that cancelled it was still waiting for
the main loop. The area browser's menu did drain it, but returned with the press
still marked as new, in the same pass that then checks for quitting. Both loops
need a display, so the calls that prevent it are pinned in the source.
"""

import pathlib
import re
import unittest

SRC = pathlib.Path(__file__).resolve().parents[2] / "src"
COMMENTS = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)


def popup(path):
    """The one `while (!menu_done)` body in the file, and the code after it."""
    text = COMMENTS.sub("", (SRC / path).read_text(encoding="utf-8"))
    loops = list(re.finditer(r"^( *)while \(!menu_done\)\n\1\{\n(.*?)^\1\}\n", text,
                             re.MULTILINE | re.DOTALL))
    if len(loops) != 1:
        raise AssertionError(f"expected one popup loop in {path}, found {len(loops)}")
    return loops[0].group(2), text[loops[0].end():]


class PopupEscapeTests(unittest.TestCase):
    def test_both_popups_drain_the_queue_and_forget_the_press(self):
        for path in ("ui/tile_picker.c", "ui/interface.c"):
            with self.subTest(path=path):
                body, after = popup(path)
                self.assertIn("input_pump();", body)
                self.assertTrue(after.lstrip().startswith("input_suppress_held();"),
                                "the first thing after the loop must clear the press")

    def test_cancelling_the_tile_menu_places_nothing_and_keeps_it_closed(self):
        body, _ = popup("ui/tile_picker.c")
        cancel = re.search(r"if \(key_hit\(KEY_ESC\) \|\| a5_display_closed\)\s*\{(.*?)\}",
                           body, re.DOTALL)
        self.assertIsNotNone(cancel)
        for step in ("hover_idx = -1;", "menu_done = 1;", "tp_wait_right_release();"):
            self.assertIn(step, cancel.group(1))

    def test_closing_the_window_does_not_reopen_the_tile_menu(self):
        # The pass that accepts the close still runs to its end, and the button
        # that opened the menu is still down.
        _, after = popup("ui/interface.c")
        opened = after.index("tile_picker_popup_run(")
        guard = after.rindex("old_mouse_b & 2", 0, opened)
        self.assertTrue(after[guard:].startswith("old_mouse_b & 2) && !done)"))


if __name__ == "__main__":
    unittest.main()

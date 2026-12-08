"""Tests for scripts/ci/tidy_changed.py: splitting and filtering clang-tidy output.

No clang-tidy or git needed: the output is hand-written.
"""

import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts.ci import tidy_changed as tc  # noqa: E402


class TidyTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.c = os.path.join(self.root, "src", "misc.c")
        self.h = os.path.join(self.root, "src", "misc.h")

    def tearDown(self):
        self.tmp.cleanup()

    def output(self):
        return "\n".join([
            "%s:12:5: error: call to 'strcpy' is unsafe [bugprone-unsafe-functions,-warnings-as-errors]" % self.c,
            "   12 |     strcpy(a, b);",
            "      |     ^",
            "%s:3:1: note: 'a' declared here" % self.c,
            "%s:40:9: error: the value returned by this function should not be disregarded "
            "[cert-err33-c,-warnings-as-errors]" % self.c,
            "   40 |         fclose(f);",
            "%s:7:10: error: unknown type name 'WORD' [clang-diagnostic-error]" % self.h,
        ])

    def test_blocks_keep_their_excerpt_and_notes(self):
        blocks = tc.split_diagnostics(self.output())
        self.assertEqual([(b[1], b[2]) for b in blocks], [
            (12, "bugprone-unsafe-functions,-warnings-as-errors"),
            (40, "cert-err33-c,-warnings-as-errors"),
            (7, "clang-diagnostic-error"),
        ])
        self.assertIn("note: 'a' declared here", blocks[0][3])
        self.assertNotIn("fclose", blocks[0][3])

    def test_keeps_changed_lines_and_compiler_errors(self):
        blocks = tc.split_diagnostics(self.output())
        kept, other = tc.select_diagnostics(blocks, {"src/misc.c": {12}}, self.root)
        self.assertEqual(len(kept), 2)
        self.assertIn("strcpy", kept[0])
        self.assertIn("unknown type name", kept[1])  # a header, but it stops the check
        self.assertEqual(other, 1)

    def test_whole_file_when_lines_are_none(self):
        blocks = tc.split_diagnostics(self.output())
        kept, other = tc.select_diagnostics(blocks, {"src/misc.c": None}, self.root)
        self.assertEqual((len(kept), other), (3, 0))


if __name__ == "__main__":
    unittest.main()

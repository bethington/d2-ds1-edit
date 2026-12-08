"""Tests for scripts/ci/changed_warnings.py: build-log parsing and filtering.

No compiler or git needed: the logs are hand-written GCC, Clang and MSVC lines.
"""

import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts.ci import changed_warnings as cw  # noqa: E402


class ParseTests(unittest.TestCase):
    def test_gcc_and_clang_lines(self):
        log = [
            "../src/core/ds1.c:120:9: warning: unused parameter 'x' [-Wunused-parameter]\n",
            "/abs/src/misc.c:7: warning: declaration shadows a local variable [-Wshadow]\n",
            "../src/core/ds1.c:121:9: error: expected ';'\n",
            "In file included from ../src/main.c:3:\n",
        ]
        got = list(cw.parse_warnings(log))
        self.assertEqual(got, [
            ("../src/core/ds1.c", 120, "unused parameter 'x' [-Wunused-parameter]"),
            ("/abs/src/misc.c", 7, "declaration shadows a local variable [-Wshadow]"),
        ])

    def test_msvc_ninja_and_msbuild_lines(self):
        log = [
            "C:\a\repo\src\core\ds1.c(120): warning C4100: 'x': unreferenced formal parameter\r\n",
            "  C:\a\repo\src\misc.c(7,5): warning C4456: declaration of 'i' hides previous local "
            "declaration [C:\a\repo\tmp\build\ds1edit.vcxproj]\r\n",
            "C:\a\repo\src\misc.c(8): error C2065: 'y': undeclared identifier\r\n",
        ]
        got = list(cw.parse_warnings(log))
        self.assertEqual(got, [
            ("C:\a\repo\src\core\ds1.c", 120, "C4100: 'x': unreferenced formal parameter"),
            ("C:\a\repo\src\misc.c", 7, "C4456: declaration of 'i' hides previous local declaration"),
        ])


class SelectTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        for rel in ("src/core/ds1.c", "src/misc.c", "src/misc.h", "build/.keep"):
            p = os.path.join(self.root, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").close()
        self.dirs = [os.path.join(self.root, "build"), self.root]

    def tearDown(self):
        self.tmp.cleanup()

    def test_keeps_only_changed_files_and_dedupes_headers(self):
        warnings = [
            ("../src/misc.h", 3, "w1"),            # relative to the build dir
            ("../src/misc.h", 3, "w1"),            # same header, second includer
            (os.path.join(self.root, "src", "core", "ds1.c"), 9, "w2"),  # absolute
            ("../src/misc.c", 4, "w3"),            # unchanged file
            ("/usr/include/stdio.h", 1, "w4"),     # outside the repo
        ]
        hits, other = cw.select_warnings(warnings, ["src/misc.h", "src/core/ds1.c"],
                                         self.root, self.dirs)
        self.assertEqual(hits, [("src/misc.h", 3, "w1"), ("src/core/ds1.c", 9, "w2")])
        self.assertEqual(other, 2)

    def test_case_insensitive_match(self):
        # MSVC may print a path in any case; matching ignores case everywhere.
        upper = os.path.join(self.root, "SRC", "MISC.C")
        hits, _ = cw.select_warnings([(upper, 1, "w")], ["src/misc.c"], self.root, self.dirs)
        self.assertEqual(hits, [("src/misc.c", 1, "w")])

    def test_no_changed_files_means_no_hits(self):
        hits, other = cw.select_warnings([("../src/misc.c", 1, "w")], [], self.root, self.dirs)
        self.assertEqual((hits, other), ([], 1))


if __name__ == "__main__":
    unittest.main()

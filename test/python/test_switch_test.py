"""scripts/perf/switch_test.py with a fake editor; the output text is the real one's."""

import json
import tempfile
import types
import unittest
from pathlib import Path

from scripts.perf import switch_test as W

HOST = {"host_class": "h", "gpu": None}
AREAS = """
Available areas (3 groups):

  Act 1:
    Town                             5 maps  (--area "Act 1 - Town")
    Wilderness                       5 maps  (--area "Act 1 - Wilderness")
  Act 3:
    Jungle                           5 maps  (--area "Act 3 - Jungle")

"""


def bench(group, times, *, want=None):
    lines = ["switchbench: group %d \"Wilderness\", %d of 5 map(s)"
             % (group, len(times) if want is None else want)]
    for i, t in enumerate(times):
        lines += ["Switching to DS1 entry %d in group %d" % (i, group),
                  "switch_single: %d ms  (ds1 0 / lvlprest 0 / lvltypes+dt1 2 / blocks 0)" % t]
    return "\n".join(lines) + "\n"


class Parse(unittest.TestCase):
    def test_areas_keep_group_order(self):
        self.assertEqual(W.parse_areas(AREAS),
                         ["Act 1 - Town", "Act 1 - Wilderness", "Act 3 - Jungle"])

    def test_one_time_per_switch(self):
        self.assertEqual(W.parse_switches(bench(1, [30, 4, 5]), 1), ([30, 4, 5], None))

    def test_switches_before_the_benchmark_are_not_counted(self):
        text = "switch_single: 999 ms  (x)\n" + bench(1, [30, 4])
        self.assertEqual(W.parse_switches(text, 1)[0], [30, 4])

    def test_anything_incomplete_is_a_problem(self):
        for text in ("", "switchbench: no group 9 (have 3)\n", bench(1, [30, 4], want=4),
                     bench(1, [30]), bench(2, [30, 4])):
            self.assertIsNotNone(W.parse_switches(text, 1)[1], text)


class Matrix(unittest.TestCase):
    def run_matrix(self, reply, **kw):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        d = Path(tmp.name)
        (d / "bin" / "assets").mkdir(parents=True)
        (d / "bin" / "ds1edit").write_bytes(b"exe")
        args = types.SimpleNamespace(
            exe=str(d / "bin" / "ds1edit"), game_dir="G", start="act1_town", area=None,
            switches=3, runs=2, driver="opengl", size="1280x720", timeout=5,
            out_dir=str(d / "out"), assets_dir=None, offscreen=True)
        vars(args).update(kw)
        self.commands = []

        def runner(command, cwd, env, timeout_s):
            self.commands.append(command[1:])
            if command[1:] == ["--list-areas"]:
                return 0, AREAS, ""
            return reply(int(command[2].split("=")[1].split(":")[0]))
        summary, out = W.run_matrix(args, runner=runner, host=HOST)
        self.assertEqual(json.loads((out / "summary.json").read_text()), summary)
        return summary

    def test_first_and_later_switches_are_reported_apart(self):
        s = self.run_matrix(lambda g: (0, bench(g, [300, 40, 60]), ""))
        self.assertEqual(s["verdict"], "PASS")
        self.assertEqual([c["area"] for c in s["cases"]], W.DEFAULT_AREAS)
        self.assertEqual(s["cases"][1]["summary"],
                         {"runs": 2, "good_runs": 2, "switches": 6, "first_ms": 300,
                          "rest_ms": 50, "max_ms": 300})
        self.assertIn(["assets/act1_town.ini", "--switchbench=2:3"], self.commands)

    def test_a_bad_run_fails_and_its_times_are_not_used(self):
        for reply in ((1, bench(1, [1, 1, 1]), ""), (None, "", ""), (0, "", "")):
            s = self.run_matrix(lambda g, r=reply: r, area=["Act 1 - Wilderness"])
            self.assertEqual(s["verdict"], "FAIL")
            self.assertEqual(s["cases"][0]["summary"]["switches"], 0)

    def test_an_unknown_area_fails_without_a_run(self):
        s = self.run_matrix(lambda g: self.fail("launched"), area=["Act 9 - Nope"])
        self.assertEqual(s["verdict"], "FAIL")
        self.assertEqual(len(self.commands), 1)


if __name__ == "__main__":
    unittest.main()

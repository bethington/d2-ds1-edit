#!/usr/bin/env python3
"""Map-switch timing for the DS1Edit GUI.

Runs ``ds1edit assets/<start>.ini --switchbench=GROUP:N``: the editor opens its
window on the start map, then opens the first N maps of one area through the
same code as a click in the area browser, printing the time of each switch. All
switches happen inside one editor session.

The first switch leaves the start map. When the area uses another tileset it
loads that tileset; the switches after it stay in the area and share it. The
two are reported apart (``first_ms`` and ``rest_ms``).

Every run gets its own runtime directory (see fps_test.py). A run counts only
when it exits 0 and prints one time for every switch it announced; anything
else is a FAIL, never a shorter sample.

Windowed only; needs a display and a vanilla 1.13c install.

Example
  python scripts/perf/switch_test.py --exe bin/ds1edit.exe --game-dir C:/LoD/1.13c
"""

from __future__ import annotations

import argparse
import datetime
import json
import re
import sys
import time
from pathlib import Path
from typing import Optional

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts.perf import fps_test as F  # noqa: E402
from scripts.winproc import offscreen_env  # noqa: E402

SUMMARY_SCHEMA = "ds1edit.switch-summary/1"
DEFAULT_START = "act1_town"
# The start map's own area (shared tileset throughout), then areas that need another.
DEFAULT_AREAS = ["Act 1 - Town", "Act 1 - Wilderness", "Act 3 - Jungle"]

AREA_RE = re.compile(r'^ {4}\S.*\(--area "(.+)"\)\s*$', re.M)
BENCH_RE = re.compile(r'^switchbench: group (\d+) "(.*)", (\d+) of (\d+) map\(s\)\s*$', re.M)
SWITCH_RE = re.compile(r"^switch_single: (\d+) ms\b", re.M)


def parse_areas(text: str) -> list:
    """Area names in group order, from ``--list-areas``."""
    return AREA_RE.findall(text or "")


def parse_switches(text: str, group: int) -> tuple:
    """-> (times in ms, problem | None) from one ``--switchbench`` run."""
    head = BENCH_RE.search(text or "")
    if head is None:
        return [], "the editor announced no switches"
    if int(head.group(1)) != group:
        return [], f"switched in group {head.group(1)}, not {group}"
    want = int(head.group(3))
    times = [int(t) for t in SWITCH_RE.findall(text[head.end():])]
    if want < 2:
        return times, f"the area offers {want} map(s); need at least 2"
    if len(times) != want:
        return times, f"{len(times)} of {want} switches completed"
    return times, None


def _launch(run_dir: Path, args, exe: Path, assets: Path, extra: list, runner, env) -> tuple:
    run_dir.mkdir(parents=True, exist_ok=True)
    rt = F.build_runtime(run_dir, exe, args.game_dir, args.driver,
                         F.parse_size(args.size), assets)
    rc, out, err = runner([str((rt / exe.name).resolve())] + extra, rt, env, args.timeout)
    (run_dir / "stdout.txt").write_text(out or "", encoding="utf-8")
    (run_dir / "stderr.txt").write_text(err or "", encoding="utf-8")
    return rc, out or ""


def run_once(run_dir: Path, args, exe: Path, assets: Path, group: int, runner, env) -> dict:
    t0 = time.monotonic()
    rc, out = _launch(run_dir, args, exe, assets,
                      [f"assets/{args.start}.ini", f"--switchbench={group}:{args.switches}"],
                      runner, env)
    times, problem = parse_switches(out, group)
    problems = []
    if rc is None:
        problems.append(f"timed out after {args.timeout:.0f} s")
    elif rc != 0:
        problems.append(f"exit code {rc}")
    if problem:
        problems.append(problem)
    return {"run_dir": str(run_dir), "exit_code": rc, "timed_out": rc is None,
            "process_wall_s": round(time.monotonic() - t0, 3),
            "switch_ms": times, "problems": problems}


def summarize(runs: list) -> dict:
    good = [r["switch_ms"] for r in runs if not r["problems"]]
    rest = [t for ts in good for t in ts[1:]]
    return {"runs": len(runs), "good_runs": len(good),
            "switches": sum(len(ts) for ts in good),
            "first_ms": F.median([ts[0] for ts in good]),
            "rest_ms": F.median(rest), "max_ms": max((t for ts in good for t in ts),
                                                     default=None)}


def run_matrix(args, runner=F.default_runner, host: Optional[dict] = None) -> tuple:
    exe = Path(args.exe).resolve()
    if not exe.is_file():
        raise SystemExit(f"switch_test: --exe {exe} does not exist")
    if args.runs < 1 or args.switches < 2:
        raise SystemExit("switch_test: need --runs >= 1 and --switches >= 2")
    sha = F._sha256_file(exe)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    out_dir = Path(args.out_dir) if args.out_dir else ROOT / "tmp" / "perf" / f"switch-{stamp}"
    out_dir = out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    assets = Path(args.assets_dir) if args.assets_dir else (
        exe.parent / "assets" if (exe.parent / "assets").is_dir() else ROOT / "assets")
    env = offscreen_env(visible=not args.offscreen)
    if host is None:
        host = F._bm.host_identity() if F._bm else {"host_class": sys.platform}

    rc, out = _launch(out_dir / "list-areas", args, exe, assets, ["--list-areas"], runner, env)
    names = parse_areas(out) if rc == 0 else []

    cases = []
    for area in args.area or DEFAULT_AREAS:
        case = {"key": f"{args.start}>{area}|{args.driver}|{args.size}", "start": args.start,
                "area": area, "runs_detail": [], "problems": []}
        if names.count(area) != 1:
            case["problems"].append(f"--list-areas (exit {rc}) names {area!r} "
                                    f"{names.count(area)} time(s)")
        else:
            slug = re.sub(r"[^A-Za-z0-9]+", "_", area)
            for i in range(args.runs):
                r = run_once(out_dir / "runs" / f"{slug}-r{i + 1}", args, exe, assets,
                             names.index(area), runner, env)
                case["runs_detail"].append(r)
                case["problems"] += [f"run {i + 1}: {p}" for p in r["problems"]]
        case["summary"] = summarize(case["runs_detail"])
        case["status"] = "FAIL" if case["problems"] else "PASS"
        cases.append(case)

    summary = {"schema": SUMMARY_SCHEMA,
               "verdict": "FAIL" if any(c["status"] == "FAIL" for c in cases) else "PASS",
               "created": datetime.datetime.now().isoformat(timespec="seconds"),
               "exe": str(exe),
               # A binary replaced mid-run has no identity.
               "exe_sha256": sha if F._sha256_file(exe) == sha else None,
               "window_mode": "offscreen" if args.offscreen else "visible",
               "runs": args.runs, "switches": args.switches,
               "host": F.host_summary(host), "cases": cases}
    (out_dir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n",
                                          encoding="utf-8")
    return summary, out_dir


def format_table(cases: list) -> str:
    lines = [f"{'first ms':>9} {'rest ms':>9} {'max ms':>9}  status  case"]
    for c in cases:
        s = c["summary"]
        cells = ["-" if s[k] is None else f"{s[k]:.0f}" for k in ("first_ms", "rest_ms", "max_ms")]
        lines.append("%9s %9s %9s  %-6s  %s" % (*cells, c["status"], c["key"]))
        lines += [f"  ! {p}" for p in c["problems"]]
    return "\n".join(lines)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--exe", required=True, help="ds1edit executable under test")
    p.add_argument("--game-dir", default=F.DEFAULT_GAME_DIR,
                   help="vanilla 1.13c install (default %(default)s)")
    p.add_argument("--start", default=DEFAULT_START,
                   help="assets/<start>.ini to open first (default %(default)s)")
    p.add_argument("--area", action="append",
                   help="area to switch through, as --list-areas names it; repeatable "
                        "(default: %s)" % ", ".join(DEFAULT_AREAS))
    p.add_argument("--switches", type=int, default=4, help="maps per area (default %(default)s)")
    p.add_argument("--runs", type=int, default=3)
    p.add_argument("--driver", default=F.default_drivers()[0])
    p.add_argument("--size", default="1280x720")
    p.add_argument("--timeout", type=float, default=300.0, help="seconds per run")
    p.add_argument("--out-dir", help="default tmp/perf/switch-<timestamp>")
    p.add_argument("--assets-dir", help="default <exe dir>/assets, else <repo>/assets")
    p.add_argument("--offscreen", action="store_true",
                   help="keep the window off-screen (default: visible)")
    return p


def main(argv: Optional[list] = None) -> int:
    args = build_parser().parse_args(argv)
    F.suppress_error_dialogs()
    summary, out_dir = run_matrix(args)
    print(format_table(summary["cases"]))
    print(f"\nverdict: {summary['verdict']}   ({out_dir / 'summary.json'})")
    return 0 if summary["verdict"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())

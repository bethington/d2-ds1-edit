"""
Run golden screenshot comparison tests.

Renders maps using the current build's --headless mode and compares
against golden reference PNGs.

Usage:
    python run_golden_tests.py [--core|--full] [--tolerance N] [--update]

--update rewrites the reference images from the current build. Only do that
once you have confirmed the new output is right -- it blesses whatever the
build currently produces.

Default tolerance is 0 (exact match). Use --tolerance to allow for
animation non-determinism (e.g., --tolerance 255 ignores color diffs).
"""

import os
import sys
import subprocess
import tempfile
import argparse
import json
import shutil
from dataclasses import dataclass
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    print("ERROR: Pillow is required. Install with: pip install Pillow")
    sys.exit(2)

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_ROOT = os.path.dirname(SCRIPT_DIR)
BIN_DIR = os.path.join(PROJECT_ROOT, "bin")
ASSETS_DIR = os.path.join(BIN_DIR, "assets")
GOLDEN_DIR = os.path.join(PROJECT_ROOT, "test", "golden")
EXE = os.path.join(BIN_DIR, "ds1edit.exe" if os.name == "nt" else "ds1edit")

# Import comparison function
sys.path.insert(0, SCRIPT_DIR)
from compare_golden import compare_images

CORE_MAPS = [
    "act1_town",
    "act1_cave",
    "act2_desert",
    "act3_jungle",
    "act4_fortress",
    "act5_town",
]


def parse_ini_first_entry(ini_path):
    with open(ini_path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#") or line.startswith(";"):
                continue
            parts = line.split(maxsplit=2)
            if len(parts) != 3:
                return None
            try:
                int(parts[0])
                int(parts[1])
            except ValueError:
                return None
            return tuple(parts)
    return None


def get_all_ini_names(assets_dir=None):
    return sorted(path.stem for path in Path(assets_dir or ASSETS_DIR).iterdir()
                  if path.is_file() and path.suffix.lower() == ".ini")


# Pinned so a reference means the same thing on every machine. Without it the
# render follows default_zoom from the local ds1edit.ini and the comparison
# fails on a size mismatch. 1:4 keeps the reference images small while still
# making a palette or tile regression obvious.
GOLDEN_ZOOM = "1:4"


@dataclass(frozen=True)
class RenderResult:
    ok: bool
    reason: str
    returncode: int | None = None
    stdout: str = ""
    stderr: str = ""


def _text(value):
    """TimeoutExpired can retain bytes even when text mode was requested."""
    if isinstance(value, bytes):
        return value.decode("utf-8", errors="replace")
    return value or ""


def render_case(exe: Path, cwd: Path, ids: tuple[str, str], ds1_path: str,
                output: Path, timeout_s: float = 120, env: dict[str,str] | None = None) -> RenderResult:
    """Require a successful process and a fresh, fully decodable image."""
    output = Path(output)
    if os.path.lexists(output):
        return RenderResult(False, "output already exists")
    cmd = [str(exe), str(ds1_path), str(ids[0]), str(ids[1]),
           "--zoom=" + GOLDEN_ZOOM, "--headless", str(output)]
    try:
        result = subprocess.run(cmd, cwd=str(cwd), capture_output=True,
                                text=True, encoding="utf-8", errors="replace",
                                shell=False, timeout=timeout_s, env=env)
    except subprocess.TimeoutExpired as error:
        return RenderResult(False, f"renderer timeout after {timeout_s}s", None,
                            _text(error.stdout), _text(error.stderr))
    except OSError as error:
        return RenderResult(False, f"could not start renderer: {error}")
    stdout, stderr = _text(result.stdout), _text(result.stderr)
    if result.returncode != 0:
        return RenderResult(False, f"renderer exit status {result.returncode}",
                            result.returncode, stdout, stderr)
    try:
        if not output.is_file() or output.stat().st_size == 0:
            return RenderResult(False, "renderer produced no nonempty output",
                                result.returncode, stdout, stderr)
        with Image.open(output) as img:
            img.verify()
        with Image.open(output) as img:
            img.load()
    except (OSError, ValueError, Image.DecompressionBombError) as error:
        return RenderResult(False, f"invalid output image: {error}",
                            result.returncode, stdout, stderr)
    return RenderResult(True, "rendered", result.returncode, stdout, stderr)


def render_headless(lvltype_id, lvlprest_def, ds1_path, output_path):
    """Compatibility wrapper for callers that only need a success flag."""
    return render_case(Path(EXE), Path(BIN_DIR), (lvltype_id, lvlprest_def),
                       ds1_path, Path(output_path)).ok


def _update_reference(output, golden):
    """Stage on the reference filesystem so replacement cannot be partial."""
    golden.parent.mkdir(parents=True, exist_ok=True)
    fd, stage = tempfile.mkstemp(prefix=".ds1-golden-", suffix=".png",
                                 dir=golden.parent)
    os.close(fd)
    try:
        with Image.open(output) as image:
            image.convert("RGB").save(stage, "PNG", optimize=True)
        os.replace(stage, golden)
    finally:
        if os.path.exists(stage):
            os.unlink(stage)


def _run_map(name, options, output, case):
    golden = Path(options.golden_dir) / f"{name}.png"
    if not golden.is_file():
        legacy = golden.with_suffix(".bmp")
        if legacy.is_file():
            golden = legacy
        elif not options.update:
            case.update(status="skipped", reason="no golden reference")
            return case
    ini = Path(options.assets_dir) / f"{name}.ini"
    if not ini.is_file():
        case.update(status="skipped", reason="no INI file")
        return case
    entry = parse_ini_first_entry(ini)
    if entry is None:
        case.update(status="skipped", reason="no valid INI entry")
        return case
    if golden.is_file():
        expected = output.parent / ("expected" + golden.suffix)
        shutil.copyfile(golden, expected)
        case["artifacts"]["expected"] = str(expected)
    type_id, preset_id, map_path = entry
    rendered = render_case(Path(options.exe), Path(options.assets_dir).parent,
                           (type_id, preset_id), map_path, output)
    case.update(stdout=rendered.stdout, stderr=rendered.stderr,
                returncode=rendered.returncode)
    if not rendered.ok:
        case["reason"] = rendered.reason
        return case
    if options.update:
        _update_reference(output, Path(options.golden_dir) / f"{name}.png")
        case.update(status="updated", reason="reference updated explicitly")
        return case
    match, stats = compare_images(str(golden), str(output), options.tolerance)
    case["stats"] = stats
    if "error" in stats:
        case["reason"] = stats["error"]
    elif match:
        case.update(status="pass", reason=f"max diff={stats['max_channel_diff']}")
    else:
        case["reason"] = (f"{stats['diff_pixels']:,}/{stats['total_pixels']:,} pixels "
                          f"differ ({stats['diff_pct']:.2f}%), "
                          f"max diff={stats['max_channel_diff']}")
    return case


def run_suite(names: list[str], options: argparse.Namespace) -> dict:
    names = list(dict.fromkeys(names))
    report = {"schema": "ds1edit.golden/1", "selected": len(names),
              "passed": 0, "updated": 0, "failed": 0, "skipped": 0, "cases": []}
    artifacts = Path(options.artifacts_dir).resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="run-", dir=artifacts))
    report["run_dir"] = str(run_dir)
    print(f"Artifacts: {run_dir}")
    for index, name in enumerate(names):
        case_dir = run_dir / f"case-{index:04d}"
        case_dir.mkdir()
        output = case_dir / "actual.bmp"
        case = {"id": name, "status": "failed", "reason": "", "artifacts": {}}
        try:
            _run_map(name, options, output, case)
        except (OSError, ValueError, Image.DecompressionBombError) as error:
            case.update(status="failed", reason=str(error))
        if output.is_file():
            case["artifacts"]["actual"] = str(output)
        for stream in ("stdout", "stderr"):
            log = case_dir / f"{stream}.txt"
            log.write_text(case.pop(stream, ""), encoding="utf-8")
            case["artifacts"][stream] = str(log)
        report["cases"].append(case)
        counter = {"pass": "passed", "updated": "updated", "failed": "failed",
                   "skipped": "skipped"}[case["status"]]
        report[counter] += 1
        print(f"  {case['status'].upper()} {name}: {case['reason']}")
    with (run_dir / "results.json").open("w", encoding="utf-8") as stream:
        json.dump(report, stream, indent=2)
        stream.write("\n")
    return report


def _tolerance(value):
    try:
        number = int(value)
    except ValueError:
        raise argparse.ArgumentTypeError("tolerance must be an integer from 0 to 255")
    if not 0 <= number <= 255:
        raise argparse.ArgumentTypeError("tolerance must be from 0 to 255")
    return number


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--core", dest="mode", action="store_const", const="core")
    modes.add_argument("--full", dest="mode", action="store_const", const="full")
    parser.set_defaults(mode="core")
    parser.add_argument("--tolerance", type=_tolerance, default=0)
    parser.add_argument("--update", action="store_true")
    parser.add_argument("--exe", type=Path, default=Path(EXE))
    parser.add_argument("--assets-dir", type=Path, default=Path(ASSETS_DIR))
    parser.add_argument("--golden-dir", type=Path, default=Path(GOLDEN_DIR))
    parser.add_argument("--artifacts-dir", type=Path,
                        default=Path(PROJECT_ROOT) / "tmp" / "golden-results")
    try:
        options = parser.parse_args(argv)
    except SystemExit as result:
        return int(result.code)
    if not options.assets_dir.is_dir():
        print(f"ERROR: assets directory missing: {options.assets_dir}", file=sys.stderr)
        return 2
    try:
        names = get_all_ini_names(options.assets_dir) if options.mode == "full" else CORE_MAPS
        if not names:
            print("ERROR: no maps selected", file=sys.stderr)
            return 2
        print(f"Golden screenshot tests ({options.mode}): {len(set(names))} maps, "
              f"tolerance={options.tolerance}, zoom={GOLDEN_ZOOM}"
              f"{', UPDATING REFERENCES' if options.update else ''}\n")
        report = run_suite(names, options)
    except OSError as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 2
    print(f"\nResults: {report['passed']} passed, {report['updated']} updated, {report['failed']} failed, "
          f"{report['skipped']} skipped")
    return 0 if report["selected"] and not (report["failed"] or report["skipped"]) else 1


if __name__ == "__main__":
    sys.exit(main())

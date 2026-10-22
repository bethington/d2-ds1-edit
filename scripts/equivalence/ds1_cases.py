"""Canonical raw map state and narrowly named writer transformations."""
import copy
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from .contracts import fields, require, validate_normalizations
from .compare import field_differences
from .replay import file_digest

MAP_FIELDS = ("schema", "version", "width", "height", "act", "tag_type", "files", "layer_counts",
              "walls", "floors", "shadows", "tags", "objects", "groups", "paths")
AUTHORED_CASES = tuple(f"v{v:02d}" for v in (2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18)) + (
    "v18-empty", "v12-short-group-tail")


def _integer(value, low, high):
    return type(value) is int and low <= value <= high


def canonical_map(snapshot: dict, policy: dict) -> dict:
    fields(snapshot, MAP_FIELDS, "map snapshot")
    require(snapshot, set(snapshot) == set(MAP_FIELDS) and snapshot["schema"] == "ds1edit.map/1", "unknown map fields/schema")
    require(snapshot, _integer(snapshot["version"], 2, 18) and
            all(_integer(snapshot[k], 1, 0x7fffffff) for k in ("width", "height")) and
            _integer(snapshot["act"], 1, 5) and _integer(snapshot["tag_type"], 0, 0x7fffffff), "invalid map header")
    counts = snapshot["layer_counts"]
    fields(counts, ("wall", "floor", "shadow", "tag"), "layer counts")
    require(counts, set(counts) == {"wall", "floor", "shadow", "tag"} and
            all(_integer(counts[k], 0, limit) for k, limit in (("wall", 4), ("floor", 2), ("shadow", 1), ("tag", 1))),
            "invalid layer counts")
    cells = snapshot["width"] * snapshot["height"]
    for name, kind, size in (("walls", "wall", 5), ("floors", "floor", 4), ("shadows", "shadow", 4)):
        values = snapshot[name]
        require(values, isinstance(values, list) and len(values) == cells * counts[kind] and
                all(isinstance(row, list) and len(row) == size and all(_integer(v, 0, 255) for v in row) for row in values),
                f"invalid {name} cell cardinality/payload")
    require(snapshot, isinstance(snapshot["tags"], list) and len(snapshot["tags"]) == cells * counts["tag"] and
            all(_integer(v, 0, 0xffffffff) for v in snapshot["tags"]), "invalid tags")
    require(snapshot, isinstance(snapshot["files"], list) and
            all(isinstance(v, str) and "\0" not in v for v in snapshot["files"]), "invalid file list")
    require(snapshot, isinstance(snapshot["objects"], list), "invalid objects")
    for obj in snapshot["objects"]:
        fields(obj, ("type", "id", "x", "y", "flags"), "object")
        require(obj, set(obj) == {"type", "id", "x", "y", "flags"} and
                all(_integer(obj[k], -0x80000000, 0x7fffffff) for k in ("type", "id")) and
                _integer(obj["x"], 0, snapshot["width"] * 5 - 1) and
                _integer(obj["y"], 0, snapshot["height"] * 5 - 1) and _integer(obj["flags"], 0, 0xffffffff), "invalid object fields")
    require(snapshot, isinstance(snapshot["groups"], list) and all(isinstance(row, list) and len(row) == 5 and
            all(_integer(v, 0, 0xffffffff) for v in row) for row in snapshot["groups"]), "invalid groups")
    require(snapshot, isinstance(snapshot["paths"], list), "invalid paths")
    indices = set()
    for path in snapshot["paths"]:
        fields(path, ("object_index", "points"), "object path")
        index = path["object_index"]
        require(path, _integer(index, 0, len(snapshot["objects"]) - 1) and index not in indices,
                "invalid/duplicate path owner")
        indices.add(index)
        require(path, isinstance(path["points"], list) and len(path["points"]) <= 100 and
                all(isinstance(row, list) and len(row) == 3 and all(_integer(v, -0x80000000, 0x7fffffff) for v in row)
                    for row in path["points"]), "invalid path points")
    require(policy, isinstance(policy, dict) and set(policy) <= {"normalizations"}, "unknown map policy")
    rules = policy.get("normalizations", [])
    validate_normalizations(rules)
    result = copy.deepcopy(snapshot)
    for rule in rules:
        require(rule, rule["name"] == "ds1_writer_upgrade_v18" and snapshot["version"] == rule["source_version"],
                "normalization does not apply to this map")
        result["version"] = 18
    return result


def run_authored_cases(probe, fixtures, out_dir):
    probe, fixtures, out_dir = Path(probe).resolve(), Path(fixtures).resolve(), Path(out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="ds1-authored-", dir=out_dir))
    report = {"schema": "ds1edit.authored-maps/1", "source_of_expected": "authored",
        "run_dir": str(run_dir), "selected": len(AUTHORED_CASES), "cases": [],
        "probe_sha256": file_digest(probe) if probe.is_file() else None}
    for name in AUTHORED_CASES:
        case_dir = run_dir / name
        case_dir.mkdir()
        case = {"id": name, "status": "unavailable", "failures": [], "artifacts": {"directory": str(case_dir)}}
        try:
            source, expected_path = fixtures / (name + ".ds1"), fixtures / (name + ".json")
            require(source, source.is_file() and expected_path.is_file(), "selected authored fixture missing")
            require(probe, probe.is_file(), "DS1 probe missing")
            expected = canonical_map(json.loads(expected_path.read_text(encoding="utf-8")), {})
            case["input_file_sha256"], case["expected_file_sha256"] = file_digest(source), file_digest(expected_path)
            shutil.copyfile(expected_path, case_dir / "expected.json")
            output = case_dir / "actual.json"
            child = subprocess.run([str(probe), "dump", str(source), "--out", str(output)],
                cwd=str(case_dir), shell=False, capture_output=True, text=True,
                encoding="utf-8", errors="replace", timeout=20)
            (case_dir / "stdout.txt").write_text(child.stdout, encoding="utf-8")
            (case_dir / "stderr.txt").write_text(child.stderr, encoding="utf-8")
            require(child, child.returncode == 0, f"DS1 probe exit status {child.returncode}")
            actual = canonical_map(json.loads(output.read_text(encoding="utf-8")), {})
            case["failures"] = field_differences(expected, actual)
            case["status"] = "mismatch" if case["failures"] else "pass"
        except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
            case["failures"] = [{"reason": str(error)}]
        report["cases"].append(case)
    statuses = {case["status"] for case in report["cases"]}
    report["status"] = "unavailable" if "unavailable" in statuses else "mismatch" if "mismatch" in statuses else "pass"
    (run_dir / "results.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("probe", "fixtures", "out-dir"):
        parser.add_argument("--" + name, type=Path, required=True)
    options = parser.parse_args(argv)
    try:
        report = run_authored_cases(options.probe, options.fixtures, options.out_dir)
        print(f"Authored DS1 matrix: {report['status']}, {report['selected']} required cases; {report['run_dir']}")
        for case in report["cases"]:
            if case["status"] != "pass":
                print(f"{case['id']}: {case['status']}: {case['failures'][0]}")
        return 0 if report["status"] == "pass" else 2 if report["status"] == "unavailable" else 1
    except (OSError, ValueError) as error:
        print(f"Authored DS1 matrix unavailable: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

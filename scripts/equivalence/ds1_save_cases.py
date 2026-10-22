"""Independent v18 file interpretation plus real-writer/reader preservation."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

from .ds1_cases import AUTHORED_CASES, canonical_map
from .compare import field_differences
from .replay import file_digest

LEGACY_REJECTION = b"DS1_SAVE_REJECTED legacy_tag_conversion_unverified"


def parse_v18(data):
    """Read serialized streams independently; no C layout or reader invocation."""
    offset = 0
    def word(signed=True):
        nonlocal offset
        if offset + 4 > len(data):
            raise ValueError("truncated v18 word")
        value, = struct.unpack_from("<i" if signed else "<I", data, offset)
        offset += 4
        return value
    def count(limit):
        value = word()
        if not 0 <= value <= limit:
            raise ValueError("invalid v18 count")
        return value
    version = word()
    if version != 18:
        raise ValueError("writer did not emit v18")
    width, height, act, tag_type = word() + 1, word() + 1, word() + 1, word()
    if not (1 <= width <= 10000 and 1 <= height <= 10000):
        raise ValueError("invalid authored dimensions")
    files = []
    for _ in range(count(len(data))):
        end = data.find(b"\0", offset)
        if end == -1:
            raise ValueError("unterminated filename")
        files.append(data[offset:end].decode("latin1")); offset = end + 1
    walls, floors = count(4), count(2)
    cells = width * height
    def stream():
        nonlocal offset
        end = offset + cells * 4
        if end > len(data):
            raise ValueError("truncated tile stream")
        values = [list(data[i:i + 4]) for i in range(offset, end, 4)]
        offset = end
        return values
    wall_layers = []
    for _ in range(walls):
        props, orientations = stream(), stream()
        wall_layers.append([p + [o[0]] for p, o in zip(props, orientations)])
    floor_layers = [stream() for _ in range(floors)]
    shadows = stream()
    tags = [word(False) for _ in range(cells)] if tag_type in (1, 2) else []
    objects = []
    for _ in range(count(len(data) // 20)):
        objects.append(dict(zip(("type", "id", "x", "y", "flags"),
                                [word(), word(), word(), word(), word(False)])))
    groups = []
    if tag_type in (1, 2):
        word(False)  # reserved pre-group word: not represented by the editor
        groups = [[word(False) for _ in range(5)] for _ in range(count(len(data) // 20))]
    paths = []
    for _ in range(count(len(objects))):
        points, x, y = count(100), word(), word()
        matches = [i for i, obj in enumerate(objects) if (obj["x"], obj["y"]) == (x, y)]
        if len(matches) != 1:
            raise ValueError("ambiguous/missing authored path owner")
        paths.append({"object_index": matches[0], "points": [[word(), word(), word()] for _ in range(points)]})
    if offset != len(data):
        raise ValueError("unconsumed serialized bytes")
    result = {"schema": "ds1edit.map/1", "version": version, "width": width,
        "height": height, "act": act, "tag_type": tag_type, "files": files,
        "layer_counts": {"wall": walls, "floor": floors, "shadow": 1, "tag": int(bool(tags))},
        "walls": [wall_layers[layer][cell] for cell in range(cells) for layer in range(walls)],
        "floors": [floor_layers[layer][cell] for cell in range(cells) for layer in range(floors)],
        "shadows": shadows, "tags": tags, "objects": objects, "groups": groups, "paths": paths}
    return canonical_map(result, {})


def run_cases(probe, fixtures, out_dir):
    probe, fixtures, out_dir = Path(probe).resolve(), Path(fixtures).resolve(), Path(out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="ds1-save-", dir=out_dir))
    report = {"schema": "ds1edit.authored-saves/1", "source_of_expected": "authored",
              "probe_sha256": file_digest(probe), "run_dir": str(run_dir),
              "selected": len(AUTHORED_CASES), "cases": []}
    for name in AUTHORED_CASES:
        case_dir = run_dir / name; case_dir.mkdir()
        result = {"id": name, "status": "unavailable", "failures": []}
        try:
            source = fixtures / (name + ".ds1")
            result["input_file_sha256"] = file_digest(source)
            result["expected_file_sha256"] = file_digest(source.with_suffix(".json"))
            expected = canonical_map(json.loads(source.with_suffix(".json").read_text(encoding="utf-8")), {})
            legacy = expected["version"] in (2, 3)
            expected = canonical_map(expected, {"normalizations": [
                {"name": "ds1_writer_upgrade_v18", "source_version": expected["version"]}]})
            (case_dir / "expected.json").write_text(json.dumps(expected, indent=2), encoding="utf-8")
            saved, snapshot = case_dir / "saved map.ds1", case_dir / "reloaded.json"
            for verb, src, dest in (("save", source, saved), ("dump", saved, snapshot)):
                child = subprocess.run([str(probe), verb, str(src), "--out", str(dest)],
                    cwd=case_dir, shell=False, capture_output=True, timeout=20)
                (case_dir / (verb + "-stdout.txt")).write_bytes(child.stdout)
                (case_dir / (verb + "-stderr.txt")).write_bytes(child.stderr)
                if file_digest(source) != result["input_file_sha256"]:
                    result.update(status="mismatch", failures=["source file changed during save/reload"])
                    break
                if verb == "save" and legacy:
                    if child.returncode == 3 and LEGACY_REJECTION in child.stdout.splitlines():
                        if saved.exists():
                            result.update(status="mismatch", failures=["rejected legacy save produced an output file"])
                        else:
                            result.update(status="rejected_expected", reason="legacy_tag_conversion_unverified")
                    elif child.returncode == 0:
                        result.update(status="mismatch", failures=["legacy save unexpectedly accepted unverified conversion"])
                    else:
                        raise ValueError(f"legacy save failed without the declared rejection: {child.returncode}")
                    break
                if child.returncode:
                    raise ValueError(f"{verb} child failed: {child.returncode}")
            if result["status"] == "unavailable":
                independent = parse_v18(saved.read_bytes())
                result["saved_file_sha256"] = file_digest(saved)
                reloaded = canonical_map(json.loads(snapshot.read_text(encoding="utf-8")), {})
                (case_dir / "independent.json").write_text(json.dumps(independent, indent=2), encoding="utf-8")
                result["failures"] = field_differences(expected, independent) + field_differences(expected, reloaded)
                result["status"] = "mismatch" if result["failures"] else "pass"
        except (ValueError, OSError, subprocess.SubprocessError) as error:
            result["failures"] = [str(error)]
        report["cases"].append(result)
    report["preserved"] = sum(c["status"] == "pass" for c in report["cases"])
    report["rejected_expected"] = sum(c["status"] == "rejected_expected" for c in report["cases"])
    report["status"] = "unavailable" if not report["cases"] or any(
        c["status"] == "unavailable" for c in report["cases"]) else (
        "mismatch" if any(c["status"] == "mismatch" for c in report["cases"]) else (
            "partial" if report["rejected_expected"] else "pass"))
    report["required_ready"] = report["status"] == "pass"
    (run_dir / "results.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--fixtures", required=True, type=Path)
    parser.add_argument("--out-dir", required=True, type=Path)
    args = parser.parse_args()
    report = run_cases(args.probe, args.fixtures, args.out_dir)
    print(f"DS1 saves: {report['preserved']}/{report['selected']} preserved; "
          f"{report['rejected_expected']} safely rejected; required_ready={report['required_ready']}; "
          f"{report['run_dir']}")
    return 0 if report["required_ready"] else 1


if __name__ == "__main__":
    raise SystemExit(main())

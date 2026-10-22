"""Replay authored inputs against captured scalar answers, without live dependencies."""
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from .compare import compare_case
from .contracts import (canonical_digest, load_baseline, load_contract, payload_digest,
                         read_json, require, sha256, validate_capture)

SOURCE_FILES = ("src/core/palette.c", "src/core/palette.h", "test/test_palette_reference_probe.c",
                "CMakeLists.txt", "test/CMakeLists.txt")
SOURCE_ROOT = Path(__file__).resolve().parents[2]


def file_digest(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def source_digest():
    state = "".join(f"{name}:{file_digest(SOURCE_ROOT / name)}\n" for name in SOURCE_FILES)
    return hashlib.sha256(state.encode("utf-8")).hexdigest()


class ProbeUnavailable(RuntimeError):
    pass


def _process(args, directory):
    try:
        result = subprocess.run(args, cwd=str(directory), shell=False, capture_output=True,
                                text=True, encoding="utf-8", errors="replace", timeout=20)
        (directory / "stdout.txt").write_text(result.stdout, encoding="utf-8")
        (directory / "stderr.txt").write_text(result.stderr, encoding="utf-8")
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ProbeUnavailable(f"probe execution unavailable: {error}") from error
    if result.returncode:
        raise ProbeUnavailable(f"probe exited with status {result.returncode}")
    return result


def replay(contract_path: Path, baseline_path: Path, capture_path: Path,
           probe_exe: Path, out_dir: Path) -> dict:
    contract, baseline = load_contract(contract_path), load_baseline(baseline_path)
    capture = read_json(capture_path)
    validate_capture(capture, contract, baseline)
    require(contract, contract["kind"] == "palette-nearest", "unsupported replay adapter")
    fixture_path = Path(contract_path).resolve().parent.parent / "fixtures" / "palette-nearest-inputs.json"
    fixture = read_json(fixture_path)
    require(fixture, fixture.get("schema") == "ds1edit.palette-inputs/1" and
            canonical_digest(fixture) == contract["domain"]["fixture_digest"], "authored input fixture identity mismatch")
    expected_inputs = [{"id": v["id"], "input": v["input"]} for v in fixture["vectors"]]
    require(capture, payload_digest(expected_inputs) == capture["input_sha256"],
            "capture query IDs/order/inputs differ from authored fixture")
    probe = Path(probe_exe).resolve()
    out_dir = Path(out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="replay-", dir=out_dir))
    artifacts = {"run_dir": str(run_dir)}
    result = {"schema": "ds1edit.case/1", "id": contract["id"], "lane": "portable",
        "platform": "unknown", "required": contract["required"], "status": "unavailable",
        "contract_digest": contract["digest"], "baseline_digest": baseline["digest"],
        "input_sha256": capture["input_sha256"], "expected_sha256": capture["output_sha256"],
        "actual_sha256": None, "coverage": {"compared_vectors": 0, "distinct_inputs": 0, "axes": {}},
        "failures": [], "provenance": {}, "limitations": contract["limitations"]}
    try:
        require(probe, probe.is_file(), f"probe missing: {probe}")
        build_dir = run_dir / "build-info"
        build_dir.mkdir()
        build = json.loads(_process([str(probe), "--build-info"], build_dir).stdout)
        require(build, all(isinstance(build.get(k), str) and build[k]
                for k in ("compiler", "configuration", "platform", "source_digest")), "incomplete probe build identity")
        require(build, sha256(build["source_digest"]) and build["source_digest"] == source_digest(),
                "probe was built from a different source state; rebuild required")
        provenance = {"source_digest": build["source_digest"], "source_scope": list(SOURCE_FILES),
            "executable_sha256": file_digest(probe), "build": {k: build[k] for k in ("compiler", "configuration")},
            "platform": build["platform"], "packages": {}}
        outputs, groups = {}, defaultdict(list)
        for vector in fixture["vectors"]:
            groups[vector["input"]["palette_hex"]].append(vector)
        for index, (palette_hex, vectors) in enumerate(groups.items()):
            case_dir = run_dir / f"palette-{index:04d}"
            case_dir.mkdir()
            palette, queries, output = (case_dir / n for n in ("palette.rgba", "queries.rgb", "actual.json"))
            raw = bytes.fromhex(palette_hex)
            require(raw, len(raw) == 1024, "authored palette has invalid length")
            palette.write_bytes(raw)
            queries.write_bytes(bytes(c for v in vectors for c in v["input"]["rgb"]))
            _process([str(probe), "--palette", str(palette), "--queries", str(queries), "--out", str(output)], case_dir)
            indices = read_json(output)["indices"]
            require(indices, isinstance(indices, list) and len(indices) == len(vectors)
                    and all(type(v) is int and 1 <= v <= 255 for v in indices), "invalid probe output cardinality/indices")
            for vector, value in zip(vectors, indices):
                outputs[vector["id"]] = {"index": value, "writes": []}
        actual = {"lane": "portable", "provenance": provenance,
                  "vectors": [{**v, "output": outputs[v["id"]]} for v in fixture["vectors"]]}
        actual_path = run_dir / "actual.json"
        actual_path.write_text(json.dumps(actual, indent=2) + "\n", encoding="utf-8")
        artifacts["actual"] = str(actual_path)
        result = compare_case(contract, capture, actual)
    except (OSError, ValueError, KeyError, TypeError, ProbeUnavailable) as error:
        result["failures"] = [{"reason": str(error)}]
    result["artifacts"] = artifacts
    (run_dir / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("contract", "baseline", "capture", "probe", "out-dir"):
        parser.add_argument("--" + field, type=Path, required=True)
    options = parser.parse_args(argv)
    try:
        result = replay(options.contract, options.baseline, options.capture, options.probe, options.out_dir)
        print(f"{result['id']}: {result['status']}; artifacts: {result['artifacts']['run_dir']}")
        if result["failures"]:
            print(json.dumps(result["failures"][0]))
        return 0 if result["status"] == "pass" else 2 if result["status"] == "unavailable" else 1
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"Replay inputs unavailable or invalid: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

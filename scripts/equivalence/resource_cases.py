"""Compare the actual editor's resource bytes/owners with an identified baseline."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

from .baseline import ARCHIVES, file_digest, normalize_virtual
from .contracts import canonical_digest, load_baseline, read_json, require, validate_baseline
from .ds1_probe import ROOT, probe_identity, source_digest
from .ds1_reference import VerifiedArchives

SOURCE_MANIFEST = ROOT / "test/equivalence/resource-probe-sources.json"


def run_resources(baseline, reader, profile, game_dir, probe, out_dir):
    validate_baseline(baseline)
    require(reader, reader.baseline["digest"] == baseline["digest"], "resource reader/baseline mismatch")
    require(profile, profile.get("schema") == "ds1edit.resource-profile/1" and
            isinstance(profile.get("id"), str) and profile["id"], "invalid resource profile")
    resources, listfiles = profile.get("resources"), profile.get("listfiles")
    require(profile, isinstance(resources, list) and all(isinstance(p, str) and normalize_virtual(p) == p for p in resources)
            and isinstance(listfiles, list) and all(p in ARCHIVES for p in listfiles), "invalid resource selection")
    require(profile, len(resources) == len(set(resources)) and len(listfiles) == len(set(listfiles)), "duplicate resource selection")
    out_dir = Path(out_dir).resolve(); out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="resource-corpus-", dir=out_dir))
    contract = {**profile, "driver_sha256": file_digest(Path(__file__))}
    contract_digest = canonical_digest(contract)
    (run_dir / "profile.json").write_text(json.dumps(contract, indent=2), encoding="utf-8")
    limits = list(baseline["enumeration"]["limitations"])
    if not baseline["enumeration"]["complete"]: limits.append("original archive enumeration is incomplete")
    if baseline.get("unresolved"): limits.append("baseline contains unresolved resource keys")
    if baseline.get("required_ready") is False: limits.append("original baseline is not qualified")
    selected = [(p, None) for p in resources] + [("(listfile)", ARCHIVES.index(a)) for a in listfiles]
    results = []
    report = {"schema": "ds1edit.resource-corpus/1", "id": profile["id"], "run_dir": str(run_dir),
              "baseline_digest": baseline["digest"], "selected": len(selected), "cases": results,
              "limitations": limits, "scope": "Declared finite byte/owner profile; no decoding/rendering or original-game execution."}
    try:
        provenance = probe_identity(probe, run_dir / "build", SOURCE_MANIFEST)
        identity_error = None
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        provenance, identity_error = None, str(error)
    for index, (path, slot) in enumerate(selected):
        case_dir = run_dir / f"case-{index:04d}"; case_dir.mkdir()
        case = {"schema": "ds1edit.case/1", "id": f"resource:{slot if slot is not None else 'effective'}:{path}",
            "lane": "corpus", "platform": provenance["platform"] if provenance else None,
            "required": True, "status": "unavailable", "contract_digest": contract_digest,
            "baseline_digest": baseline["digest"], "input_sha256": None, "expected_sha256": None,
            "actual_sha256": None, "coverage": {"distinct_inputs": 0}, "failures": [],
            "provenance": provenance, "limitations": [], "artifacts": {"directory": str(case_dir), "virtual_path": path}}
        results.append(case)
        try:
            require(provenance, identity_error is None, identity_error)
            if slot is None:
                data = reader.read_effective(path)
                owner = ARCHIVES.index(baseline["assets"][path]["archive"])
            else:
                name, archive = reader.archives[slot]
                require(name, name == ARCHIVES[slot], "listfile archive order mismatch")
                require(path, archive.has(path), f"{name}: no listfile; enumeration cannot be complete")
                data = archive.read(path, required=True)
                require(data, isinstance(data, bytes) and bool(data), f"{name}: empty/unsupported listfile")
                require(data, b"\x00" not in data and any(line.strip() for line in data.splitlines()),
                        f"{name}: malformed listfile payload")
                owner = slot
            expected_sha = hashlib.sha256(data).hexdigest()
            case.update(input_sha256=expected_sha, expected_sha256=expected_sha)
            (case_dir / "expected.json").write_text(json.dumps({"path": path, "archive": ARCHIVES[owner],
                "size": len(data), "sha256": expected_sha}, indent=2), encoding="utf-8")
            args = [str(Path(probe).resolve()), "dump", str(Path(game_dir).resolve()), path, "actual.bin"]
            if slot is not None: args.append(str(slot))
            child = subprocess.run(args, cwd=case_dir, shell=False, capture_output=True, timeout=30)
            (case_dir / "stdout.txt").write_bytes(child.stdout); (case_dir / "stderr.txt").write_bytes(child.stderr)
            require(child, child.returncode == 0, f"editor resource probe failed: {child.returncode}")
            matches = re.findall(rb"^RESOURCE_RESULT slot=([0-3]) size=([0-9]+)\r?$", child.stdout, re.MULTILINE)
            require(child, len(matches) == 1, "resource result marker missing/ambiguous")
            actual_slot, actual_size = map(int, matches[0])
            actual = (case_dir / "actual.bin").read_bytes()
            require(actual, len(actual) == actual_size, "probe payload/declared size mismatch")
            actual_sha = hashlib.sha256(actual).hexdigest()
            failures = []
            if actual_slot != owner:
                failures.append({"path": "$.archive", "expected": ARCHIVES[owner], "actual": ARCHIVES[actual_slot]})
            if actual_sha != expected_sha:
                failures.append({"path": "$.sha256", "expected": expected_sha, "actual": actual_sha})
            case.update(status="mismatch" if failures else "pass", failures=failures,
                        actual_sha256=actual_sha, archive=ARCHIVES[actual_slot],
                        coverage={"distinct_inputs": 1, "bytes": len(actual)})
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
            case.update(status="unavailable", failures=[{"reason": str(error)}])
        (case_dir / "result.json").write_text(json.dumps(case, indent=2), encoding="utf-8")
    try:
        reader.verify_files()
        if provenance:
            require(provenance, provenance["source_digest"] == source_digest(SOURCE_MANIFEST), "resource probe source changed during run")
            require(provenance, provenance["executable_sha256"] == file_digest(Path(probe)), "resource probe executable changed during run")
        require(contract, contract["driver_sha256"] == file_digest(Path(__file__)), "resource driver changed during run")
    except (OSError, ValueError) as error:
        limits.append(str(error))
    counts = Counter(case["status"] for case in results)
    report["counts"] = dict(sorted(counts.items()))
    report["distinct_inputs"] = len({case["input_sha256"] for case in results if case["status"] == "pass"})
    report["status"] = "unavailable" if not results or counts["unavailable"] else (
        "mismatch" if counts["mismatch"] else "partial" if limits else "pass")
    report["required_ready"] = report["status"] == "pass"
    (run_dir / "results.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--game-dir", required=True, type=Path)
    parser.add_argument("--profile", type=Path, default=ROOT / "test/equivalence/fixtures/resource-cases.json")
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--out-dir", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        baseline = load_baseline(args.baseline)
        with VerifiedArchives(args.game_dir, baseline) as reader:
            report = run_resources(baseline, reader, read_json(args.profile), args.game_dir, args.probe, args.out_dir)
        print(f"Resources: {report['counts']}; required_ready={report['required_ready']}; {report['run_dir']}")
        return 0 if report["required_ready"] else 1
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, ImportError) as error:
        print(f"Resource corpus unavailable: {error}")
        return 2


if __name__ == "__main__":
    raise SystemExit(main())

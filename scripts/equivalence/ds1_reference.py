"""Identified vanilla DS1 reader sweep; native game-loader proof is a separate lane."""
import argparse
from collections import Counter
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from .baseline import ARCHIVES, BINARIES, _ds1_metadata, file_digest, normalize_virtual
from .contracts import (canonical_digest, load_baseline, payload_digest, read_json,
                        require, validate_baseline, validate_contract)
from .compare import field_differences
from .ds1_cases import MAP_FIELDS, canonical_map
from .ds1_probe import ROOT, probe_identity, source_digest

CORPUS_PROFILE = {"schema": "ds1edit.corpus-profile/1", "id": "ds1-reader-corpus-113c",
    "outputs": ["complete canonical snapshot", "version/width/height", "declared DT1 identities"],
    "limitations": ["Reader/schema and declared dependency identity only; no original-game loader comparison.",
                    "DT1 payloads are identified, not decoded or rendered by this sweep."]}


class VerifiedArchives:
    """Read only the explicit original archive chain and verify every consumed byte."""
    def __init__(self, game_dir, baseline, reader_factory=None):
        self.baseline = validate_baseline(copy.deepcopy(baseline))
        require(baseline, baseline["build"] == "vanilla-113c", "not the vanilla-113c baseline")
        require(baseline, tuple(a["name"] for a in baseline["archives"]) == ARCHIVES and
                set(baseline["binaries"]) == set(BINARIES), "unexpected original binary/archive set")
        game_dir = Path(game_dir).resolve()
        entries = {p.name.lower(): p for p in game_dir.iterdir() if p.is_file()}
        self.files, self.archives, self.verified = {}, [], {}
        for name, expected in [*baseline["binaries"].items(), *[(a["name"], a["sha256"]) for a in baseline["archives"]]]:
            require(name, name.lower() in entries, f"original file missing: {name}")
            self.files[name] = (entries[name.lower()], expected)
        self.verify_files()
        if reader_factory is None:
            from tools.d2mpq import D2Archive
            reader_factory = D2Archive
        try:
            for name in ARCHIVES:
                self.archives.append((name, reader_factory(self.files[name][0])))
        except Exception:
            self.close()
            raise

    def verify_files(self):
        for name, (path, expected) in self.files.items():
            require(path, file_digest(path) == expected, f"original file identity changed: {name}")

    def read_effective(self, path):
        require(path, normalize_virtual(path) == path and path in self.baseline["assets"],
                f"resource absent from identified manifest: {path}")
        expected = self.baseline["assets"][path]
        for name, archive in self.archives:
            if archive.has(path):
                require(name, name == expected["archive"], f"effective resource owner mismatch: {path}")
                data = archive.read(path, required=True)
                require(data, isinstance(data, bytes) and len(data) == expected["size"] and
                        hashlib.sha256(data).hexdigest() == expected["sha256"], f"resource payload mismatch: {path}")
                self.verified[path] = {"path": path, **{key: expected[key] for key in ("archive", "size", "sha256")}}
                return data
        raise ValueError(f"identified resource not found: {path}")

    def verify_resource(self, path):
        if path not in self.verified:
            self.read_effective(path)
        return self.verified[path]

    def close(self):
        for _, archive in self.archives:
            archive.close()
        self.archives = []

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def _write_report(report, run_dir):
    counts = Counter(case["status"] for case in report["cases"])
    report["counts"] = dict(sorted(counts.items()))
    report["reader_counts"] = dict(sorted(Counter(case.get("reader_status", "not_run") for case in report["cases"]).items()))
    report["completed"] = len(report["cases"]) - counts["not_run"]
    report["distinct_inputs"] = len({case["input_sha256"] for case in report["cases"]
                                     if case["status"] == "pass"})
    report["status"] = "unavailable" if not report["cases"] or counts["unavailable"] else (
        "mismatch" if counts["mismatch"] else (
            "partial" if counts["not_run"] or report["limitations"] else "pass"))
    report["required_ready"] = report["status"] == "pass"
    stage = run_dir / "results.json.stage"
    stage.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    stage.replace(run_dir / "results.json")


def sweep_catalogue(baseline, reader, probe_exe, out_dir, *, limit=None):
    validate_baseline(baseline)
    require(reader, reader.baseline["digest"] == baseline["digest"], "reader/baseline identity mismatch")
    require(limit, limit is None or type(limit) is int and limit >= 0, "invalid corpus limit")
    assets = baseline["assets"]
    require(assets, all(normalize_virtual(path) == path for path in assets), "noncanonical corpus paths")
    selected = sorted(path for path in assets if path.endswith(".ds1"))
    if "counts" in baseline:
        require(selected, baseline["counts"].get(".ds1", 0) == len(selected), "declared DS1 count mismatch")
    out_dir = Path(out_dir).resolve(); out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="ds1-corpus-", dir=out_dir))
    profile = {**CORPUS_PROFILE, "driver_sha256": file_digest(Path(__file__))}
    profile_digest = canonical_digest(profile)
    (run_dir / "reader-profile.json").write_text(json.dumps(profile, indent=2), encoding="utf-8")
    limits = list(baseline["enumeration"]["limitations"])
    if not baseline["enumeration"]["complete"]:
        limits.append("original archive enumeration is incomplete")
    if baseline.get("unresolved"):
        limits.append("unresolved original resources: " + ", ".join(baseline["unresolved"]))
    if baseline.get("required_ready") is False:
        limits.append("original baseline is not qualified")
    cases = [{"schema": "ds1edit.case/1", "id": "ds1-reader:" + name, "lane": "corpus",
              "platform": None, "required": True, "status": "not_run", "reader_status": "not_run", "contract_digest": profile_digest,
              "baseline_digest": baseline["digest"], "input_sha256": assets[name]["sha256"],
              "expected_sha256": None, "actual_sha256": None, "coverage": {"distinct_inputs": 0},
              "failures": [], "provenance": None, "limitations": list(CORPUS_PROFILE["limitations"])} for name in selected]
    report = {"schema": "ds1edit.ds1-corpus/1", "id": CORPUS_PROFILE["id"], "run_dir": str(run_dir),
              "baseline_digest": baseline["digest"], "selected": len(selected), "cases": cases,
              "limitations": limits, "scope": list(CORPUS_PROFILE["limitations"])}
    _write_report(report, run_dir)
    try:
        provenance = probe_identity(probe_exe, run_dir / "build")
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        for case in cases:
            case.update(status="unavailable", failures=[{"reason": str(error)}])
        _write_report(report, run_dir)
        return report
    for index, (name, case) in enumerate(zip(selected, cases)):
        case.update(platform=provenance["platform"], provenance=provenance)
        if limit is not None and index >= limit:
            continue
        case_dir = run_dir / f"case-{index:05d}"; case_dir.mkdir()
        case["artifacts"] = {"directory": str(case_dir), "virtual_path": name}
        try:
            data = reader.read_effective(name)
            dimensions, dependencies = _ds1_metadata(data)
            declared = assets[name]
            require(declared, dimensions == declared.get("dimensions"), "declared DS1 dimensions differ from payload")
            require(declared, dependencies == declared.get("dependencies", []), "declared DS1 dependencies differ from payload")
            case["dependencies"], dependency_errors = [], []
            for path in dependencies:
                try:
                    case["dependencies"].append(reader.verify_resource(path))
                except (OSError, ValueError, KeyError, TypeError, RuntimeError) as error:
                    dependency_errors.append({"resource": path, "reason": str(error)})
            case["expected_sha256"] = payload_digest({"dimensions": dimensions, "dependencies": dependencies})
            (case_dir / "input.ds1").write_bytes(data)
            (case_dir / "source.json").write_text(json.dumps({"path": name, **declared}, indent=2), encoding="utf-8")
            child = subprocess.run([str(Path(probe_exe).resolve()), "dump", "input.ds1", "--out", "actual.json"],
                                   cwd=case_dir, shell=False, capture_output=True, timeout=10)
            (case_dir / "stdout.txt").write_bytes(child.stdout); (case_dir / "stderr.txt").write_bytes(child.stderr)
            require(child, child.returncode == 0, f"real reader failed: {child.returncode}")
            require(data, file_digest(case_dir / "input.ds1") == declared["sha256"], "probe changed input bytes")
            actual = canonical_map(json.loads((case_dir / "actual.json").read_text(encoding="utf-8")), {})
            actual_dimensions = {key: actual[key] for key in dimensions}
            case["failures"] = field_differences(dimensions, actual_dimensions)
            case["reader_status"] = "mismatch" if case["failures"] else "pass"
            case["status"] = "unavailable" if dependency_errors else case["reader_status"]
            case["failures"].extend(dependency_errors)
            case["actual_sha256"] = payload_digest(actual)
            case["features"] = {"version": actual["version"], **actual["layer_counts"],
                "objects": len(actual["objects"]), "groups": len(actual["groups"]),
                "paths": len(actual["paths"]), "points": sum(len(path["points"]) for path in actual["paths"])}
            case["coverage"] = {"distinct_inputs": 1, "canonical_fields": len(actual), "dependencies": len(dependencies)}
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
            case.update(status="unavailable", reader_status="unavailable", failures=[{"reason": str(error)}])
        if (index + 1) % 25 == 0 or index + 1 == len(selected):
            _write_report(report, run_dir)
            print(f"DS1 reader: {index + 1}/{len(selected)}; {report['counts']}", flush=True)
    try:
        reader.verify_files()
        require(provenance, provenance["executable_sha256"] == file_digest(Path(probe_exe)), "probe executable changed during corpus run")
        require(provenance, provenance["source_digest"] == source_digest(), "probe source changed during corpus run")
        require(profile, profile["driver_sha256"] == file_digest(Path(__file__)), "corpus driver changed during run")
    except (OSError, ValueError) as error:
        report["limitations"].append(str(error))
    _write_report(report, run_dir)
    return report


def _empty_reference_case(contract, run_dir):
    return {"schema": "ds1edit.case/1", "id": contract.get("id", "ds1-loader-113c"),
        "lane": "live", "platform": None, "required": True, "status": "unavailable",
        "contract_digest": contract.get("digest"), "baseline_digest": contract.get("baseline_digest"),
        "input_sha256": None, "expected_sha256": None, "actual_sha256": None,
        "coverage": {"distinct_inputs": 0}, "provenance": None, "failures": [],
        "limitations": list(contract.get("limitations", [])), "artifacts": {"directory": str(run_dir)}}


def compare_saved_map(input_path, expected_map, contract, session, probe_exe, out_dir):
    """Compare a saved file only through a separately proven observation route.

    No DS1 native transport is shipped yet. A future session.observe_saved_map
    must verify originals/bytes/state BEFORE execution, and return the immediate
    raw-loader-stage observation. Merely discovering an RVA cannot enable calls.
    """
    out_dir = Path(out_dir).resolve(); out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="ds1-reference-", dir=out_dir))
    result = _empty_reference_case(contract, run_dir)
    try:
        source = Path(input_path).resolve()
        data = source.read_bytes()
        result["input_sha256"] = hashlib.sha256(data).hexdigest()
        expected = canonical_map(expected_map, {"normalizations": contract.get("normalizations", [])})
        result["expected_sha256"] = payload_digest(expected)
        require(contract, contract.get("schema") == "ds1edit.contract/1",
                "original loader contract is discovery-only; complete function body, ABI/state and outputs remain unverified")
        validate_contract(contract)
        recipe = contract.get("abi_recipe", {})
        require(recipe, all(recipe.get(key) is True for key in ("verified", "complete_function_body", "required_state_known")),
                "original loader ABI/state recipe is not verified")
        require(recipe, canonical_digest(recipe) == contract["reference"]["abi_recipe_digest"] and
                recipe.get("processing_stage") == "raw-ds1-before-id-remap", "unverified loader processing stage/recipe")
        require(session, session is not None and callable(getattr(session, "observe_saved_map", None)),
                "original loader observation capability unavailable; palette-only fleet transport cannot invoke this custom ABI")
        baseline = validate_baseline(getattr(session, "baseline", None))
        require(baseline, baseline["digest"] == contract["baseline_digest"], "original loader baseline mismatch")
        provenance = probe_identity(probe_exe, run_dir / "build")
        result.update(provenance=provenance, platform=provenance["platform"])
        (run_dir / "input.ds1").write_bytes(data)
        observed = session.observe_saved_map(contract, run_dir / "input.ds1")
        ref = contract["reference"]
        require(observed, observed.get("verified_before_call") is True, "original identity/state were not verified before call")
        require(observed, observed.get("baseline_digest") == baseline["digest"] and
                observed.get("module_sha256") == baseline["binaries"][ref["module"]] and
                observed.get("function_bytes_sha256") == ref["function_bytes_sha256"] and
                observed.get("adapter_digest") == ref["adapter_digest"], "original loader identity/function bytes mismatch")
        require(observed, observed.get("input_sha256") == result["input_sha256"], "original loader observed a different file")
        require(observed, observed.get("processing_stage") == recipe["processing_stage"],
                "original object-ID processing stage differs from raw DS1 fields")
        require(observed, isinstance(observed.get("accepted"), bool), "original acceptance result missing")
        if not observed["accepted"]:
            result.update(status="mismatch", failures=[{"path": "$.accepted", "expected": True, "actual": False}])
        else:
            missing = sorted(set(MAP_FIELDS) - set(observed.get("observed_fields", [])))
            if missing:
                result.update(status="partial", failures=[{"path": "$.map", "missing_fields": missing}])
            else:
                original = canonical_map(observed["map"], {})
                child = subprocess.run([str(Path(probe_exe).resolve()), "dump", "input.ds1", "--out", "actual.json"],
                                       cwd=run_dir, shell=False, capture_output=True, timeout=10)
                (run_dir / "stdout.txt").write_bytes(child.stdout); (run_dir / "stderr.txt").write_bytes(child.stderr)
                require(child, child.returncode == 0, f"real reader failed: {child.returncode}")
                actual = canonical_map(read_json(run_dir / "actual.json"), {})
                require(data, file_digest(source) == result["input_sha256"] and
                        file_digest(run_dir / "input.ds1") == result["input_sha256"], "reference/probe changed input bytes")
                failures = [{"observer": observer, **difference} for observer, value in (("original", original), ("editor", actual))
                            for difference in field_differences(expected, value)]
                result.update(status="mismatch" if failures else "pass", failures=failures,
                    actual_sha256=payload_digest({"original": original, "editor": actual}),
                    coverage={"distinct_inputs": 1, "canonical_fields": len(MAP_FIELDS)})
                (run_dir / "observation.json").write_text(json.dumps(observed, indent=2), encoding="utf-8")
                result["evidence"] = observed.get("evidence", [])
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        result.update(status="unavailable", failures=[{"reason": str(error)}])
    (run_dir / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def run_declared_references(baseline, cases_path, contract_path, probe_exe, out_dir, session=None):
    validate_baseline(baseline)
    declaration = read_json(cases_path)
    require(declaration, declaration.get("schema") == "ds1edit.ds1-reference-cases/1" and
            isinstance(declaration.get("cases"), list) and bool(declaration["cases"]), "nonempty declared DS1 reference cases required")
    ids = [case.get("id") for case in declaration["cases"]]
    require(ids, all(isinstance(item, str) and item for item in ids) and len(set(ids)) == len(ids), "invalid/duplicate reference case IDs")
    contract = read_json(contract_path)
    require(contract, contract["digest"] == canonical_digest(contract), "DS1 reference recipe digest mismatch")
    require(contract, contract.get("baseline_digest", baseline["digest"]) == baseline["digest"], "declared loader baseline mismatch")
    if contract.get("schema") == "ds1edit.reference-discovery/1":
        ref = contract["reference"]
        require(ref, ref["module_sha256"] == baseline["binaries"].get(ref["module"]), "discovered original module identity mismatch")
    out_dir = Path(out_dir).resolve(); out_dir.mkdir(parents=True, exist_ok=True)
    run_dir = Path(tempfile.mkdtemp(prefix="ds1-live-profile-", dir=out_dir))
    results = []
    for index, case in enumerate(declaration["cases"]):
        case_dir = run_dir / f"case-{index:05d}"; case_dir.mkdir()
        try:
            source = Path(cases_path).resolve().parent / case["input"]
            expected = read_json(Path(cases_path).resolve().parent / case["expected"])
            result = compare_saved_map(source, expected, contract, session, probe_exe, case_dir)
        except (OSError, ValueError, KeyError, TypeError) as error:
            result = _empty_reference_case(contract, case_dir)
            result["failures"] = [{"reason": str(error)}]
        result["id"] = case["id"]
        result["baseline_digest"] = baseline["digest"]
        (Path(result["artifacts"]["directory"]) / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
        results.append(result)
    report = {"schema": "ds1edit.ds1-live-profile/1", "baseline_digest": baseline["digest"],
              "run_dir": str(run_dir), "selected": len(ids), "cases": results,
              "limitations": list(declaration.get("limitations", [])),
              "required_ready": not declaration.get("limitations") and all(result["status"] == "pass" for result in results)}
    (run_dir / "results.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--game-dir", type=Path)
    mode.add_argument("--cases", type=Path, help="Explicit saved-map observation cases; no unverified native invocation")
    parser.add_argument("--contract", type=Path, default=ROOT / "test/equivalence/contracts/ds1-113c.json")
    parser.add_argument("--probe", required=True, type=Path)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--limit", type=int)
    args = parser.parse_args(argv)
    try:
        baseline = load_baseline(args.baseline)
        if args.cases:
            require(args.limit, args.limit is None, "--limit is only valid for a corpus sweep")
            report = run_declared_references(baseline, args.cases, args.contract, args.probe, args.out_dir)
            print(f"DS1 original loader: selected={report['selected']}; required_ready={report['required_ready']}; {report['run_dir']}")
            return 0 if report["required_ready"] else 1
        require(args.game_dir, args.game_dir is not None, "--game-dir is required for a corpus sweep")
        with VerifiedArchives(args.game_dir, baseline) as reader:
            report = sweep_catalogue(baseline, reader, args.probe, args.out_dir, limit=args.limit)
        print(f"DS1 corpus: {report['counts']}; required_ready={report['required_ready']}; {report['run_dir']}")
        return 0 if report["required_ready"] else 1
    except (OSError, ValueError, ImportError, RuntimeError) as error:
        print(f"DS1 corpus unavailable: {error}")
        return 2


if __name__ == "__main__":
    raise SystemExit(main())

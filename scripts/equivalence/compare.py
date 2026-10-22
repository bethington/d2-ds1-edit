"""Compare every declared output, with explicit masks and finite coverage."""
import argparse
import json
from pathlib import Path
import sys

from .contracts import (envelope, fields, load_baseline, load_contract,
    payload_digest, read_json, require, sha256, validate_capture, validate_contract,
    validate_payloads, validate_vectors)


def field_differences(expected, actual, path="$", masked=frozenset()):
    if path in masked:
        require(actual, type(expected) is int and type(actual) is int, "pointer masks require integer addresses")
        return []
    if type(expected) is not type(actual):
        return [{"path": path, "expected": expected, "actual": actual}]
    if isinstance(expected, dict):
        differences = []
        for key in sorted(expected.keys() | actual.keys()):
            child = path + "." + key
            if key not in expected or key not in actual:
                differences.append({"path": child, "expected": expected.get(key),
                                    "actual": actual.get(key), "reason": "missing/unexpected field"})
            else:
                differences.extend(field_differences(expected[key], actual[key], child, masked))
        return differences
    if isinstance(expected, list):
        if len(expected) != len(actual):
            return [{"path": path + ".length", "expected": len(expected), "actual": len(actual)}]
        return [d for i, (e, a) in enumerate(zip(expected, actual))
                for d in field_differences(e, a, f"{path}[{i}]", masked)]
    return [] if expected == actual else [{"path": path, "expected": expected, "actual": actual}]


def compare_case(contract: dict, expected: dict, actual: dict) -> dict:
    validate_contract(contract)
    envelope(expected, "ds1edit.capture/1", ["vectors", "input_sha256", "output_sha256",
        "contract_digest", "baseline_digest", "adapter_digest", "limitations"])
    require(expected, expected["contract_digest"] == contract["digest"] and
            expected["baseline_digest"] == contract["baseline_digest"] and
            expected["adapter_digest"] == contract["reference"]["adapter_digest"], "capture identity mismatch")
    validate_payloads(expected)
    for vector in expected["vectors"]:
        require(vector, all(k in vector["output"] for k in contract["outputs"]), "missing reference output")
    fields(actual, ["vectors", "lane", "provenance"], "candidate result")
    require(actual, actual["lane"] in ("portable", "corpus", "live"), "unknown lane")
    provenance = actual["provenance"]
    fields(provenance, ["source_digest", "executable_sha256", "build", "platform", "packages"], "provenance")
    require(provenance, sha256(provenance["source_digest"]) and sha256(provenance["executable_sha256"]),
            "candidate source/executable identities required")
    fields(provenance["build"], ["configuration", "compiler"], "build provenance")
    require(provenance, all(isinstance(provenance["build"][k], str) and provenance["build"][k]
            for k in ("configuration", "compiler")) and isinstance(provenance["platform"], str)
            and bool(provenance["platform"]) and isinstance(provenance["packages"], dict)
            and all(sha256(v) for v in provenance["packages"].values()), "invalid build/package provenance")
    # A missing candidate vector is a comparison failure, not an empty successful run.
    require(actual, isinstance(actual["vectors"], list), "candidate vectors must be a list")
    if actual["vectors"]:
        validate_vectors(actual["vectors"])
    by_id = {v["id"]: v for v in actual["vectors"]}
    failures, compared, distinct = [], [], set()
    masked = {rule["path"] for rule in contract["normalizations"] if rule["name"] == "mask_pointer_address"}
    for vector in expected["vectors"]:
        candidate = by_id.pop(vector["id"], None)
        if candidate is None or payload_digest(candidate["input"]) != payload_digest(vector["input"]):
            failures.append({"vector_id": vector["id"], "path": "$.input",
                             "expected": vector["input"], "actual": candidate and candidate["input"]})
            continue
        for difference in field_differences(vector["output"], candidate["output"], "$", masked):
            failures.append({"vector_id": vector["id"], **difference})
        compared.append(vector)
        distinct.add(payload_digest(vector["input"]))
    for vector_id in sorted(by_id):
        failures.append({"vector_id": vector_id, "path": "$", "reason": "unexpected vector"})
    axes, partial = {}, False
    for name, axis in contract["domain"]["axes"].items():
        values = {payload_digest(v["input"][name]) for v in compared if name in v["input"]}
        missing = None if axis["values"] is None else [v for v in axis["values"] if payload_digest(v) not in values]
        axes[name] = {"distinct_values": len(values), "missing": missing, "required": axis["required"]}
        partial |= axis["required"] and (missing is None or bool(missing))
    status = "mismatch" if failures else "partial" if partial or not distinct else "pass"
    return {"schema": "ds1edit.case/1", "id": contract["id"], "lane": actual["lane"],
        "platform": provenance["platform"], "required": contract["required"], "status": status,
        "contract_digest": contract["digest"], "baseline_digest": contract["baseline_digest"],
        "input_sha256": expected["input_sha256"], "expected_sha256": expected["output_sha256"],
        "actual_sha256": payload_digest(actual["vectors"]),
        "coverage": {"compared_vectors": len(compared), "distinct_inputs": len(distinct), "axes": axes},
        "failures": failures, "provenance": provenance,
        "limitations": list(dict.fromkeys(contract["limitations"] + expected["limitations"]))}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("contract", "baseline", "capture", "actual", "out"):
        parser.add_argument("--" + field, type=Path, required=True)
    options = parser.parse_args(argv)
    try:
        contract, baseline = load_contract(options.contract), load_baseline(options.baseline)
        capture = read_json(options.capture)
        validate_capture(capture, contract, baseline)
        result = compare_case(contract, capture, read_json(options.actual))
        options.out.parent.mkdir(parents=True, exist_ok=True)
        options.out.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        return 0 if result["status"] == "pass" else 1
    except (OSError, ValueError, TypeError, KeyError) as error:
        print(f"Equivalence inputs unavailable or invalid: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

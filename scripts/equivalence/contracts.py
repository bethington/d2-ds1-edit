"""Versioned, content-bound metadata for bounded original-game comparisons."""
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re


def payload_digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":"),
                         ensure_ascii=False, allow_nan=False).encode("utf-8")).hexdigest()


def canonical_digest(value: dict) -> str:
    return payload_digest({key: item for key, item in value.items() if key != "digest"})


def require(value, condition, message):
    if not condition:
        raise ValueError(message)
    return value


def sha256(value):
    return isinstance(value, str) and re.fullmatch(r"[0-9a-f]{64}", value) is not None


def fields(value, names, description):
    require(value, isinstance(value, dict), f"{description} must be an object")
    missing = set(names) - value.keys()
    require(value, not missing, f"{description}: missing {sorted(missing)}")


def envelope(value, schema, names):
    fields(value, ["schema", "digest", *names], schema)
    require(value, value["schema"] == schema, f"unsupported schema: {value['schema']}")
    require(value, sha256(value["digest"]) and value["digest"] == canonical_digest(value),
            f"{schema}: digest mismatch")


def strings(value, description, nonempty=False):
    require(value, isinstance(value, list) and all(isinstance(v, str) and v for v in value)
            and (bool(value) or not nonempty), f"invalid {description}")


def validate_normalizations(rules):
    require(rules, isinstance(rules, list), "normalizations must be a list")
    for rule in rules:
        fields(rule, ["name"], "normalization")
        if rule["name"] == "mask_pointer_address":
            fields(rule, ["path"], "pointer normalization")
            require(rule, isinstance(rule["path"], str) and
                    re.fullmatch(r"\$(?:\.[A-Za-z_][A-Za-z_0-9]*|\[\d+\])+", rule["path"]) is not None,
                    "invalid normalization path")
        elif rule["name"] == "ds1_writer_upgrade_v18":
            fields(rule, ["source_version"], "DS1 version normalization")
            require(rule, type(rule["source_version"]) is int and 2 <= rule["source_version"] <= 18,
                    "invalid DS1 source version")
        else:
            raise ValueError("unknown normalization")


def validate_contract(value):
    envelope(value, "ds1edit.contract/1", ["id", "kind", "baseline_digest", "reference",
             "domain", "outputs", "normalizations", "limitations", "required"])
    require(value, all(isinstance(value[k], str) and value[k] for k in ("id", "kind")),
            "contract id/kind required")
    require(value, sha256(value["baseline_digest"]), "invalid baseline digest")
    require(value, type(value["required"]) is bool, "required must be boolean")
    ref = value["reference"]
    fields(ref, ["module", "rva", "function_bytes_sha256", "abi_recipe_digest", "adapter_digest"], "reference")
    require(ref, isinstance(ref["module"], str) and bool(ref["module"])
            and type(ref["rva"]) is int and ref["rva"] >= 0, "invalid reference module/RVA")
    for key in ("function_bytes_sha256", "abi_recipe_digest", "adapter_digest"):
        require(ref, sha256(ref[key]), f"invalid {key}")
    strings(value["outputs"], "outputs", nonempty=True)
    strings(value["limitations"], "limitations")
    fields(value["domain"], ["axes"], "domain")
    axes = value["domain"]["axes"]
    require(axes, isinstance(axes, dict) and bool(axes), "domain axes required")
    for key, axis in axes.items():
        require(key, isinstance(key, str) and bool(key), "invalid axis name")
        fields(axis, ["required", "values"], "axis")
        require(axis, type(axis["required"]) is bool and
                (axis["values"] is None or isinstance(axis["values"], list)), "invalid axis")
        if isinstance(axis["values"], list):
            hashes = [payload_digest(v) for v in axis["values"]]
            require(axis, bool(hashes) and len(hashes) == len(set(hashes)), "axis values must be distinct and nonempty")
    validate_normalizations(value["normalizations"])
    for rule in value["normalizations"]:
        if rule["name"] == "ds1_writer_upgrade_v18":
            require(value, value["kind"].startswith("ds1-"), "DS1 normalization requires a DS1 adapter")
    return value


def validate_baseline(value):
    envelope(value, "ds1edit.baseline/1", ["build", "binaries", "archives", "enumeration", "assets", "render"])
    require(value, value["build"] == "vanilla-113c", "only vanilla-113c is supported")
    binaries = value["binaries"]
    require(binaries, isinstance(binaries, dict) and bool(binaries) and
            all(isinstance(k, str) and k and sha256(v) for k, v in binaries.items()), "invalid binary identities")
    archives = value["archives"]
    require(archives, isinstance(archives, list) and bool(archives), "archive identities required")
    for priority, archive in enumerate(archives):
        fields(archive, ["name", "sha256", "priority"], "archive")
        require(archive, isinstance(archive["name"], str) and archive["name"] and
                sha256(archive["sha256"]) and type(archive["priority"]) is int and
                archive["priority"] == priority, "invalid ordered archive identity")
    require(archives, len({v["name"].lower() for v in archives}) == len(archives), "duplicate archive")
    enumeration = value["enumeration"]
    fields(enumeration, ["sources", "limitations", "complete"], "enumeration")
    strings(enumeration["sources"], "enumeration sources", nonempty=True)
    strings(enumeration["limitations"], "enumeration limitations")
    require(enumeration, type(enumeration["complete"]) is bool, "invalid enumeration completeness")
    require(value, isinstance(value["assets"], dict), "assets must be an object")
    for path, asset in value["assets"].items():
        fields(asset, ["archive", "size", "sha256"], "asset")
        require(asset, asset["archive"] in {v["name"] for v in archives}
                and type(asset["size"]) is int and asset["size"] >= 0 and sha256(asset["sha256"]),
                f"invalid asset {path}")
    fields(value["render"], ["overlays", "preferences", "gamma", "palette", "zoom", "frame", "seed"], "render")
    require(value, value["render"]["overlays"] is False and value["render"]["preferences"] is False,
            "vanilla baseline must disable overlays/preferences")
    return value


def load_contract(path: Path) -> dict:
    return validate_contract(read_json(path))


def load_baseline(path: Path) -> dict:
    return validate_baseline(read_json(path))


def read_json(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            require(key, key not in result, f"duplicate JSON key: {key}")
            result[key] = value
        return result
    with Path(path).open(encoding="utf-8") as stream:
        return json.load(stream, object_pairs_hook=unique,
                         parse_constant=lambda item: require(item, False, f"invalid JSON number {item}"))


def validate_vectors(vectors):
    require(vectors, isinstance(vectors, list) and bool(vectors), "nonempty vectors required")
    ids = set()
    for vector in vectors:
        fields(vector, ["id", "input", "output"], "vector")
        require(vector, isinstance(vector["id"], str) and vector["id"] and vector["id"] not in ids,
                "duplicate/invalid vector ID")
        require(vector, isinstance(vector["input"], dict) and isinstance(vector["output"], dict),
                "vector input/output must be objects")
        ids.add(vector["id"])


def validate_payloads(capture):
    validate_vectors(capture["vectors"])
    for field in ("input", "output"):
        digest = payload_digest([{"id": v["id"], field: v[field]} for v in capture["vectors"]])
        require(capture, capture[field + "_sha256"] == digest, f"{field} payload digest mismatch")


def validate_capture(capture: dict, contract: dict, baseline: dict) -> None:
    validate_contract(contract)
    validate_baseline(baseline)
    envelope(capture, "ds1edit.capture/1", ["contract_digest", "baseline_digest", "adapter_digest",
        "originals", "captured_at", "evidence", "input_sha256", "output_sha256", "vectors", "limitations"])
    require(capture, capture["contract_digest"] == contract["digest"], "contract identity mismatch")
    require(capture, capture["baseline_digest"] == baseline["digest"] == contract["baseline_digest"],
            "baseline identity mismatch")
    require(capture, capture["adapter_digest"] == contract["reference"]["adapter_digest"], "adapter identity mismatch")
    require(capture, capture["originals"] == baseline["binaries"], "original binary identity mismatch")
    require(contract, contract["reference"]["module"] in baseline["binaries"], "reference module not identified")
    strings(capture["evidence"], "supporting evidence", nonempty=True)
    strings(capture["limitations"], "capture limitations")
    require(capture, isinstance(capture["captured_at"], str), "capture timestamp required")
    try:
        timestamp = datetime.fromisoformat(capture["captured_at"].replace("Z", "+00:00"))
        require(timestamp, timestamp.tzinfo is not None and timestamp.utcoffset() == timezone.utc.utcoffset(timestamp),
                "capture timestamp must be UTC")
    except (TypeError, ValueError) as error:
        raise ValueError("invalid UTC capture timestamp") from error
    validate_payloads(capture)
    if "vector_count" in contract["domain"]:
        count = contract["domain"]["vector_count"]
        require(count, type(count) is int and count > 0 and len(capture["vectors"]) == count,
                "capture vector count differs from declared domain")
    for vector in capture["vectors"]:
        require(vector, all(k in vector["output"] for k in contract["outputs"]), "missing reference output")

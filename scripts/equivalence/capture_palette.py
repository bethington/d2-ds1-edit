"""Capture scalar original-game answers for authored palettes and RGB queries."""
import argparse
from datetime import datetime, timezone
import itertools
import json
import os
from pathlib import Path
import sys

from .contracts import (canonical_digest, load_baseline, load_contract, payload_digest,
                         read_json, require, validate_capture)
from .fleet_adapter import FleetReferenceSession, ReferenceUnavailable


def authored_inputs():
    palette = bytes(component for i in range(256)
                    for component in (i, (73 * i) % 256, (151 * i) % 256, 255 if i else 0))
    vectors, seen = [], set()
    def append(name, kind, colors, rgb):
        data = {"palette_hex": colors.hex(), "rgb": list(rgb), "palette_kind": kind}
        digest = canonical_digest(data)
        if digest not in seen:
            vectors.append({"id": name, "input": data})
            seen.add(digest)
    for i in range(1, 256):
        append(f"exact-{i:03d}", "permuted", palette, (i, (73 * i) % 256, (151 * i) % 256))
    for r, g, b in itertools.product((0, 127, 255), repeat=3):
        append(f"grid-{r}-{g}-{b}", "permuted", palette, (r, g, b))
    for kind, first, second, query in (
        ("duplicate", (10, 10, 10), (10, 10, 10), (10, 10, 10)),
        ("equidistant", (0, 10, 10), (2, 10, 10), (1, 10, 10))):
        colors = bytes((*query, 0, *first, 255, *second, 255)) + bytes((255, 255, 255, 255)) * 253
        append(kind + "-first-index", kind, colors, query)
    return {"schema": "ds1edit.palette-inputs/1", "generator": "authored-palette-v1", "seed": 0,
            "vectors": vectors}


def capture_vectors(session, contract, baseline, vectors, required_count):
    require(vectors, isinstance(vectors, list) and len(vectors) > 0 and len(vectors) == required_count,
            "empty or truncated reference vector set")
    declared_count = contract["domain"].get("vector_count", required_count)
    require(vectors, declared_count == required_count, "declared reference vector count mismatch")
    require(vectors, len({v["id"] for v in vectors}) == len(vectors), "duplicate vector IDs")
    captured = [{**v, "output": session.invoke(contract, v)} for v in vectors]
    capture = {"schema": "ds1edit.capture/1", "contract_digest": contract["digest"],
        "baseline_digest": baseline["digest"], "adapter_digest": session.adapter_digest,
        "originals": baseline["binaries"], "captured_at": datetime.now(timezone.utc).isoformat(),
        "evidence": session.evidence, "vectors": captured,
        "limitations": ["Finite authored palette/query set; no general equivalence claim.",
                        "Only Game.exe identity, mapped target DLL file, and invoked routine live bytes checked; other baseline DLLs not invoked."]}
    for field in ("input", "output"):
        capture[field + "_sha256"] = payload_digest([{ "id": v["id"], field: v[field]} for v in captured])
    capture["digest"] = canonical_digest(capture)
    validate_capture(capture, contract, baseline)
    return capture


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "contract", "inputs", "fleet-root", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", required=True, type=int)
    options = parser.parse_args(argv)
    try:
        baseline, contract = load_baseline(options.baseline), load_contract(options.contract)
        fixture = read_json(options.inputs)
        require(fixture, canonical_digest(fixture) == contract["domain"]["fixture_digest"], "authored fixture identity mismatch")
        session = FleetReferenceSession(options.fleet_root, options.host, options.port,
                                        os.environ.get("D2FLEET_TOKEN", ""), baseline)
        capture = capture_vectors(session, contract, baseline, fixture["vectors"],
                                  required_count=contract["domain"]["vector_count"])
        options.out.parent.mkdir(parents=True, exist_ok=True)
        with options.out.open("x", encoding="utf-8") as stream:
            json.dump(capture, stream, indent=2)
            stream.write("\n")
        print(f"Captured {len(capture['vectors'])} original vectors: {options.out}")
        return 0
    except (OSError, ValueError, KeyError, ReferenceUnavailable) as error:
        print(f"Reference capture unavailable: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

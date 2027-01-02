"""Turn the local corpus and live tools' output into release-gate cases.

``baseline.py``, ``ds1_sweep.py``, ``ds1_reference.py`` and ``capture_palette.py``
write their own reports. The gate reads ``ds1edit.case/1`` objects with exact IDs
that are bound to one candidate. This module makes those, and nothing else does::

    python -m scripts.equivalence.local_cases corpus --candidate candidate-windows-x86.json \
        --baseline B --sweep SWEEP_DIR --out DIR
    python -m scripts.equivalence.local_cases ds1 --candidate C --loader LOADER_DIR --out DIR
    python -m scripts.equivalence.local_cases replay --candidate C --id ID \
        --capture NEW_CAPTURE --probe PROBE.exe --out DIR

``corpus``  ``corpus.baseline.manifest``, ``corpus.ds1.read-all`` and
            ``corpus.ds1.assets-resolved``
``ds1``     ``ds1-113c`` (live) and its two controls, from a ``--build-matrix`` run
``replay``  ``palette-nearest-113c``, ``decoders-113c`` or ``visual-values-113c`` (live),
            from a capture of the original made for this candidate

It refuses (exit 2, nothing written) a run of an executable the candidate does not
name, a checkout that is not the candidate's source, and incomplete input. The
probes the runs need are in the candidate run's ``probes-windows-x86`` artifact:
a probe built elsewhere has another hash and proves nothing about the candidate.

Exit 0 when every case written passed, 1 when one did not, 2 when refused.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

if __package__ in (None, ""):  # pragma: no cover
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence import baseline as B  # noqa: E402
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import ds1_reference as R  # noqa: E402
from scripts.equivalence import ds1_sweep as S  # noqa: E402
from scripts.equivalence import original_cases as O  # noqa: E402
from scripts.equivalence import qualify as Q  # noqa: E402
from scripts.equivalence import replay as RP  # noqa: E402

TOOL = "local_cases/1"
REPO = Path(__file__).resolve().parents[2]
EQ = REPO / "test" / "equivalence"
VISUAL_PROFILE = EQ / "profiles" / "visual-core.json"
DS1_CONTRACT = EQ / "contracts" / "ds1-113c.json"
PALETTE_CONTRACT = EQ / "contracts" / "palette-nearest-113c.json"
IDENTITY_BASELINE = EQ / "fixtures" / "palette-nearest-baseline.json"
PALETTE_CAPTURE = EQ / "fixtures" / "palette-nearest-capture.json"

#: Gate entry -> the committed contract and recording CI replays.
REPLAYED = {"palette-nearest-113c": (PALETTE_CONTRACT, PALETTE_CAPTURE)}
REPLAYED.update({s.id: (s.contract_path, s.capture_path) for s in O.SPECS.values()})

#: Every class ds1_sweep gives a key. Any other counts as unclassified.
RESOLVED_CLASSES = ("resolved", "level_type_context_dependent", "no_lvlprest_reference")
UNRESOLVED_CLASSES = ("dt1_missing_from_corpus", "level_type_unresolved")

#: Gate feature -> the ds1-loader contract axes that prove it.
DS1_FEATURES = {
    "tile-layers": ("wall_layers_1_to_4", "floor_layers_1_to_2"),
    "orientations": ("orientations",),
    "objects": ("objects_and_flags", "object_id_remap"),
    "paths": ("paths_and_actions",),
    "groups-tags": ("groups_and_tags",),
    "format-upgrade": ("format_upgrade_to_v18",),
    "edited-values": ("edited_values",),
}
DS1_CONTROLS = {
    "control.ds1-113c.omitted-field": "ds1-loader/control_omitted_object_flags",
    "control.ds1-113c.wrong-layer-order": "ds1-loader/control_wrong_layer_order",
}


class LocalCaseError(Exception):
    """Input that can't become evidence about this candidate."""


def _json(path: Path) -> dict:
    try:
        return C.load_json_object(Path(path))
    except (OSError, ValueError, C.ValidationError) as exc:
        raise LocalCaseError("unreadable %s: %s" % (path, exc)) from exc


def load_candidate(path: Path, root: Path = REPO) -> dict:
    m = _json(path)
    if m.get("schema") != Q.PLATFORM_MANIFEST_SCHEMA:
        raise LocalCaseError("%s is not a %s" % (path, Q.PLATFORM_MANIFEST_SCHEMA))
    try:
        C._check_digest(m, "manifest")
    except C.ValidationError as exc:
        raise LocalCaseError("manifest %s: %s" % (path, exc)) from exc
    here = Q.source_state_digest(root)
    if here != m["source"]["source_state_digest"]:
        raise LocalCaseError("this checkout is not the candidate's source; check out commit %s"
                             % m["source"].get("commit"))
    return m


def _bind(candidate: dict, sha, what: str) -> dict:
    names = sorted(n for n, h in candidate["executables"].items() if h == sha)
    if not names:
        raise LocalCaseError("%s used executable %s, which is not one of the candidate's; take "
                             "the probe from the candidate run's probes artifact" % (what, sha))
    return {"name": names[0], "sha256": sha}


def _case(cid, lane, candidate, status, coverage, *, failures=(), executable=None,
          contract_digest=None, baseline_digest=None, reference=None, evidence=None,
          limitations=()) -> dict:
    cand = {"source_state": dict(candidate["source"]), "packages": []}
    if executable:
        cand["executable"] = dict(executable)
    cov = {"distinct_inputs_compared": 0, "uncovered_required_axes": []}
    cov.update(coverage)
    failures = list(failures)
    cov.setdefault("failures_total", len(failures))
    return Q.validate_case({
        "schema": C.CASE_SCHEMA, "id": cid, "lane": lane, "platform": candidate["platform"],
        "required": True, "status": status, "success_outcome": "pass",
        "contract_digest": contract_digest, "baseline_digest": baseline_digest,
        "input_sha256": None, "expected_sha256": None,
        "actual_sha256": C.payload_sha256(evidence) if evidence is not None else None,
        "coverage": cov, "failures": failures[:64],
        "provenance": {"tool": TOOL, "candidate": cand, "reference": reference or {}},
        "limitations": list(limitations)}, cid)


# ---------------------------------------------------------------------------
# Corpus
# ---------------------------------------------------------------------------

def reviewed_corpus_digest() -> str:
    """The corpus manifest the reviewed reference images are pinned to."""
    return _json(VISUAL_PROFILE)["baseline"]["digest"]


def baseline_case(candidate: dict, baseline: dict, *, reviewed: str | None = None) -> dict:
    """``corpus.baseline.manifest``: the corpus is the reviewed one, all of it read.

    A manifest of other bytes, or made from another name list, is ``unavailable``:
    it says nothing about whether this one is complete. A listed file that could
    not be read is a ``mismatch``.
    """
    reviewed = reviewed or reviewed_corpus_digest()
    limits = list((baseline.get("enumeration") or {}).get("limits", []))
    unreadable = [x for x in limits if x.endswith("is not readable")]
    assets = baseline.get("assets") or []
    failures, status = [], "pass"
    if baseline["digest"] != reviewed:
        status = "unavailable"
        failures.append({"kind": "baseline", "detail": "corpus manifest %s is not the reviewed %s"
                         % (baseline["digest"], reviewed)})
    elif unreadable or not assets:
        status = "mismatch"
        failures = [{"kind": "unreadable", "detail": x} for x in unreadable] or [
            {"kind": "empty", "detail": "the manifest lists no assets"}]
    return _case(
        "corpus.baseline.manifest", "corpus", candidate, status,
        {"inputs_enumerated": len(assets) + len(unreadable), "inputs_accounted": len(assets),
         "unclassified": 0, "distinct_inputs_compared": len({a["sha256"] for a in assets}),
         "counts": (baseline.get("enumeration") or {}).get("counts", {}),
         "dependencies_unresolved": {t: len(d["unresolved"]) for t, d in
                                     (baseline.get("dependencies") or {}).items()}},
        failures=failures, baseline_digest=B.identity_baseline(baseline)["digest"],
        reference={"corpus_baseline_digest": baseline["digest"]},
        evidence={"corpus": baseline["digest"]}, limitations=limits)


def load_sweep(sweep_dir: Path, baseline: dict) -> list:
    """The sweep's cases, one for each DS1 of *baseline* and no others."""
    agg = _json(Path(sweep_dir) / "aggregate.json")
    if agg.get("schema") != "ds1edit.ds1-sweep/1":
        raise LocalCaseError("%s holds no DS1 sweep" % sweep_dir)
    if agg.get("baseline_digest") != baseline["digest"]:
        raise LocalCaseError("the sweep read another corpus manifest")
    want = {S.case_id(a["path"]): a for a in baseline["assets"] if a.get("kind") == "ds1"}
    if not want:
        raise LocalCaseError("the corpus manifest lists no DS1")
    cases = []
    for cid, asset in sorted(want.items()):
        f = Path(sweep_dir) / "cases" / (S._slug(asset["path"]) + ".json")
        if not f.is_file():
            raise LocalCaseError("the sweep has no case for %s; was it run with --limit?"
                                 % asset["path"])
        c = _json(f)
        if c.get("id") != cid or c.get("baseline_digest") != baseline["digest"] \
                or c.get("input_sha256") != asset["sha256"]:
            raise LocalCaseError("%s is not this sweep's case for %s" % (f, asset["path"]))
        cases.append(c)
    return cases


def _worst(statuses) -> str:
    for s in ("mismatch", "unavailable", "not_run", "partial"):
        if s in statuses:
            return s
    return "pass"


def sweep_cases(candidate: dict, baseline: dict, cases: list, *,
                reviewed: str | None = None) -> list:
    """``corpus.ds1.read-all`` and ``corpus.ds1.assets-resolved``."""
    if baseline["digest"] != (reviewed or reviewed_corpus_digest()):
        raise LocalCaseError("the corpus manifest is not the reviewed one, so the list of DS1 "
                             "files may be incomplete")
    shas = {((c["provenance"].get("candidate") or {}).get("executable") or {}).get("sha256")
            for c in cases}
    if len(shas) != 1:
        raise LocalCaseError("the sweep's cases name %d probe executables" % len(shas))
    exe = _bind(candidate, shas.pop(), "the DS1 sweep")
    common = {"executable": exe, "baseline_digest": B.identity_baseline(baseline)["digest"],
              "reference": {"corpus_baseline_digest": baseline["digest"]},
              "limitations": list(S.SWEEP_LIMITATIONS)}
    done = [c for c in cases if c["status"] in ("pass", "mismatch")]
    read = _case(
        "corpus.ds1.read-all", "corpus", candidate, _worst({c["status"] for c in cases}),
        {"inputs_enumerated": len(cases), "inputs_accounted": len(done), "unclassified": 0,
         "distinct_inputs_compared": len({c["input_sha256"] for c in done})},
        failures=[{"kind": "ds1_" + c["status"], "path": c["ds1"]["path"],
                   "detail": c["failures"][0] if c["failures"] else None}
                  for c in cases if c["status"] != "pass"],
        evidence=[[c["id"], c["status"], c["actual_sha256"]] for c in cases], **common)

    # Assets: every key each DS1 needs has a known class. A tile file the game's
    # own tables name but the archives do not hold is a fact about the game's
    # data: it is listed here, not hidden and not blamed on the editor.
    classes, unresolved, unknown, bare = {}, [], [], []
    for c in cases:
        keys = (c.get("required_inputs") or {}).get("keys") or []
        if not keys:
            bare.append(c)
        for k in keys:
            classes[k["class"]] = classes.get(k["class"], 0) + 1
            if k["class"] in UNRESOLVED_CLASSES:
                unresolved.append({"ds1": c["ds1"]["path"], "key": k["key"], "class": k["class"]})
            elif k["class"] not in RESOLVED_CLASSES:
                unknown.append({"kind": "unclassified", "path": c["ds1"]["path"],
                                "detail": "%s: %s" % (k["key"], k["class"])})
    missing = sorted({u["key"] for u in unresolved})
    status = "mismatch" if unknown else "unavailable" if bare or not classes.get("resolved") \
        else "pass"
    limits = common.pop("limitations")
    if missing:
        limits = limits + ["%d key(s) the game's own tables name are not in its archives; they "
                           "are listed in coverage.unresolved_keys" % len(missing)]
    assets = _case(
        "corpus.ds1.assets-resolved", "corpus", candidate, status,
        {"inputs_enumerated": len(cases), "inputs_accounted": len(cases) - len(bare),
         "unclassified": len(unknown), "key_classes": classes,
         "unresolved_keys": missing,
         "distinct_inputs_compared": len({c["input_sha256"] for c in cases if c not in bare})
         if len(bare) < len(cases) else 0},
        failures=unknown + [{"kind": "no_keys", "path": c["ds1"]["path"],
                             "detail": "the sweep resolved no asset keys for this map"}
                            for c in bare],
        evidence={"classes": classes, "unresolved": unresolved}, limitations=limits, **common)
    return [read, assets]


# ---------------------------------------------------------------------------
# Live: DS1 loader
# ---------------------------------------------------------------------------

def loader_cases(candidate: dict, loader_dir: Path, contract: dict) -> list:
    """``ds1-113c`` and its controls from one ``ds1_reference --build-matrix`` run."""
    loader_dir = Path(loader_dir)
    summary = _json(loader_dir / "summary.json")
    if summary.get("contract_digest") != contract["digest"]:
        raise LocalCaseError("the loader run used another contract")
    adapter = summary.get("adapter")
    if not adapter:
        raise LocalCaseError("the loader run reached no game (%s)"
                             % summary.get("unavailable_reason"))
    exe = _bind(candidate, summary.get("probe_sha256"), "the loader run")
    results = {}
    for row in summary["cases"]:
        r = _json(loader_dir / "cases" / (row["id"].replace("/", "_") + ".json"))
        if r.get("id") != row["id"] or r.get("status") != row["status"] \
                or r.get("contract_digest") != contract["digest"]:
            raise LocalCaseError("case file of %s is not this run's" % row["id"])
        results[row["id"]] = r
    plain = [r for r in results.values() if not r.get("control")]
    axes = {}
    for r in plain:
        for ax in str(r.get("feature") or "").split(","):
            axes.setdefault(ax, []).append(r["status"])
    ok = {ax for ax, st in axes.items() if set(st) == {"pass"}}
    uncovered = sorted(ax for ax, v in contract["domain"]["axes"].items()
                       if v["required"] and ax not in ok)
    status = _worst({r["status"] for r in plain}) if plain else "not_run"
    if status == "pass" and uncovered:
        status = "partial"
    reference = {"adapter": adapter, "adapter_digest": C.payload_sha256(adapter),
                 "member": summary.get("member")}
    common = {"contract_digest": contract["digest"], "reference": reference,
              "baseline_digest": contract["baseline_digest"], "executable": exe,
              "limitations": contract["limitations"]}
    compared = [r for r in plain if r["status"] in ("pass", "mismatch")]
    out = [_case(
        "ds1-113c", "live", candidate, status,
        {"distinct_inputs_compared": len({r["input_sha256"] for r in compared}),
         "uncovered_required_axes": uncovered,
         "features_covered": sorted(f for f, need in DS1_FEATURES.items() if ok >= set(need))},
        failures=[{"kind": "loader_" + r["status"], "path": r["id"],
                   "detail": r["failures"][0] if r["failures"] else None}
                  for r in plain if r["status"] != "pass"],
        evidence=[[r["id"], r["status"], r["actual_sha256"]] for r in plain], **common)]
    for cid, source in DS1_CONTROLS.items():
        r = results.get(source)
        verdict = r.get("control_verdict") if r else "absent"
        ran = r is not None and r["status"] in ("pass", "mismatch")
        detected = verdict == "failed_as_required"
        out.append(_case(
            cid, "live", candidate, "pass" if detected else "mismatch" if ran else "not_run",
            {"control_detected": detected, "distinct_inputs_compared": 1 if ran else 0},
            failures=[] if detected else [{"kind": "control", "path": source, "detail": verdict}],
            evidence=[source, verdict, r["actual_sha256"] if r else None], **common))
    return out


# ---------------------------------------------------------------------------
# Live: what CI replays, asked again
# ---------------------------------------------------------------------------

def replay_case(cid: str, candidate: dict, capture_path: Path, probe: Path, work: Path, *,
                probe_prefix=()) -> dict:
    """*cid* (live): a new capture against the candidate's probe."""
    contract, committed = REPLAYED[cid]
    if not (contract.is_file() and committed.is_file()):
        raise LocalCaseError("%s has no committed recording" % cid)
    if _json(capture_path).get("digest") == _json(committed).get("digest"):
        raise LocalCaseError("that is the committed capture; the live lane needs one made for "
                             "this candidate (CI already replays the committed one)")
    if _json(capture_path).get("adapter_digest") != _json(committed).get("adapter_digest"):
        print("note: the d2-fleet used here is not the one the committed recordings were made "
              "with, so the gate will call this result stale. Use that d2-fleet, or run "
              "`original_capture record` and commit the result", file=sys.stderr)
    exe = _bind(candidate, Q.sha256_file(probe), "the %s replay" % cid)
    case = RP.replay(contract, IDENTITY_BASELINE, capture_path, probe, work,
                     probe_prefix=probe_prefix, lane="live")
    case["platform"] = candidate["platform"]
    prov = case["provenance"]
    prov["tool"] = TOOL
    prov["candidate"] = dict(prov.get("candidate") or {}, executable=exe,
                             source_state=dict(candidate["source"]))
    return Q.validate_case(case, case["id"])


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="python -m scripts.equivalence.local_cases",
                                 description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("corpus")
    p.add_argument("--baseline", required=True, type=Path, help="corpus-scope manifest")
    p.add_argument("--sweep", required=True, type=Path, help="a ds1_sweep --out-dir")
    d = sub.add_parser("ds1")
    d.add_argument("--loader", required=True, type=Path,
                   help="a ds1_reference --build-matrix --out-dir")
    n = sub.add_parser("replay")
    n.add_argument("--id", required=True, choices=sorted(REPLAYED))
    n.add_argument("--capture", required=True, type=Path)
    n.add_argument("--probe", required=True, type=Path)
    for x in (p, d, n):
        x.add_argument("--candidate", required=True, type=Path,
                       help="candidate-<platform>.json from the candidate's CI run")
        x.add_argument("--out", required=True, type=Path)
    a = ap.parse_args(argv)
    try:
        cand = load_candidate(a.candidate)
        if a.cmd == "corpus":
            base = C.load_baseline(a.baseline)
            cases = [baseline_case(cand, base)]
            cases += sweep_cases(cand, base, load_sweep(a.sweep, base))
        elif a.cmd == "ds1":
            cases = loader_cases(cand, a.loader, C.load_contract(DS1_CONTRACT))
        else:
            cases = [replay_case(a.id, cand, a.capture, a.probe, a.out / (a.id + "-replay"))]
    except (LocalCaseError, C.ValidationError, OSError, KeyError) as exc:
        print("local_cases: refused: %s" % exc, file=sys.stderr)
        return 2
    a.out.mkdir(parents=True, exist_ok=True)
    for c in cases:
        (a.out / ("%s.%s.json" % (c["id"], c["platform"]))).write_text(
            json.dumps(c, indent=1, sort_keys=True) + "\n", encoding="utf-8")
        print("%-12s %s" % (c["status"], c["id"]))
        for f in c["failures"][:5]:
            print("    - %s %s" % (f.get("path", f.get("kind")), f.get("detail", "")))
    return 0 if all(c["status"] == "pass" for c in cases) else 1


if __name__ == "__main__":  # pragma: no cover
    sys.exit(main())

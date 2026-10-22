"""Authored evidence only: these tests do not claim original-game agreement."""
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence.contracts import (canonical_digest, payload_digest,
    load_contract, load_baseline, validate_capture)
from scripts.equivalence.compare import compare_case, main


def sealed(value):
    value["digest"] = canonical_digest(value)
    return value


def evidence():
    baseline = sealed({"schema": "ds1edit.baseline/1", "build": "vanilla-113c",
        "binaries": {"D2CMP.dll": "a" * 64},
        "archives": [{"name": "patch_d2.mpq", "sha256": "b" * 64, "priority": 0}],
        "enumeration": {"sources": ["authored test"], "limitations": [], "complete": True},
        "assets": {}, "render": {"overlays": False, "preferences": False,
            "gamma": 1, "palette": "authored", "zoom": "1:4", "frame": 0, "seed": 0}})
    contract = sealed({"schema": "ds1edit.contract/1", "id": "authored-example",
        "kind": "structured", "baseline_digest": baseline["digest"],
        "reference": {"module": "D2CMP.dll", "rva": 0x9d30,
            "function_bytes_sha256": "c" * 64, "abi_recipe_digest": "d" * 64,
            "adapter_digest": "e" * 64},
        "domain": {"axes": {"x": {"required": True, "values": [1]}}},
        "outputs": ["return", "writes"], "normalizations": [],
        "limitations": ["authored validator test"], "required": True})
    capture = {"schema": "ds1edit.capture/1", "contract_digest": contract["digest"],
        "baseline_digest": baseline["digest"], "adapter_digest": "e" * 64,
        "originals": baseline["binaries"], "captured_at": "2026-10-21T00:00:00Z",
        "evidence": ["authored test, not a native call"], "limitations": [],
        "vectors": [{"id": "one", "input": {"x": 1},
                     "output": {"return": 3, "writes": [0, 255]}}]}
    reseal_capture(capture)
    actual = {"vectors": copy.deepcopy(capture["vectors"]), "lane": "portable",
        "provenance": {"source_digest": "f" * 64, "executable_sha256": "1" * 64,
            "build": {"configuration": "Release", "compiler": "authored"},
            "platform": "test", "packages": {}}}
    return baseline, contract, capture, actual


def reseal_capture(capture):
    for field in ("input", "output"):
        capture[field + "_sha256"] = payload_digest([
            {"id": v["id"], field: v[field]} for v in capture["vectors"]])
    sealed(capture)


class ContractTests(unittest.TestCase):
    def setUp(self):
        self.baseline, self.contract, self.capture, self.actual = evidence()

    def compare(self):
        return compare_case(self.contract, self.capture, self.actual)

    def test_matching_vector_and_bounded_coverage(self):
        validate_capture(self.capture, self.contract, self.baseline)
        result = self.compare()
        self.assertEqual("pass", result["status"])
        self.assertEqual(1, result["coverage"]["distinct_inputs"])
        self.assertEqual([], result["failures"])
        self.assertEqual(self.actual["provenance"], result["provenance"])

    def test_first_integer_difference(self):
        self.actual["vectors"][0]["output"]["return"] = 4
        result = self.compare()
        self.assertEqual("mismatch", result["status"])
        self.assertEqual("$.return", result["failures"][0]["path"])
        self.assertEqual(3, result["failures"][0]["expected"])

    def test_equal_return_different_memory_is_mismatch(self):
        self.actual["vectors"][0]["output"]["writes"][1] = 254
        result = self.compare()
        self.assertEqual("mismatch", result["status"])
        self.assertEqual("$.writes[1]", result["failures"][0]["path"])

    def test_missing_output_is_mismatch(self):
        del self.actual["vectors"][0]["output"]["writes"]
        self.assertEqual("mismatch", self.compare()["status"])

    def test_missing_reference_output_is_refused(self):
        del self.capture["vectors"][0]["output"]["writes"]
        del self.actual["vectors"][0]["output"]["writes"]
        reseal_capture(self.capture)
        with self.assertRaises(ValueError):
            self.compare()

    def test_boolean_input_cannot_impersonate_integer_input(self):
        self.actual["vectors"][0]["input"]["x"] = True
        self.assertEqual("mismatch", self.compare()["status"])

    def test_identity_mismatches_are_refused_even_with_resealed_capture(self):
        for field in ("baseline_digest", "contract_digest", "adapter_digest"):
            with self.subTest(field=field):
                capture = copy.deepcopy(self.capture)
                capture[field] = "9" * 64
                sealed(capture)
                with self.assertRaises(ValueError):
                    validate_capture(capture, self.contract, self.baseline)

    def test_modified_payload_is_refused(self):
        self.capture["vectors"][0]["output"]["return"] = 99
        sealed(self.capture)  # Re-signing the envelope must not hide stale payload hashes.
        with self.assertRaises(ValueError):
            validate_capture(self.capture, self.contract, self.baseline)

    def test_original_identity_is_bound(self):
        self.capture["originals"] = {"D2CMP.dll": "9" * 64}
        sealed(self.capture)
        with self.assertRaises(ValueError):
            validate_capture(self.capture, self.contract, self.baseline)

    def test_duplicate_ids_and_empty_capture_are_refused(self):
        for vectors in ([], self.capture["vectors"] * 2):
            with self.subTest(vectors=vectors):
                self.capture["vectors"] = vectors
                reseal_capture(self.capture)
                with self.assertRaises(ValueError):
                    validate_capture(self.capture, self.contract, self.baseline)

    def test_declared_vector_count_cannot_be_truncated(self):
        self.contract["domain"]["vector_count"] = 2
        sealed(self.contract)
        self.capture["contract_digest"] = self.contract["digest"]
        sealed(self.capture)
        with self.assertRaises(ValueError):
            validate_capture(self.capture, self.contract, self.baseline)

    def test_missing_metadata_is_refused(self):
        for field in ("evidence", "captured_at", "limitations"):
            capture = copy.deepcopy(self.capture)
            del capture[field]
            sealed(capture)
            with self.subTest(field=field), self.assertRaises(ValueError):
                validate_capture(capture, self.contract, self.baseline)

    def test_unknown_normalization_is_refused(self):
        self.contract["normalizations"] = [{"name": "ignore_everything"}]
        sealed(self.contract)
        with self.assertRaises(ValueError):
            self.compare()

    def test_uncovered_axis_is_partial(self):
        self.contract["domain"]["axes"]["x"]["values"] = [1, 2]
        sealed(self.contract)
        self.capture["contract_digest"] = self.contract["digest"]
        sealed(self.capture)
        result = self.compare()
        self.assertEqual("partial", result["status"])
        self.assertEqual([2], result["coverage"]["axes"]["x"]["missing"])

    def test_unknown_required_axis_is_partial(self):
        self.contract["domain"]["axes"]["x"]["values"] = None
        sealed(self.contract)
        self.capture["contract_digest"] = self.contract["digest"]
        sealed(self.capture)
        self.assertEqual("partial", self.compare()["status"])

    def test_pointer_mask_must_be_explicit_and_does_not_mask_writes(self):
        self.capture["vectors"][0]["output"]["address"] = 4096
        self.actual["vectors"][0]["output"]["address"] = 8192
        reseal_capture(self.capture)
        self.assertEqual("mismatch", self.compare()["status"])
        self.contract["normalizations"] = [{"name": "mask_pointer_address", "path": "$.address"}]
        sealed(self.contract)
        self.capture["contract_digest"] = self.contract["digest"]
        sealed(self.capture)
        self.assertEqual("pass", self.compare()["status"])
        self.actual["vectors"][0]["output"]["writes"][0] = 1
        self.assertEqual("mismatch", self.compare()["status"])

    def test_repeated_calls_do_not_inflate_distinct_coverage(self):
        second = copy.deepcopy(self.capture["vectors"][0])
        second["id"] = "repeat"
        self.capture["vectors"].append(second)
        self.actual["vectors"].append(copy.deepcopy(second))
        reseal_capture(self.capture)
        result = self.compare()
        self.assertEqual(2, result["coverage"]["compared_vectors"])
        self.assertEqual(1, result["coverage"]["distinct_inputs"])

    def test_constant_wrong_model_is_detected(self):
        second = {"id": "two", "input": {"x": 2}, "output": {"return": 4, "writes": [0, 255]}}
        self.capture["vectors"].append(second)
        reseal_capture(self.capture)
        wrong = copy.deepcopy(second)
        wrong["output"]["return"] = 3
        self.actual["vectors"].append(wrong)
        result = self.compare()
        self.assertEqual("mismatch", result["status"])
        self.assertEqual("two", result["failures"][0]["vector_id"])

    def test_absent_candidate_metadata_is_refused(self):
        del self.actual["provenance"]["source_digest"]
        with self.assertRaises(ValueError):
            self.compare()

    def test_loaders_check_schema_digest_and_build(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "metadata.json"
            for value, loader in ((self.contract, load_contract), (self.baseline, load_baseline)):
                path.write_text(json.dumps(value))
                self.assertEqual(value, loader(path))
                invalid = dict(value, digest="0" * 64)
                path.write_text(json.dumps(invalid))
                with self.assertRaises(ValueError):
                    loader(path)
            self.baseline["build"] = "modded"
            sealed(self.baseline)
            path.write_text(json.dumps(self.baseline))
            with self.assertRaises(ValueError):
                load_baseline(path)

    def test_digest_omits_only_own_digest(self):
        self.assertEqual(canonical_digest({"x": 1}), canonical_digest({"x": 1, "digest": "ignored"}))
        self.assertNotEqual(canonical_digest({"x": {"digest": 1}}),
                            canonical_digest({"x": {"digest": 2}}))

    def test_cli_agreement_mismatch_and_invalid_exit_codes(self):
        with tempfile.TemporaryDirectory(prefix="evidence paths ") as directory:
            root = Path(directory)
            argv = []
            for name, value in (("contract", self.contract), ("baseline", self.baseline),
                                ("capture", self.capture), ("actual", self.actual)):
                path = root / (name + ".json")
                path.write_text(json.dumps(value))
                argv.extend(["--" + name, str(path)])
            argv.extend(["--out", str(root / "result.json")])
            self.assertEqual(0, main(argv))
            self.actual["vectors"][0]["output"]["return"] = 9
            (root / "actual.json").write_text(json.dumps(self.actual))
            self.assertEqual(1, main(argv))
            (root / "capture.json").write_text("{}")
            self.assertEqual(2, main(argv))


if __name__ == "__main__":
    unittest.main()

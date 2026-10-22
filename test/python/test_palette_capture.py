"""Adapter guards use authored memory and mocked fleet transport."""
import copy
import hashlib
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence.fleet_adapter import FleetReferenceSession, ReferenceUnavailable
from scripts.equivalence.capture_palette import capture_vectors, authored_inputs
from scripts.equivalence.contracts import canonical_digest
from scripts.equivalence.compare import compare_case
from test_equivalence_contracts import evidence, sealed

ABI = {"convention": "stdcall", "palette_stride": 4, "palette_offset": 1,
       "search_count": 255, "channel_order": "RGBX",
       "return_policy": "low_byte_relative_plus_one", "watched_bytes": 1024}


class FakeMember:
    def __init__(self):
        self.instance_data = {"ok": True, "tier": "privileged", "exeSha256": "2" * 64,
                              "slot": 1, "version": "lod-113c"}
        self.function = b"authored routine bytes"
        self.palette = b""
        self.calls = []
        self.result = {"eax": 7, "fn": "0x6fe19d30", "memdiff": []}

    def instance(self):
        return self.instance_data

    def modules(self):
        return {"ok": True, "modules": [{"name": "D2CMP.dll", "base": "0x6fe10000",
                    "preferred_base": "0x6fe10000", "path": r"Z:\state\install\D2CMP.dll"}]}

    def read_rva(self, module, rva, length):
        return self.function

    def alloc(self, size):
        return 0x10000

    def write(self, address, data):
        self.palette = data

    def read(self, address, length):
        return self.palette

    def call(self, module, rva, **kwargs):
        self.calls.append((module, rva, kwargs))
        return self.result


class PaletteCaptureTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.baseline, self.contract, _, _ = evidence()
        self.baseline["binaries"]["Game.exe"] = "2" * 64
        sealed(self.baseline)
        self.member = FakeMember()
        self.contract.update(baseline_digest=self.baseline["digest"], abi_recipe=copy.deepcopy(ABI))
        self.contract["reference"].update(function_bytes_hex=self.member.function.hex(),
            function_bytes_sha256=hashlib.sha256(self.member.function).hexdigest(),
            abi_recipe_digest=canonical_digest(ABI), relocations=[])
        self.contract["outputs"] = ["index", "writes"]
        self.contract["domain"] = {"axes": {"palette_kind": {"required": True, "values": ["permuted"]}}}
        sealed(self.contract)
        self.vector = {"id": "query", "input": {"palette_hex": bytes(range(256)).hex() * 4,
                     "rgb": [12, 34, 56], "palette_kind": "permuted"}}
        transport = SimpleNamespace(Member=lambda *a, **k: self.member,
            bytes_agree=lambda want, live, relocs, delta: (want == live, "bytes differ"))
        for name, replacement in (("load_transport", lambda root: transport),
                                  ("adapter_identity", lambda root: "e" * 64),
                                  ("module_file_digest", lambda *a: "a" * 64)):
            p = patch("scripts.equivalence.fleet_adapter." + name, replacement)
            p.start()
            self.addCleanup(p.stop)

    def session(self):
        return FleetReferenceSession(self.root, "example", 8800, "redacted-test-token", self.baseline)

    def test_recipe_sets_stdcall_stack_and_relative_index(self):
        result = self.session().invoke(self.contract, self.vector)
        self.assertEqual({"index": 8, "writes": []}, result)
        args = self.member.calls[0][2]
        self.assertEqual([0x10004, 255, 12, 34, 56], args["stack"])
        self.assertFalse(args["cdecl"])
        self.assertEqual([(0x10000, 1024)], args["watch"])

    def test_wrong_original_function_bytes_are_refused_before_call(self):
        self.member.function = b"different"
        with self.assertRaises(ReferenceUnavailable):
            self.session().invoke(self.contract, self.vector)
        self.assertEqual([], self.member.calls)

    def test_wrong_original_module_hash_is_refused(self):
        with patch("scripts.equivalence.fleet_adapter.module_file_digest", return_value="9" * 64):
            with self.assertRaises(ReferenceUnavailable):
                self.session().invoke(self.contract, self.vector)
        self.assertEqual([], self.member.calls)

    def test_file_identity_is_measured_once_per_disposable_session(self):
        with patch("scripts.equivalence.fleet_adapter.module_file_digest", return_value="a" * 64) as digest:
            session = self.session()
            session.invoke(self.contract, self.vector)
            session.invoke(self.contract, self.vector)
        self.assertEqual(1, digest.call_count)

    def test_wrong_abi_recipe_is_refused(self):
        self.contract["abi_recipe"]["search_count"] = 256
        self.contract["reference"]["abi_recipe_digest"] = canonical_digest(self.contract["abi_recipe"])
        sealed(self.contract)
        with self.assertRaises(ReferenceUnavailable):
            self.session().invoke(self.contract, self.vector)
        self.assertEqual([], self.member.calls)

    def test_wrong_adapter_is_refused(self):
        self.contract["reference"]["adapter_digest"] = "9" * 64
        sealed(self.contract)
        with self.assertRaises(ReferenceUnavailable):
            self.session().invoke(self.contract, self.vector)

    def test_missing_privilege_or_wrong_executable_is_refused(self):
        for key, value in (("tier", "read"), ("exeSha256", "9" * 64), ("ok", False)):
            before = self.member.instance_data[key]
            self.member.instance_data[key] = value
            with self.subTest(key=key), self.assertRaises(ReferenceUnavailable):
                self.session()
            self.member.instance_data[key] = before

    def test_process_death_and_timeout_are_unavailable(self):
        for error in (ConnectionError("member died"), TimeoutError("timed out")):
            with patch.object(self.member, "call", side_effect=error):
                with self.subTest(error=error), self.assertRaises(ReferenceUnavailable):
                    self.session().invoke(self.contract, self.vector)

    def test_invalid_relative_index_or_fault_is_refused(self):
        for result in ({"eax": 255, "fn": "0x6fe19d30"},
                       {"eax": 0, "fn": "0x6fe19d30", "seh": {"code": 1}}):
            self.member.result = result
            with self.subTest(result=result), self.assertRaises(ReferenceUnavailable):
                self.session().invoke(self.contract, self.vector)

    def test_no_or_truncated_vectors_cannot_be_captured(self):
        session = self.session()
        for vectors, count in (([], 0), ([self.vector], 2)):
            with self.subTest(count=count), self.assertRaises(ValueError):
                capture_vectors(session, self.contract, self.baseline, vectors, required_count=count)
        self.assertEqual([], self.member.calls)

    def test_unexpected_writes_do_not_hide_behind_equal_return(self):
        session = self.session()
        capture = capture_vectors(session, self.contract, self.baseline, [self.vector], required_count=1)
        self.member.result["memdiff"] = [{"addr": "0x10000", "after": "ff" * 1024}]
        output = session.invoke(self.contract, self.vector)
        _, _, _, actual = evidence()
        actual["vectors"] = [{**self.vector, "output": output}]
        result = compare_case(self.contract, capture, actual)
        self.assertEqual("mismatch", result["status"])
        self.assertEqual(8, output["index"])

    def test_authored_inputs_cover_exact_grid_duplicates_and_ties(self):
        fixture = authored_inputs()
        vectors = fixture["vectors"]
        self.assertEqual(len(vectors), len({v["id"] for v in vectors}))
        kinds = {v["input"]["palette_kind"] for v in vectors}
        self.assertEqual({"permuted", "duplicate", "equidistant"}, kinds)
        exact = [v for v in vectors if v["id"].startswith("exact-")]
        self.assertEqual(255, len(exact))
        for index, vector in enumerate(exact, 1):
            self.assertEqual([index, (73 * index) % 256, (151 * index) % 256], vector["input"]["rgb"])
        self.assertEqual(len(vectors), len({canonical_digest(v["input"]) for v in vectors}))


if __name__ == "__main__":
    unittest.main()

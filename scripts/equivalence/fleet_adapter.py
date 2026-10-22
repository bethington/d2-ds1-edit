"""A palette-specific recipe using d2-fleet's installed transport, not a client copy."""
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import sys

from .baseline import file_digest
from .contracts import canonical_digest, require, validate_baseline, validate_contract

ABI = {"convention": "stdcall", "palette_stride": 4, "palette_offset": 1,
       "search_count": 255, "channel_order": "RGBX",
       "return_policy": "low_byte_relative_plus_one", "watched_bytes": 1024}


class ReferenceUnavailable(RuntimeError):
    """Identity, state, or execution prerequisites did not hold; never a pass."""


def load_transport(fleet_root):
    path = Path(fleet_root).resolve() / "reimpl" / "prove.py"
    if not path.is_file():
        raise ReferenceUnavailable("existing d2-fleet/reimpl/prove.py is required")
    spec = importlib.util.spec_from_file_location("_ds1edit_fleet_prove", path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def adapter_identity(fleet_root):
    here = Path(__file__).resolve().parent
    return canonical_digest({"fleet_adapter": file_digest(here / "fleet_adapter.py"),
        "capture_palette": file_digest(here / "capture_palette.py"),
        "transport": file_digest(Path(fleet_root) / "reimpl" / "prove.py")})


def module_file_digest(fleet_root, host, instance, module):
    """Bind the mapped file as well as the bytes called; no credential in arguments."""
    if host in ("localhost", "127.0.0.1", "::1"):
        return file_digest(Path(module["path"]))
    catalog = json.loads((Path(fleet_root) / "fleet" / "d2versions.json").read_text(encoding="utf-8"))
    matches = [h for h in catalog["hosts"] if h["address"] == host]
    require(matches, len(matches) == 1, "remote identity needs an existing catalogued SSH host")
    version, slot = instance["version"], instance["slot"]
    require(version, isinstance(version, str) and re.fullmatch(r"[A-Za-z0-9_-]+", version)
            and type(slot) is int and slot >= 0, "unsafe reference deployment identity")
    name = module["name"]
    require(name, re.fullmatch(r"[A-Za-z0-9_.-]+", name) is not None, "unsafe module name")
    require(module, module["path"].replace("\\", "/").lower() ==
            ("z:/state/install/" + name).lower(), "unrecognized remote mapped-file location")
    command = f"docker exec d2f-s{slot}-{version} sha256sum /state/install/{name}"
    result = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10",
                             matches[0]["ssh"], command], capture_output=True, text=True,
                            shell=False, timeout=20)
    require(result, result.returncode == 0, "remote mapped-file identity unavailable")
    digest = result.stdout.split()[0] if result.stdout.split() else ""
    require(digest, re.fullmatch(r"[0-9a-f]{64}", digest) is not None, "invalid remote file hash")
    return digest


class FleetReferenceSession:
    def __init__(self, fleet_root: Path, host: str, port: int, token: str, baseline: dict):
        self.baseline, self.fleet_root, self.host = validate_baseline(baseline), Path(fleet_root), host
        self.transport = load_transport(self.fleet_root)
        self.adapter_digest = adapter_identity(self.fleet_root)
        self.member = self.transport.Member(host, port, token, timeout=10)
        self.scratch = None
        self.verified_files = set()
        self.evidence = []
        try:
            require(token, bool(token), "privileged reference authentication is required")
            self.instance = self.member.instance()
            require(self.instance, self.instance.get("ok") and self.instance.get("tier") == "privileged",
                    "privileged reference member unavailable")
            require(self.instance, self.instance.get("exeSha256") == baseline["binaries"].get("Game.exe"),
                    "reference executable identity mismatch")
        except Exception as error:
            raise ReferenceUnavailable(f"reference setup: {error}") from error

    def invoke(self, contract: dict, vector: dict) -> dict:
        try:
            validate_contract(contract)
            ref = contract["reference"]
            require(contract, contract["baseline_digest"] == self.baseline["digest"], "baseline mismatch")
            require(contract, ref["module"] == "D2CMP.dll" and ref["rva"] == 0x9d30,
                    "adapter only supports the inspected 1.13c palette routine")
            require(contract, contract.get("abi_recipe") == ABI and
                    canonical_digest(contract["abi_recipe"]) == ref["abi_recipe_digest"], "unsupported ABI recipe")
            require(ref, ref["adapter_digest"] == self.adapter_digest, "adapter identity mismatch")
            original = bytes.fromhex(ref["function_bytes_hex"])
            require(original, hashlib.sha256(original).hexdigest() == ref["function_bytes_sha256"],
                    "original routine payload hash mismatch")
            # This leaf has no absolute references; introducing relocations requires new analysis.
            require(ref, ref.get("relocations") == [], "unexpected palette routine relocation recipe")
            mods = self.member.modules()
            matches = [m for m in mods.get("modules", []) if m["name"].lower() == ref["module"].lower()]
            require(mods, mods.get("ok") and len(matches) == 1, "reference module unavailable")
            module = matches[0]
            expected_hash = self.baseline["binaries"][ref["module"]]
            identity = (module["path"], module["base"], expected_hash)
            if identity not in self.verified_files:
                require(module, module_file_digest(self.fleet_root, self.host, self.instance, module) == expected_hash,
                        "mapped original module file identity mismatch")
                self.verified_files.add(identity)
            live = self.member.read_rva(ref["module"], ref["rva"], len(original))
            base = int(module["base"], 16)
            preferred = int(module["preferred_base"], 16)
            agrees, why = self.transport.bytes_agree(original, live, ref["relocations"], base - preferred)
            require(live, agrees, "original function bytes mismatch: " + why)
            data = vector["input"]
            palette = bytes.fromhex(data["palette_hex"])
            rgb = data["rgb"]
            require(palette, len(palette) == 1024, "palette must have 256 RGBA entries")
            require(rgb, isinstance(rgb, list) and len(rgb) == 3 and
                    all(type(v) is int and 0 <= v <= 255 for v in rgb), "invalid RGB query")
            if self.scratch is None:
                self.scratch = self.member.alloc(1024)
            self.member.write(self.scratch, palette)
            require(palette, self.member.read(self.scratch, 1024) == palette, "scratch staging verification failed")
            result = self.member.call(ref["module"], ref["rva"],
                stack=[self.scratch + 4, 255, *rgb], cdecl=False,
                watch=[(self.scratch, 1024)], timeout_ms=3000)
            require(result, not result.get("seh"), "reference call faulted")
            require(result, int(result["fn"], 16) == base + ref["rva"], "reference resolved a different function")
            index = result["eax"]
            require(index, type(index) is int and 0 <= index < 255, "out-of-range relative palette index")
            after = self.member.read(self.scratch, 1024)
            require(after, len(after) == 1024, "short watched-memory read")
            writes = [{"offset": i, "value": a} for i, (b, a) in enumerate(zip(palette, after)) if b != a]
            # The call route captures the immediate watched state, before later threads can run.
            for change in result.get("memdiff", []):
                require(change, int(change["addr"], 16) == self.scratch, "unexpected watched range")
                immediate = bytes.fromhex(change["after"])
                require(immediate, len(immediate) == 1024, "truncated immediate watched state")
                writes = [{"offset": i, "value": a} for i, (b, a) in enumerate(zip(palette, immediate)) if b != a]
            self.evidence = [f"mapped {ref['module']} SHA-256 {expected_hash}",
                f"live routine SHA-256 {ref['function_bytes_sha256']}",
                f"ABI {ref['abi_recipe_digest']}; verified original bytes before call",
                "Ghidra /Vanilla/1.13c/D2CMP.dll 0x6fe19d30..0x6fe19d9f; x86:LE:32:default"]
            return {"index": index + 1, "writes": writes}
        except Exception as error:
            raise ReferenceUnavailable(f"palette reference unavailable: {error}") from error

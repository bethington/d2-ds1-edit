"""Verify the DS1 probe was compiled from the declared current source scope."""
import json
from pathlib import Path
import subprocess

from .contracts import read_json, require, sha256
from .replay import file_digest

ROOT = Path(__file__).resolve().parents[2]
SOURCE_MANIFEST = ROOT / "test/equivalence/ds1-probe-sources.json"


def source_files(manifest=None):
    sources = read_json(SOURCE_MANIFEST if manifest is None else manifest)
    require(sources, isinstance(sources, list) and bool(sources) and
            all(isinstance(name, str) and name and not Path(name).is_absolute() and
                ".." not in name.split("/") and "\\" not in name and ":" not in name for name in sources),
            "invalid DS1 probe source manifest")
    require(sources, len(sources) == len(set(sources)), "duplicate DS1 source files")
    return sources


def source_digest(manifest=None):
    import hashlib
    records = "".join(f"{name}:{file_digest(ROOT / name)}\n" for name in source_files(manifest))
    return hashlib.sha256(records.encode("utf-8")).hexdigest()


def probe_identity(probe, out_dir, manifest=None):
    probe, out_dir = Path(probe).resolve(), Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    child = subprocess.run([str(probe), "--build-info"], cwd=out_dir,
                           shell=False, capture_output=True, timeout=10)
    (out_dir / "build-stdout.txt").write_bytes(child.stdout)
    (out_dir / "build-stderr.txt").write_bytes(child.stderr)
    require(child, child.returncode == 0, "DS1 probe build identity unavailable")
    build = json.loads(child.stdout)
    require(build, isinstance(build, dict) and all(isinstance(build.get(key), str) and build[key]
            for key in ("compiler", "configuration", "platform", "source_digest")), "incomplete DS1 build identity")
    require(build, sha256(build["source_digest"]) and build["source_digest"] == source_digest(manifest),
            "DS1 probe source state changed; rebuild required")
    return {"source_digest": build["source_digest"], "source_scope": source_files(manifest),
            "executable_sha256": file_digest(probe),
            "build": {key: build[key] for key in ("compiler", "configuration")},
            "platform": build["platform"], "packages": {}}

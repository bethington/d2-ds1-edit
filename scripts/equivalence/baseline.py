"""Explicit, local-only archive resolution; no loose files or user overlays."""
import argparse
from collections import Counter
import csv
import hashlib
import io
import json
import re
from pathlib import Path
import struct
import sys

from .contracts import canonical_digest, require, validate_baseline

ARCHIVES = ("patch_d2.mpq", "d2exp.mpq", "d2data.mpq", "d2char.mpq")
BINARIES = ("Game.exe", "D2Common.dll", "D2CMP.dll", "D2Client.dll", "D2Game.dll", "Storm.dll")
RESOURCE_TYPES = {".ds1", ".dt1", ".dcc", ".dc6", ".cof", ".pl2", ".pal", ".dat", ".txt"}


def file_digest(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def normalize_virtual(name):
    require(name, isinstance(name, str) and bool(name) and "\0" not in name, "invalid virtual name")
    normalized = name.replace("/", "\\").lower()
    require(name, not normalized.startswith("\\") and ":" not in normalized and
            all(part not in ("", ".", "..") for part in normalized.split("\\")),
            f"unsafe virtual name: {name!r}")
    return normalized


def _game_version(path):
    # This is identification metadata, not an authenticity/signature check.
    data = path.read_bytes()
    marker = struct.pack("<II", 0xFEEF04BD, 0x10000)
    positions = [i for i in range(len(data)) if data.startswith(marker, i)]
    require(data, len(positions) == 1 and positions[0] + 16 <= len(data), "missing/ambiguous Game.exe version record")
    ms, ls = struct.unpack_from("<II", data, positions[0] + 8)
    version = [ms >> 16, ms & 65535, ls >> 16, ls & 65535]
    require(version, version == [1, 0, 13, 60], f"Game.exe file version is not the selected 1.13c build: {version}")
    return version


def _tile_path(value, extension):
    value = value.strip().replace("/", "\\").lower()
    if value in ("", "0", "-1"):
        return None
    if not value.endswith(extension):
        value += extension
    # Historical DS1 file lists can contain an author-machine prefix. It is
    # metadata, never an extraction destination; retain only the virtual suffix.
    prefix = "data\\global\\tiles\\"
    if prefix in value:
        value = value[value.index(prefix):]
    elif not value.startswith("data\\"):
        value = prefix + value
    return normalize_virtual(value)


def _ds1_metadata(data):
    require(data, len(data) >= 12, "short DS1 header")
    version, width, height = struct.unpack_from("<3i", data)
    require(data, 0 <= version <= 18 and width >= 0 and height >= 0, "unsupported/invalid DS1 header")
    offset = 12 + (4 if version >= 8 else 0) + (4 if version >= 10 else 0)
    dependencies = []
    if version >= 3:
        require(data, offset + 4 <= len(data), "short DS1 file count")
        count, = struct.unpack_from("<i", data, offset)
        offset += 4
        require(data, 0 <= count <= len(data) - offset, "invalid DS1 file count")
        for _ in range(count):
            end = data.find(b"\0", offset)
            require(data, end >= offset, "unterminated DS1 filename")
            value = data[offset:end].decode("latin-1")
            offset = end + 1
            if value.lower().endswith(".dt1"):
                dependencies.append(_tile_path(value, ".dt1"))
    return {"version": version, "width": width + 1, "height": height + 1}, sorted(set(dependencies))


def _table_dependencies(path, data):
    if path not in (r"data\global\excel\lvltypes.txt", r"data\global\excel\lvlprest.txt"):
        return []
    extension = ".dt1" if path.endswith("lvltypes.txt") else ".ds1"
    rows = csv.DictReader(io.StringIO(data.decode("latin-1")), delimiter="\t")
    return sorted({name for row in rows for key, value in row.items()
                   if isinstance(key, str) and re.fullmatch(r"file[1-9][0-9]*", key.lower()) and value
                   and (name := _tile_path(value, extension))})


def build_baseline(game_dir: Path, extra_names: list[str], reader_factory=None) -> dict:
    game_dir = Path(game_dir).resolve()
    require(game_dir, game_dir.is_dir(), "explicit game directory does not exist")
    entries = {p.name.lower(): p for p in game_dir.iterdir() if p.is_file()}
    for name in ARCHIVES + BINARIES:
        require(name, name.lower() in entries, f"required original file missing: {name}")
    version = _game_version(entries["game.exe"])
    binaries = {name: file_digest(entries[name.lower()]) for name in BINARIES}
    identities = [{"name": name, "priority": i, "sha256": file_digest(entries[name])}
                  for i, name in enumerate(ARCHIVES)]
    if reader_factory is None:
        from tools.d2mpq import D2Archive  # MPQ/fleet imports are absent from portable replay.
        reader_factory = D2Archive
    archives, spellings, limitations, sources = [], {}, [], []
    extra = {normalize_virtual(name): name for name in extra_names}
    try:
        for name in ARCHIVES:
            archive = reader_factory(entries[name])
            archives.append(archive)
            try:
                names = archive.namelist()
                sources.append(name + ":(listfile)")
                if not archive.has_listfile:
                    limitations.append(name + ": no listfile; unknown names cannot be enumerated")
            except (OSError, ValueError) as error:
                names = []
                sources.append(name + ":unreadable-listfile")
                limitations.append(f"{name}: {error}")
            for original in names:
                normalized = normalize_virtual(original)
                if Path(normalized).suffix in RESOURCE_TYPES:
                    spellings.setdefault(normalized, set()).add(original)
        for normalized, original in extra.items():
            spellings.setdefault(normalized, set()).add(original)
        # Sibling listfiles and explicitly supplied names discover patch shadows.
        for name, archive in zip(ARCHIVES, archives):
            try:
                for original in archive.namelist(extra_names=sorted(spellings)):
                    normalized = normalize_virtual(original)
                    if normalized in spellings:
                        spellings[normalized].add(original)
            except (OSError, ValueError) as error:
                limitation = f"{name}: supplementary enumeration: {error}"
                if limitation not in limitations:
                    limitations.append(limitation)
        assets, unresolved, pending, processed = {}, [], set(spellings), set()
        while pending:
            path = min(pending)
            pending.remove(path)
            processed.add(path)
            data, owner = None, None
            for name, archive in zip(ARCHIVES, archives):
                if archive.has(path):
                    data, owner = archive.read(path, required=True), name
                    require(data, isinstance(data, bytes), f"invalid archive payload for {path}")
                    break
            if data is None:
                unresolved.append(path)
                continue
            asset = {"archive": owner, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                     "spellings": sorted(spellings.get(path, {path}))}
            assets[path] = asset
            try:
                dependencies = _table_dependencies(path, data)
                if path.endswith(".ds1"):
                    asset["dimensions"], dependencies = _ds1_metadata(data)
                if dependencies:
                    asset["dependencies"] = dependencies
                    pending.update(set(dependencies) - processed)
            except ValueError as error:
                asset["metadata_error"] = str(error)
                limitations.append(f"{path}: {error}")
        manifest = {"schema": "ds1edit.baseline/1", "build": "vanilla-113c",
            "identification": {"game_file_version": version,
                "method": "VS_FIXEDFILEINFO marker; all participating bytes separately SHA-256 identified"},
            "binaries": binaries, "archives": identities,
            "enumeration": {"sources": sources + (["explicit supplementary paths"] if extra else []),
                "limitations": sorted(set(limitations)), "complete": not limitations,
                "scope": "catalogued editor resource types; listfiles can omit unnamed members"},
            "assets": dict(sorted(assets.items())), "unresolved": sorted(unresolved),
            "counts": dict(sorted(Counter(Path(p).suffix for p in assets).items())),
            "required_ready": not limitations and not unresolved,
            "render": {"overlays": False, "preferences": False, "gamma": 1,
                "palette": "act-specific PL2, no gamma transform", "zoom": "1:4", "frame": 0, "seed": 0}}
        manifest["digest"] = canonical_digest(manifest)
        return validate_baseline(manifest)
    finally:
        for archive in archives:
            archive.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--extra-names", type=Path)
    options = parser.parse_args(argv)
    try:
        extra = options.extra_names.read_text(encoding="utf-8").splitlines() if options.extra_names else []
        manifest = build_baseline(options.game_dir, [n for n in extra if n.strip()])
        options.out.parent.mkdir(parents=True, exist_ok=True)
        options.out.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print(json.dumps({k: manifest[k] for k in ("digest", "counts", "required_ready", "unresolved")}))
        return 0 if manifest["required_ready"] else 1
    except (OSError, ValueError, ImportError) as error:
        print(f"Baseline unavailable: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""
enrich.py -- Add metadata to exported grid JSON files.

Reads LvlPrest.txt, LvlTypes.txt, and Levels.txt to build a lookup table
that maps DS1 filenames to rich metadata (type, exits, act, area_type,
indoor/outdoor, tileset info, etc.).

For DS1 files not found in LvlPrest.txt, metadata is inferred from the
filename and folder structure.

Usage:
    python enrich.py <excel_dir> <export_dir>

    excel_dir   = path to assets/excel/ containing the .txt files
    export_dir  = path to export/ directory containing grids/*.json
"""

import sys
import os
import json
import re
from pathlib import Path


def safe_int(val, default=0):
    """Parse an int from a string, returning default if it fails."""
    try:
        return int(val or default)
    except (ValueError, TypeError):
        return default


# ---------------------------------------------------------------------------
#  Tab-separated txt file parser
# ---------------------------------------------------------------------------

def read_txt(path):
    """Read a tab-separated D2 Excel .txt file. Returns list of dicts."""
    with open(path, "r", encoding="latin-1") as f:
        lines = f.readlines()
    if not lines:
        return []
    headers = lines[0].rstrip("\r\n").split("\t")
    rows = []
    for line in lines[1:]:
        vals = line.rstrip("\r\n").split("\t")
        row = {}
        for i, h in enumerate(headers):
            row[h] = vals[i] if i < len(vals) else ""
        rows.append(row)
    return rows


# ---------------------------------------------------------------------------
#  LvlTypes: Id -> {name, act, dt1_files[0..31]}
# ---------------------------------------------------------------------------

def build_lvltypes_map(excel_dir):
    rows = read_txt(os.path.join(excel_dir, "LvlTypes.txt"))
    lt_map = {}
    for row in rows:
        try:
            lt_id = int(row.get("Id", "0"))
        except ValueError:
            continue
        if lt_id == 0:
            continue
        dt1_files = []
        for i in range(1, 33):
            key = f"File {i}"
            val = row.get(key, "0").strip()
            if val and val != "0":
                dt1_files.append(val.replace("\\", "/"))
            else:
                dt1_files.append(None)
        lt_map[lt_id] = {
            "name": row.get("Name", ""),
            "act": int(row.get("Act", "0") or "0"),
            "dt1_files": dt1_files,
        }
    return lt_map


# ---------------------------------------------------------------------------
#  Levels: Id -> {name, act, level_type, is_inside}
# ---------------------------------------------------------------------------

def build_levels_map(excel_dir):
    rows = read_txt(os.path.join(excel_dir, "Levels.txt"))
    lv_map = {}
    for row in rows:
        try:
            lv_id = int(row.get("Id", "0"))
        except ValueError:
            continue
        if lv_id == 0:
            continue
        lv_map[lv_id] = {
            "name": row.get("Name", ""),
            "act": int(row.get("Act", "0") or "0"),
            "level_type": int(row.get("LevelType", "0") or "0"),
            "is_inside": int(row.get("IsInside", "0") or "0"),
        }
    return lv_map


# ---------------------------------------------------------------------------
#  LvlPrest: DS1 filename -> metadata
# ---------------------------------------------------------------------------

def normalise_ds1_name(name):
    """Normalise a DS1 path for matching: lowercase, forward slashes, no leading slash."""
    name = name.replace("\\", "/").lower().strip()
    if name.startswith("/"):
        name = name[1:]
    return name


def parse_exits_from_name(prest_name):
    """
    Parse exit directions from a LvlPrest Name field.
    Examples:
        "Act 1 - Cave NSEW"        -> ["N","S","E","W"]
        "Act 1 - Barracks Theme W" -> ["W"]
        "Act 1 - Town 1"           -> []
    """
    # Strip the prefix "Act N - AreaName "
    # The exit directions appear as a block of N/S/E/W at the end,
    # possibly preceded by "Theme "
    m = re.search(r'\b(Theme\s+)?([NSEW]{1,4})(\s+\d+)?$', prest_name)
    if m:
        return sorted(list(m.group(2)))
    return []


def parse_exits_from_filename(filename):
    """
    Infer exit directions from a DS1 filename.
    Examples:
        "barE.ds1"           -> ["E"]
        "CaveNSEW2.ds1"      -> ["E","N","S","W"]
        "caveE-000.ds1"      -> ["E"]
        "sanctNSEW1-002.ds1" -> ["E","N","S","W"]
        "townE1.ds1"         -> ["E"]
        "Bord1.ds1"          -> []
    """
    base = os.path.splitext(os.path.basename(filename))[0]

    # Strip backup suffix like -000, -001, -002
    base = re.sub(r'-\d{3}$', '', base)

    # Try to find a block of N/S/E/W letters possibly followed by digits or
    # variant suffixes like "theme1", "warp", "forge", "crow", "con", "spec",
    # "down1", "next1", "pre1", "rakanishu", "dreh", "trans"
    # Pattern: prefix (lowercase+), exits (uppercase NSEW), suffix (anything)
    m = re.search(
        r'[a-z]([NSEW]{1,4})'
        r'(?:\d*)'
        r'(?:[Tt]heme\d*|[Ww]arp|[Ff]orge|[Cc]row|[Cc]on|[Ss]pec|'
        r'[Dd]own\d*|[Nn]ext\d*|[Pp]re\d*|[Rr]akanishu|[Dd]reh|'
        r'[Tt]rans\d*|[Ee]xit\d*|[Ee]nt\d*|[Bb]oss)?$',
        base
    )
    if m:
        return sorted(list(m.group(1)))
    return []


def infer_area_type(folder_path, prest_name=""):
    """Infer area type from folder name or LvlPrest name."""
    combined = (folder_path + " " + prest_name).lower()
    if "town" in combined or "dock" in combined:
        return "town"
    if "outdoor" in combined or "wild" in combined:
        return "outdoor"
    if "siege" in combined:
        return "outdoor"
    if "jungle" in combined or "spider" in combined:
        return "outdoor"
    if "kurast" in combined or "travincal" in combined:
        return "outdoor"
    if "cave" in combined or "den" in combined or "icecave" in combined:
        return "cave"
    if "crypt" in combined or "catacomb" in combined or "tomb" in combined:
        return "dungeon"
    if "barracks" in combined or "court" in combined or "monastr" in combined or "jail" in combined:
        return "dungeon"
    if "cathedrl" in combined or "cathedral" in combined:
        return "dungeon"
    if "sewer" in combined or "maggot" in combined:
        return "dungeon"
    if "lava" in combined or "mesa" in combined or "diab" in combined or "fort" in combined:
        return "dungeon"
    if "palace" in combined or "arcane" in combined or "temple" in combined:
        return "dungeon"
    if "baal" in combined or "ruin" in combined:
        return "dungeon"
    if "bigcliff" in combined or "cliff" in combined:
        return "outdoor"
    if "graveyard" in combined or "tristram" in combined:
        return "outdoor"
    if "guild" in combined or "cottage" in combined or "house" in combined:
        return "town"
    if "map" in combined.split("/"):
        return "dungeon"
    if "barricade" in combined or "fence" in combined or "fallen" in combined:
        return "outdoor"
    if "clearing" in combined or "bridge" in combined or "river" in combined:
        return "outdoor"
    if "desert" in combined or "stone" in combined:
        return "outdoor"
    if "ice" in combined or "lair" in combined:
        return "cave"
    if "mephisto" in combined or "corrupt" in combined:
        return "dungeon"
    if "burbs" in combined or "metro" in combined or "slums" in combined:
        return "outdoor"
    if "dungeon" in combined or "basement" in combined or "pit" in combined:
        return "dungeon"
    if "demon" in combined or "blood" in combined:
        return "dungeon"
    return "unknown"


def resolve_dt1_files(dt1_mask, lvltype_entry):
    """Given a Dt1Mask bitmask and a LvlTypes entry, return the active DT1 files."""
    if not lvltype_entry or not dt1_mask:
        return []
    active = []
    for i in range(32):
        if (dt1_mask >> i) & 1:
            f = lvltype_entry["dt1_files"][i]
            if f:
                active.append(f)
    return active


def build_lvlprest_map(excel_dir, lvltypes_map, levels_map):
    """
    Build a map from normalised DS1 filename -> metadata dict.
    One LvlPrest row can reference up to 6 DS1 files.
    """
    rows = read_txt(os.path.join(excel_dir, "LvlPrest.txt"))
    prest_map = {}

    for row in rows:
        try:
            def_id = int(row.get("Def", "0"))
        except ValueError:
            continue
        if def_id == 0:
            continue

        prest_name = row.get("Name", "")
        level_id = safe_int(row.get("LevelId", "0"))
        outdoors = safe_int(row.get("Outdoors", "0"))
        size_x = safe_int(row.get("SizeX", "0"))
        size_y = safe_int(row.get("SizeY", "0"))
        dt1_mask = safe_int(row.get("Dt1Mask", "0"))

        # Determine type: piece or complete
        # SizeX/SizeY = 0 means no fixed tile size -> likely complete or special
        is_piece = (size_x > 0 and size_y > 0)

        # Parse exits from the LvlPrest name
        exits = parse_exits_from_name(prest_name)

        # Build metadata
        # Note: tileset_name and dt1_files are derived from the DS1's embedded
        # tilesets (already in the grid JSON) rather than Dt1Mask resolution,
        # since the embedded paths are always present and more complete.
        meta = {
            "type": "piece" if is_piece else "complete",
            "exits": exits,
            "piece_size": [size_x, size_y] if is_piece else None,
            "indoor": (outdoors == 0),
            "area_type": infer_area_type("", prest_name),
            "lvlprest_def": def_id,
            "lvlprest_name": prest_name,
            "metadata_source": "lvlprest",
        }

        # Map each referenced DS1 file to this metadata
        for i in range(1, 7):
            key = f"File{i}"
            val = row.get(key, "0").strip()
            if val and val != "0":
                norm = normalise_ds1_name(val)
                prest_map[norm] = meta

    return prest_map


# ---------------------------------------------------------------------------
#  Filename -> act inference
# ---------------------------------------------------------------------------

def infer_act_from_path(rel_path):
    """Infer act number from the folder path."""
    p = rel_path.lower()
    if "act1/" in p or "act1\\" in p:
        return 1
    if "act2/" in p or "act2\\" in p:
        return 2
    if "act3/" in p or "act3\\" in p:
        return 3
    if "act4/" in p or "act4\\" in p:
        return 4
    if "expansion/" in p or "act5/" in p:
        return 5
    return 0


# ---------------------------------------------------------------------------
#  Main enrichment
# ---------------------------------------------------------------------------

def enrich_grid_json(json_path, prest_map):
    """
    Read a grid JSON, add metadata, write it back.
    Returns (was_enriched, metadata_source).
    """
    with open(json_path, "r") as f:
        data = json.load(f)

    source = data.get("source", "")
    source_norm = normalise_ds1_name(source)

    # Try to match against LvlPrest map
    meta = prest_map.get(source_norm)

    if not meta:
        # Try matching just the filename portion (some DS1s have different path prefixes)
        basename = source_norm.split("/")[-1]
        for key, val in prest_map.items():
            if key.endswith("/" + basename) or key == basename:
                meta = val
                break

    if meta:
        # Found in LvlPrest — use authoritative metadata
        data["type"] = meta["type"]
        data["exits"] = meta["exits"]
        data["piece_size"] = meta["piece_size"]
        data["indoor"] = meta["indoor"]
        data["area_type"] = meta["area_type"]
        data["lvlprest_def"] = meta["lvlprest_def"]
        data["lvlprest_name"] = meta["lvlprest_name"]
        data["metadata_source"] = "lvlprest"
    else:
        # Not found — infer from filename and folder
        exits = parse_exits_from_filename(source)
        is_piece = len(exits) > 0
        folder = os.path.dirname(source)
        data["type"] = "piece" if is_piece else "complete"
        data["exits"] = exits
        data["piece_size"] = None
        data["indoor"] = True  # default conservative assumption
        data["area_type"] = infer_area_type(folder)
        data["lvlprest_def"] = None
        data["lvlprest_name"] = None
        data["metadata_source"] = "inferred"

    # Derive tileset_name from the DS1's embedded tilesets (always present).
    # Extract the common area path, e.g. "ACT1/BARRACKS" from
    # "/D2/DATA/GLOBAL/TILES/ACT1/BARRACKS/floor.tg1"
    if "tileset_name" not in data or not data.get("tileset_name"):
        tilesets = data.get("tilesets", [])
        if tilesets:
            # Take the first tileset path and extract the area portion
            ts = tilesets[0].replace("\\", "/")
            # Strip common D2 prefix
            for prefix in ["/D2/DATA/GLOBAL/TILES/", "/D2/Data/Global/Tiles/",
                           "data/global/tiles/"]:
                if ts.lower().startswith(prefix.lower()):
                    ts = ts[len(prefix):]
                    break
            # Take the directory part (e.g. "ACT1/BARRACKS")
            parts = ts.split("/")
            if len(parts) >= 2:
                data["tileset_name"] = "/".join(parts[:2])
            else:
                data["tileset_name"] = parts[0] if parts else None
        else:
            data["tileset_name"] = None

    # Ensure act is present (may already be in the JSON from C export)
    if "act" not in data or data["act"] == 0:
        data["act"] = infer_act_from_path(source)

    with open(json_path, "w") as f:
        json.dump(data, f, separators=(",", ":"))
        f.write("\n")

    return data["metadata_source"]


def main():
    if len(sys.argv) < 3:
        print("Usage: python enrich.py <excel_dir> <export_dir>")
        print("  excel_dir  = path to assets/excel/")
        print("  export_dir = path to export/ (containing grids/)")
        sys.exit(1)

    excel_dir = sys.argv[1]
    export_dir = sys.argv[2]
    grids_dir = os.path.join(export_dir, "grids")

    if not os.path.isdir(grids_dir):
        print(f"Error: {grids_dir} not found")
        sys.exit(1)

    print("Loading Excel data...")
    lvltypes_map = build_lvltypes_map(excel_dir)
    levels_map = build_levels_map(excel_dir)
    prest_map = build_lvlprest_map(excel_dir, lvltypes_map, levels_map)
    print(f"  LvlTypes: {len(lvltypes_map)} entries")
    print(f"  Levels:   {len(levels_map)} entries")
    print(f"  LvlPrest: {len(prest_map)} DS1 -> metadata mappings")

    # Walk all grid JSONs
    lvlprest_count = 0
    inferred_count = 0
    error_count = 0
    total = 0

    for root, dirs, files in os.walk(grids_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue
            path = os.path.join(root, fname)
            try:
                src = enrich_grid_json(path, prest_map)
                if src == "lvlprest":
                    lvlprest_count += 1
                else:
                    inferred_count += 1
                total += 1
            except Exception as e:
                print(f"  ERROR: {path}: {e}")
                error_count += 1

    print(f"\nEnrichment complete:")
    print(f"  Total:    {total}")
    print(f"  LvlPrest: {lvlprest_count} (authoritative metadata)")
    print(f"  Inferred: {inferred_count} (from filename/folder)")
    print(f"  Errors:   {error_count}")

    # Print breakdown
    if inferred_count > 0:
        print(f"\nInferred files (no LvlPrest match):")
        for root, dirs, files in os.walk(grids_dir):
            for fname in sorted(files):
                if not fname.endswith(".json"):
                    continue
                path = os.path.join(root, fname)
                try:
                    with open(path, "r") as f:
                        d = json.load(f)
                    if d.get("metadata_source") == "inferred":
                        print(f"  {d['source']} -> type={d['type']}, exits={d['exits']}")
                except:
                    pass


if __name__ == "__main__":
    main()

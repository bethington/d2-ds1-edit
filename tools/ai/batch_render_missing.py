#!/usr/bin/env python3
"""
batch_render_missing.py -- Render DS1 files that --file mode couldn't handle.

Uses -force_dt1 with the DS1's embedded tileset paths to load without Excel data.

Usage:
    python batch_render_missing.py <bin_dir> <export_dir> [--limit N]
"""

import sys
import os
import json
import subprocess
import re
import argparse
from pathlib import Path

try:
    from PIL import Image
    HAS_PIL = True
except ImportError:
    HAS_PIL = False


def crop_transparent(png_path):
    """Crop transparent padding from a PNG using its native alpha channel."""
    if not HAS_PIL:
        return
    try:
        img = Image.open(png_path)
        if img.mode != "RGBA":
            return
        bbox = img.getbbox()
        if bbox:
            margin = 8
            w, h = img.size
            left = max(0, bbox[0] - margin)
            top = max(0, bbox[1] - margin)
            right = min(w, bbox[2] + margin)
            bottom = min(h, bbox[3] + margin)
            cropped = img.crop((left, top, right, bottom))
            cropped.save(png_path)
    except Exception:
        pass


def tileset_to_local_path(tileset, tiles_dir):
    """
    Convert an embedded tileset path to a local file path.
    Input examples:
        '/d2/data/global/tiles/act1/caves/caves.tg1'
        'C:/D2/DATA/GLOBAL/TILES/ACT1/COURT/floor.tg1'
        '/D2/DATA/GLOBAL/TILES/Act2/Town/ground.tg1'
    Output: 'assets/tiles/act1/caves/caves.dt1' (or .tg1 if .dt1 doesn't exist)
    """
    # Skip non-tileset entries (workspace metadata)
    if "DS1EDIT_WRKSPC" in tileset or tileset == "0" or not tileset.strip():
        return None

    # Normalise: strip everything up to and including "tiles/"
    ts = tileset.replace("\\", "/")
    m = re.search(r'[Tt][Ii][Ll][Ee][Ss]/(.*)', ts)
    if m:
        rel = m.group(1)
    else:
        return None

    # Try both .dt1 and original extension
    base, ext = os.path.splitext(rel)
    candidates = [
        os.path.join(tiles_dir, rel),                          # original
        os.path.join(tiles_dir, base + ".dt1"),                # swap to .dt1
        os.path.join(tiles_dir, base + ".tg1"),                # swap to .tg1
    ]

    for c in candidates:
        if os.path.isfile(c):
            return c

    # Case-insensitive search
    parts = rel.replace("\\", "/").split("/")
    cur = tiles_dir
    for part in parts[:-1]:
        found = None
        if os.path.isdir(cur):
            for entry in os.listdir(cur):
                if entry.lower() == part.lower():
                    found = os.path.join(cur, entry)
                    break
        if found:
            cur = found
        else:
            return None

    # Match filename case-insensitively, trying both extensions
    filename = parts[-1]
    fname_base, fname_ext = os.path.splitext(filename)
    if os.path.isdir(cur):
        for entry in os.listdir(cur):
            entry_base, entry_ext = os.path.splitext(entry)
            if entry_base.lower() == fname_base.lower() and entry_ext.lower() in (".dt1", ".tg1"):
                return os.path.join(cur, entry)

    return None


def infer_act_from_source(source):
    """Infer act number from source path for palette selection."""
    s = source.lower()
    if "act1/" in s or "act1\\" in s:
        return 1
    if "act2/" in s or "act2\\" in s:
        return 2
    if "act3/" in s or "act3\\" in s:
        return 3
    if "act4/" in s or "act4\\" in s:
        return 4
    if "expansion/" in s or "act5/" in s:
        return 5
    if "guild/" in s:
        return 1
    if "arena/" in s:
        return 2
    return 1


def main():
    parser = argparse.ArgumentParser(description="Render missing DS1 maps using -force_dt1.")
    parser.add_argument("bin_dir", help="Path to bin/ directory with ds1edit.exe")
    parser.add_argument("export_dir", help="Path to export/ directory")
    parser.add_argument("--limit", type=int, default=0, help="Render at most N images (0=all)")
    args = parser.parse_args()

    ds1edit = os.path.join(args.bin_dir, "ds1edit.exe")
    grids_dir = os.path.join(args.export_dir, "grids")
    renders_dir = os.path.join(args.export_dir, "renders")
    tiles_dir = os.path.join(args.bin_dir, "assets", "tiles")

    if not os.path.isfile(ds1edit):
        print(f"Error: {ds1edit} not found")
        sys.exit(1)

    # Find all missing renders
    tasks = []
    for root, dirs, files in os.walk(grids_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue
            rel = os.path.relpath(os.path.join(root, fname), grids_dir)
            render_rel = rel.replace(".json", ".png")
            if os.path.exists(os.path.join(renders_dir, render_rel)):
                continue  # already rendered

            json_path = os.path.join(root, fname)
            with open(json_path) as f:
                data = json.load(f)

            source = data.get("source", "")
            tilesets = data.get("tilesets", [])
            tasks.append((source, tilesets, render_rel))

    print(f"Missing renders: {len(tasks)}")
    print()

    ok_count = 0
    err_count = 0
    no_dt1_count = 0

    for i, (source, tilesets, render_rel) in enumerate(tasks):
        if args.limit and ok_count >= args.limit:
            break

        # Find the DS1 file
        ds1_path = os.path.join(tiles_dir, source.replace("/", os.sep))
        if not os.path.isfile(ds1_path):
            # Case-insensitive search
            parent = os.path.dirname(ds1_path)
            basename = os.path.basename(ds1_path)
            if os.path.isdir(parent):
                found = None
                for f in os.listdir(parent):
                    if f.lower() == basename.lower():
                        found = os.path.join(parent, f)
                        break
                if found:
                    ds1_path = found
                else:
                    err_count += 1
                    continue
            else:
                err_count += 1
                continue

        # Resolve DT1 files from embedded tilesets
        dt1_files = []
        for ts in tilesets:
            if not ts or ts == "0":
                continue
            local = tileset_to_local_path(ts, tiles_dir)
            if local:
                dt1_files.append(local)

        if not dt1_files:
            no_dt1_count += 1
            continue

        render_path = os.path.join(renders_dir, render_rel)
        os.makedirs(os.path.dirname(render_path), exist_ok=True)

        act = infer_act_from_source(source)

        print(f"  [{i+1}/{len(tasks)}] {source} ({len(dt1_files)} dt1s) ... ", end="", flush=True)

        try:
            cmd = [
                ds1edit,
                ds1_path, "1", "1",
                "-force_dt1",
            ] + dt1_files + [
                "-force_pal", str(act),
                "-no_check_act",
                "--headless", render_path,
            ]

            result = subprocess.run(
                cmd,
                cwd=args.bin_dir,
                capture_output=True,
                text=True,
                timeout=30,
            )

            if os.path.exists(render_path) and os.path.getsize(render_path) > 0:
                crop_transparent(render_path)
                print("OK")
                ok_count += 1
            else:
                print("FAIL")
                err_count += 1
        except subprocess.TimeoutExpired:
            print("TIMEOUT")
            err_count += 1
        except Exception as e:
            print(f"ERROR: {e}")
            err_count += 1

    print()
    print(f"Complete: {ok_count} rendered, {err_count} errors, {no_dt1_count} no DT1s found")


if __name__ == "__main__":
    main()

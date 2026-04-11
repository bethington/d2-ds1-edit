#!/usr/bin/env python3
"""
batch_render.py -- Render all DS1 files to PNG screenshots.

Walks the export/grids/ directory to find all exported DS1 sources,
renders each via ds1edit --file --headless, and crops transparent padding.

Usage:
    python batch_render.py <bin_dir> <export_dir> [--limit N]

    bin_dir    = path to bin/ (where ds1edit.exe lives)
    export_dir = path to export/ (containing grids/ and where renders/ will go)
"""

import sys
import os
import json
import subprocess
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


def main():
    parser = argparse.ArgumentParser(description="Batch render DS1 maps to PNG.")
    parser.add_argument("bin_dir", help="Path to bin/ directory with ds1edit.exe")
    parser.add_argument("export_dir", help="Path to export/ directory")
    parser.add_argument("--limit", type=int, default=0, help="Render at most N images (0=all)")
    parser.add_argument("--skip-existing", action="store_true", help="Skip already-rendered PNGs")
    args = parser.parse_args()

    ds1edit = os.path.join(args.bin_dir, "ds1edit.exe")
    grids_dir = os.path.join(args.export_dir, "grids")
    renders_dir = os.path.join(args.export_dir, "renders")

    if not os.path.isfile(ds1edit):
        print(f"Error: {ds1edit} not found")
        sys.exit(1)
    if not os.path.isdir(grids_dir):
        print(f"Error: {grids_dir} not found")
        sys.exit(1)

    # Collect all grid JSONs and extract their DS1 source paths
    render_tasks = []
    for root, dirs, files in os.walk(grids_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue
            json_path = os.path.join(root, fname)
            try:
                with open(json_path, "r") as f:
                    data = json.load(f)
                source = data.get("source", "")
                if not source:
                    continue
                # source is like "ACT1/BARRACKS/barE.ds1"
                # The DS1 file is in bin/assets/tiles/<source>
                ds1_path = os.path.join(args.bin_dir, "assets", "tiles", source.replace("/", os.sep))
                # Output render path mirrors the source structure
                render_rel = source.replace(".ds1", ".png").replace("/", os.sep)
                render_path = os.path.join(renders_dir, render_rel)
                render_tasks.append((source, ds1_path, render_path))
            except Exception:
                continue

    print(f"Found {len(render_tasks)} maps to render")
    print(f"Output: {renders_dir}")
    if not HAS_PIL:
        print("Warning: Pillow not installed, skipping crop step")
    print()

    ok_count = 0
    err_count = 0
    skip_count = 0

    for i, (source, ds1_path, render_path) in enumerate(render_tasks):
        if args.limit and ok_count >= args.limit:
            break

        if args.skip_existing and os.path.exists(render_path):
            skip_count += 1
            continue

        # Check DS1 file exists
        if not os.path.isfile(ds1_path):
            # Try case-insensitive match
            parent = os.path.dirname(ds1_path)
            basename = os.path.basename(ds1_path)
            if os.path.isdir(parent):
                actual = None
                for f in os.listdir(parent):
                    if f.lower() == basename.lower():
                        actual = os.path.join(parent, f)
                        break
                if actual:
                    ds1_path = actual
                else:
                    err_count += 1
                    continue
            else:
                err_count += 1
                continue

        # Ensure output directory exists
        os.makedirs(os.path.dirname(render_path), exist_ok=True)

        print(f"  [{ok_count + err_count + skip_count + 1}/{len(render_tasks)}] {source} ... ", end="", flush=True)

        try:
            result = subprocess.run(
                [ds1edit, "--file", source, "--headless", render_path],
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
                # Check if it rendered but with different message
                if "headless" in result.stdout:
                    crop_transparent(render_path)
                    print("OK")
                    ok_count += 1
                else:
                    print(f"FAIL (no output)")
                    err_count += 1
        except subprocess.TimeoutExpired:
            print("TIMEOUT")
            err_count += 1
        except Exception as e:
            print(f"ERROR: {e}")
            err_count += 1

    print()
    print(f"Complete: {ok_count} rendered, {err_count} errors, {skip_count} skipped")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
slicer.py -- Cut grid JSONs into fixed-size training chunks.

Reads enriched grid JSONs, applies a sliding window to produce 8x8 (or custom)
tile chunks, and saves them as a compressed NumPy archive alongside a metadata
JSON file for the PyTorch Dataset.

Each chunk is a 2D array of tile IDs (main_index, sub_index pairs) plus
the caption and metadata from its source map.

Usage:
    python slicer.py <grids_dir> <output_dir> [--size 8] [--stride 4] [--min-unique 2]

Output:
    <output_dir>/chunks.npz       -- NumPy archive with all chunks
    <output_dir>/chunk_meta.json  -- Metadata per chunk (source, position, caption, etc.)
"""

import sys
import os
import json
import argparse
import numpy as np
from pathlib import Path


def load_caption(captions_dir, grid_rel):
    """Try to load a matching caption JSON for a grid file."""
    caption_path = os.path.join(captions_dir, grid_rel)
    if os.path.exists(caption_path):
        try:
            with open(caption_path) as f:
                return json.load(f)
        except Exception:
            pass
    return None


def extract_chunks(grid_data, chunk_size, stride, min_unique_tiles):
    """
    Extract overlapping chunks from a grid.

    Returns list of (chunk_array, x_offset, y_offset) tuples.
    chunk_array shape: (chunk_size, chunk_size, 2) -- [main_index, sub_index]
    """
    width = grid_data["width"]
    height = grid_data["height"]

    if width < chunk_size or height < chunk_size:
        return []

    # Build the tile array from grid data (layer 0 only for now)
    grid = grid_data["grids"][0]["data"]
    tile_array = np.zeros((height, width, 2), dtype=np.int16)
    for y in range(height):
        for x in range(width):
            tile_array[y, x, 0] = grid[y][x][0]  # main_index
            tile_array[y, x, 1] = grid[y][x][1]  # sub_index

    chunks = []
    for y in range(0, height - chunk_size + 1, stride):
        for x in range(0, width - chunk_size + 1, stride):
            chunk = tile_array[y:y + chunk_size, x:x + chunk_size]

            # Filter: skip chunks with too little diversity
            pairs = [
                (int(chunk[cy, cx, 0]), int(chunk[cy, cx, 1]))
                for cy in range(chunk_size)
                for cx in range(chunk_size)
            ]
            unique_pairs = len(set(pairs))
            if unique_pairs < min_unique_tiles:
                continue

            # Additional filter: skip chunks where dominant tile > 90%
            from collections import Counter
            pair_counts = Counter(pairs)
            most_common_count = pair_counts.most_common(1)[0][1]
            total_tiles = chunk_size * chunk_size
            if most_common_count > total_tiles * 0.90 and unique_pairs < 4:
                continue

            chunks.append((chunk, x, y))

    return chunks


def build_tile_vocabulary(grids_dir):
    """
    Scan all grids to build a mapping from (main_index, sub_index) -> integer ID.
    This gives the model a compact vocabulary of tile types.
    """
    tile_set = set()
    for root, dirs, files in os.walk(grids_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue
            try:
                with open(os.path.join(root, fname)) as f:
                    d = json.load(f)
                for grid in d["grids"]:
                    for row in grid["data"]:
                        for pair in row:
                            tile_set.add((pair[0], pair[1]))
            except Exception:
                continue

    # Sort for deterministic ordering, reserve 0 for padding/empty
    sorted_tiles = sorted(tile_set)
    vocab = {tile: idx + 1 for idx, tile in enumerate(sorted_tiles)}
    vocab_reverse = {idx + 1: tile for idx, tile in enumerate(sorted_tiles)}
    vocab[(0, 0)] = vocab.get((0, 0), 0)  # ensure (0,0) is in vocab

    return vocab, vocab_reverse


def main():
    parser = argparse.ArgumentParser(
        description="Slice grid JSONs into training chunks."
    )
    parser.add_argument("grids_dir", help="Directory containing enriched grid JSONs")
    parser.add_argument("output_dir", help="Output directory for chunks")
    parser.add_argument(
        "--captions-dir",
        default=None,
        help="Directory containing caption JSONs (optional)",
    )
    parser.add_argument(
        "--size", type=int, default=8, help="Chunk size (default: 8)"
    )
    parser.add_argument(
        "--stride", type=int, default=4, help="Sliding window stride (default: 4)"
    )
    parser.add_argument(
        "--min-unique",
        type=int,
        default=2,
        help="Minimum unique tile types per chunk (default: 2, filters blank chunks)",
    )
    parser.add_argument(
        "--build-vocab",
        action="store_true",
        help="Build tile vocabulary mapping and save it",
    )
    args = parser.parse_args()

    os.makedirs(args.output_dir, exist_ok=True)

    # Build vocabulary
    print("Building tile vocabulary...")
    vocab, vocab_reverse = build_tile_vocabulary(args.grids_dir)
    print(f"  Vocabulary size: {len(vocab)} unique tile types")

    # Save vocabulary
    vocab_path = os.path.join(args.output_dir, "tile_vocab.json")
    vocab_list = [{"id": idx, "main_index": tile[0], "sub_index": tile[1]}
                  for tile, idx in sorted(vocab.items(), key=lambda x: x[1])]
    with open(vocab_path, "w") as f:
        json.dump({"size": len(vocab), "tiles": vocab_list}, f, indent=2)
        f.write("\n")
    print(f"  Saved to {vocab_path}")

    # Process all grids
    print(f"\nSlicing grids (size={args.size}, stride={args.stride}, min_unique={args.min_unique})...")

    all_chunks = []      # numpy arrays
    all_chunk_ids = []    # vocab-encoded chunks
    all_meta = []         # metadata per chunk

    grid_count = 0
    skip_count = 0

    for root, dirs, files in os.walk(args.grids_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue

            grid_path = os.path.join(root, fname)
            rel = os.path.relpath(grid_path, args.grids_dir)

            try:
                with open(grid_path) as f:
                    grid_data = json.load(f)
            except Exception:
                skip_count += 1
                continue

            if not grid_data.get("grids"):
                skip_count += 1
                continue

            grid_count += 1

            # Extract chunks
            chunks = extract_chunks(
                grid_data, args.size, args.stride, args.min_unique
            )

            # Load caption if available
            caption_data = None
            if args.captions_dir:
                caption_data = load_caption(args.captions_dir, rel)

            caption_text = ""
            if caption_data:
                caption_text = caption_data.get("caption", "")

            # Store each chunk
            for chunk_array, cx, cy in chunks:
                all_chunks.append(chunk_array)

                # Encode to vocab IDs
                chunk_ids = np.zeros(
                    (args.size, args.size), dtype=np.int16
                )
                for y in range(args.size):
                    for x in range(args.size):
                        key = (int(chunk_array[y, x, 0]), int(chunk_array[y, x, 1]))
                        chunk_ids[y, x] = vocab.get(key, 0)
                all_chunk_ids.append(chunk_ids)

                meta = {
                    "source": grid_data.get("source", ""),
                    "chunk_x": cx,
                    "chunk_y": cy,
                    "act": grid_data.get("act", 0),
                    "type": grid_data.get("type", "unknown"),
                    "exits": grid_data.get("exits", []),
                    "area_type": grid_data.get("area_type", "unknown"),
                    "caption": caption_text,
                }
                all_meta.append(meta)

    print(f"  Grids processed: {grid_count}")
    print(f"  Grids skipped: {skip_count}")
    print(f"  Total chunks: {len(all_chunks)}")

    if not all_chunks:
        print("No chunks produced!")
        sys.exit(1)

    # Save as numpy archive
    chunks_raw = np.stack(all_chunks)     # (N, size, size, 2) - raw tile IDs
    chunks_enc = np.stack(all_chunk_ids)  # (N, size, size) - vocab-encoded

    npz_path = os.path.join(args.output_dir, "chunks.npz")
    np.savez_compressed(
        npz_path,
        chunks_raw=chunks_raw,
        chunks_encoded=chunks_enc,
    )
    print(f"\n  Saved {npz_path} ({os.path.getsize(npz_path) / 1024 / 1024:.1f} MB)")

    # Save metadata
    meta_path = os.path.join(args.output_dir, "chunk_meta.json")
    with open(meta_path, "w") as f:
        json.dump({"count": len(all_meta), "chunk_size": args.size, "chunks": all_meta}, f)
        f.write("\n")
    print(f"  Saved {meta_path} ({os.path.getsize(meta_path) / 1024 / 1024:.1f} MB)")

    # Print summary stats
    print(f"\n=== Summary ===")
    print(f"  Chunk size:    {args.size}x{args.size}")
    print(f"  Stride:        {args.stride}")
    print(f"  Total chunks:  {len(all_chunks):,}")
    print(f"  Vocab size:    {len(vocab)}")
    print(f"  With captions: {sum(1 for m in all_meta if m['caption']):,}")
    print(f"  Raw shape:     {chunks_raw.shape}")
    print(f"  Encoded shape: {chunks_enc.shape}")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
dataset.py -- PyTorch Dataset for D2 tile map training.

Loads chunks.npz and chunk_meta.json produced by slicer.py.
Each sample is a (tile_grid, caption_text) pair ready for model training.

Usage:
    from dataset import D2TileDataset
    dataset = D2TileDataset("export/training")
    grid, caption = dataset[0]

Or as a standalone test:
    python dataset.py <training_dir>
"""

import os
import json
import numpy as np

try:
    import torch
    from torch.utils.data import Dataset, DataLoader
    HAS_TORCH = True
except ImportError:
    HAS_TORCH = False
    # Provide a stub so the module can be imported without torch
    class Dataset:
        pass


class D2TileDataset(Dataset):
    """
    PyTorch Dataset for Diablo 2 tile map chunks.

    Each sample returns:
        grid:    LongTensor of shape (chunk_size, chunk_size) -- vocab-encoded tile IDs
        caption: str -- the text caption for this chunk's source map
        meta:    dict -- metadata (source, act, type, exits, area_type, chunk position)

    Args:
        training_dir: path to directory containing chunks.npz and chunk_meta.json
        caption_mode: "caption" | "layout" | "full" | "none"
            - "caption": use the short caption field (default)
            - "layout": use the layout description
            - "full": concatenate layout + theme + purpose + caption
            - "none": return empty string (for unconditional training)
        filter_act: int or None -- only include chunks from this act
        filter_type: str or None -- only include "piece" or "complete" chunks
        require_caption: bool -- if True, skip chunks without captions
    """

    def __init__(
        self,
        training_dir,
        caption_mode="caption",
        filter_act=None,
        filter_type=None,
        require_caption=False,
    ):
        self.training_dir = training_dir
        self.caption_mode = caption_mode

        # Load chunks
        npz_path = os.path.join(training_dir, "chunks.npz")
        data = np.load(npz_path)
        self.chunks_encoded = data["chunks_encoded"]  # (N, size, size)
        self.chunks_raw = data["chunks_raw"]           # (N, size, size, 2)

        # Load metadata
        meta_path = os.path.join(training_dir, "chunk_meta.json")
        with open(meta_path) as f:
            meta_data = json.load(f)
        self.chunk_size = meta_data["chunk_size"]
        all_meta = meta_data["chunks"]

        # Load vocabulary
        vocab_path = os.path.join(training_dir, "tile_vocab.json")
        with open(vocab_path) as f:
            vocab_data = json.load(f)
        self.vocab_size = vocab_data["size"]
        self.vocab = {
            (t["main_index"], t["sub_index"]): t["id"]
            for t in vocab_data["tiles"]
        }

        # Build index with filtering
        self.indices = []
        for i, meta in enumerate(all_meta):
            if filter_act is not None and meta.get("act") != filter_act:
                continue
            if filter_type is not None and meta.get("type") != filter_type:
                continue
            if require_caption and not meta.get("caption"):
                continue
            self.indices.append(i)

        self.meta = all_meta

    def __len__(self):
        return len(self.indices)

    def __getitem__(self, idx):
        real_idx = self.indices[idx]

        # Get encoded grid
        grid = self.chunks_encoded[real_idx]  # (size, size) int16

        if HAS_TORCH:
            grid = torch.from_numpy(grid.astype(np.int64))

        # Get caption
        meta = self.meta[real_idx]
        if self.caption_mode == "none":
            caption = ""
        elif self.caption_mode == "caption":
            caption = meta.get("caption", "")
        elif self.caption_mode == "layout":
            caption = meta.get("layout", "")
        elif self.caption_mode == "full":
            parts = []
            for key in ["layout", "theme", "purpose", "caption"]:
                val = meta.get(key, "")
                if val:
                    parts.append(val)
            caption = " ".join(parts)
        else:
            caption = meta.get("caption", "")

        return grid, caption, meta

    def get_raw_chunk(self, idx):
        """Return the raw (main_index, sub_index) pairs for a chunk."""
        real_idx = self.indices[idx]
        return self.chunks_raw[real_idx]  # (size, size, 2)

    def decode_grid(self, encoded_grid):
        """Convert a vocab-encoded grid back to (main_index, sub_index) pairs."""
        # Build reverse vocab
        reverse = {}
        for (mi, si), vid in self.vocab.items():
            reverse[vid] = (mi, si)

        if HAS_TORCH and isinstance(encoded_grid, torch.Tensor):
            encoded_grid = encoded_grid.numpy()

        h, w = encoded_grid.shape
        result = np.zeros((h, w, 2), dtype=np.int16)
        for y in range(h):
            for x in range(w):
                vid = int(encoded_grid[y, x])
                mi, si = reverse.get(vid, (0, 0))
                result[y, x, 0] = mi
                result[y, x, 1] = si
        return result


def collate_fn(batch):
    """Custom collate function that handles string captions."""
    grids, captions, metas = zip(*batch)
    if HAS_TORCH:
        grids = torch.stack(grids)
    return grids, list(captions), list(metas)


# ---------------------------------------------------------------------------
#  Standalone test
# ---------------------------------------------------------------------------

def main():
    import sys

    if len(sys.argv) < 2:
        print("Usage: python dataset.py <training_dir>")
        sys.exit(1)

    training_dir = sys.argv[1]

    print(f"Loading dataset from {training_dir}...")
    ds = D2TileDataset(training_dir)

    print(f"  Total samples:  {len(ds)}")
    print(f"  Chunk size:     {ds.chunk_size}x{ds.chunk_size}")
    print(f"  Vocab size:     {ds.vocab_size}")
    print()

    # Show a few samples
    for i in range(min(5, len(ds))):
        grid, caption, meta = ds[i]
        if HAS_TORCH:
            grid_np = grid.numpy()
        else:
            grid_np = grid

        unique = len(set(int(grid_np[y, x]) for y in range(ds.chunk_size) for x in range(ds.chunk_size)))
        print(f"  Sample {i}:")
        print(f"    Source:  {meta['source']}")
        print(f"    Pos:     ({meta['chunk_x']}, {meta['chunk_y']})")
        print(f"    Act:     {meta['act']}")
        print(f"    Type:    {meta['type']}")
        print(f"    Unique:  {unique} tile types")
        print(f"    Caption: {caption[:100]}{'...' if len(caption) > 100 else ''}")
        print()

    # Test filtering
    print("--- Filter tests ---")
    ds_act1 = D2TileDataset(training_dir, filter_act=1)
    print(f"  Act 1 only: {len(ds_act1)} chunks")

    ds_pieces = D2TileDataset(training_dir, filter_type="piece")
    print(f"  Pieces only: {len(ds_pieces)} chunks")

    ds_captioned = D2TileDataset(training_dir, require_caption=True)
    print(f"  With captions: {len(ds_captioned)} chunks")

    # Test DataLoader if torch available
    if HAS_TORCH:
        print("\n--- DataLoader test ---")
        loader = DataLoader(ds, batch_size=32, shuffle=True, collate_fn=collate_fn)
        batch_grids, batch_captions, batch_metas = next(iter(loader))
        print(f"  Batch grids shape: {batch_grids.shape}")
        print(f"  Batch grids dtype: {batch_grids.dtype}")
        print(f"  Batch captions: {len(batch_captions)} strings")
        print(f"  First caption: {batch_captions[0][:80]}...")
    else:
        print("\n  (PyTorch not installed -- skipping DataLoader test)")
        print("  Install with: pip install torch")


if __name__ == "__main__":
    main()

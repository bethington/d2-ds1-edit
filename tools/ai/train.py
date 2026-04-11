#!/usr/bin/env python3
"""
train.py -- Train the masked diffusion model on D2 tile chunks.

Usage:
    python train.py <training_dir> [--epochs 100] [--batch-size 128] [--lr 1e-4]

    training_dir = path to directory with chunks.npz, chunk_meta.json, tile_vocab.json
"""

import sys
import os
import time
import argparse
import json

import torch
import torch.nn as nn
from torch.utils.data import DataLoader, random_split

from dataset import D2TileDataset, collate_fn
from model import create_model, compute_class_weights


def train_epoch(model, diffusion, loader, optimizer, device, epoch):
    """Train for one epoch. Returns average loss and accuracy."""
    model.train()
    total_loss = 0
    total_acc = 0
    num_batches = 0

    for batch_idx, (grids, captions, metas) in enumerate(loader):
        grids = grids.to(device)

        optimizer.zero_grad()
        loss, acc = diffusion.training_step(grids)
        loss.backward()

        # Gradient clipping
        torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)

        optimizer.step()

        total_loss += loss.item()
        total_acc += acc
        num_batches += 1

        if batch_idx % 100 == 0 and batch_idx > 0:
            avg_loss = total_loss / num_batches
            avg_acc = total_acc / num_batches
            print(f"    batch {batch_idx}/{len(loader)}: loss={avg_loss:.4f}, acc={avg_acc:.3f}")

    return total_loss / num_batches, total_acc / num_batches


@torch.no_grad()
def validate(model, diffusion, loader, device):
    """Validate. Returns average loss and accuracy."""
    model.eval()
    total_loss = 0
    total_acc = 0
    num_batches = 0

    for grids, captions, metas in loader:
        grids = grids.to(device)
        loss, acc = diffusion.training_step(grids, mask_ratio=0.5)  # fixed ratio for consistent val
        total_loss += loss.item()
        total_acc += acc
        num_batches += 1

    return total_loss / max(num_batches, 1), total_acc / max(num_batches, 1)


def generate_samples(diffusion, dataset, device, num_samples=4):
    """Generate sample grids and print them."""
    grids = diffusion.generate(
        batch_size=num_samples, h=8, w=8,
        num_steps=16, temperature=0.8, device=device
    )

    for i in range(num_samples):
        grid = grids[i].cpu()
        decoded = dataset.decode_grid(grid.numpy())
        print(f"\n  Sample {i}:")
        for y in range(8):
            row = []
            for x in range(8):
                mi, si = decoded[y, x]
                row.append(f"{mi:2d},{si:<2d}")
            print(f"    [{' | '.join(row)}]")


def main():
    parser = argparse.ArgumentParser(description="Train D2 tile diffusion model.")
    parser.add_argument("training_dir", help="Directory with chunks.npz etc.")
    parser.add_argument("--epochs", type=int, default=100, help="Number of epochs")
    parser.add_argument("--batch-size", type=int, default=128, help="Batch size")
    parser.add_argument("--lr", type=float, default=3e-4, help="Learning rate")
    parser.add_argument("--val-split", type=float, default=0.05, help="Validation split ratio")
    parser.add_argument("--save-every", type=int, default=10, help="Save checkpoint every N epochs")
    parser.add_argument("--sample-every", type=int, default=10, help="Generate samples every N epochs")
    parser.add_argument("--checkpoint", default=None, help="Resume from checkpoint")
    parser.add_argument("--device", default="cuda", help="Device (cuda/cpu)")
    args = parser.parse_args()

    device = torch.device(args.device if torch.cuda.is_available() else "cpu")
    print(f"Device: {device}")
    if device.type == "cuda":
        print(f"GPU: {torch.cuda.get_device_name()}")
        print(f"VRAM: {torch.cuda.get_device_properties(0).total_memory / 1024**3:.1f} GB")

    # Load dataset
    print(f"\nLoading dataset from {args.training_dir}...")
    dataset = D2TileDataset(args.training_dir, caption_mode="none")
    print(f"  Samples: {len(dataset):,}")
    print(f"  Vocab:   {dataset.vocab_size}")
    print(f"  Chunk:   {dataset.chunk_size}x{dataset.chunk_size}")

    # Split train/val
    val_size = max(1, int(len(dataset) * args.val_split))
    train_size = len(dataset) - val_size
    train_ds, val_ds = random_split(
        dataset, [train_size, val_size],
        generator=torch.Generator().manual_seed(42)
    )
    print(f"  Train:   {len(train_ds):,}")
    print(f"  Val:     {len(val_ds):,}")

    train_loader = DataLoader(
        train_ds, batch_size=args.batch_size, shuffle=True,
        collate_fn=collate_fn, num_workers=0, pin_memory=True,
    )
    val_loader = DataLoader(
        val_ds, batch_size=args.batch_size, shuffle=False,
        collate_fn=collate_fn, num_workers=0, pin_memory=True,
    )

    # Compute class weights from training data
    print("\nComputing class weights...")
    import numpy as np
    chunks_data = np.load(os.path.join(args.training_dir, "chunks.npz"))
    class_weights = compute_class_weights(
        chunks_data["chunks_encoded"],
        dataset.vocab_size + 1,  # +1 for 1-indexed IDs
        smoothing=0.1,
        max_weight=10.0,
    )
    top_weight = class_weights[1]  # vocab_id=1 is the dominant floor tile
    print(f"  Floor tile (vocab_id=1) weight: {top_weight:.3f}")
    print(f"  Weight range: [{class_weights.min():.3f}, {class_weights.max():.3f}]")

    # Create model
    print("\nCreating model...")
    model, diffusion = create_model(dataset.vocab_size, device, class_weights=class_weights)

    # Optimizer + scheduler
    optimizer = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=0.01)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(
        optimizer, T_max=args.epochs, eta_min=1e-6
    )

    # Resume from checkpoint
    start_epoch = 0
    best_val_loss = float("inf")
    if args.checkpoint and os.path.exists(args.checkpoint):
        print(f"\nResuming from {args.checkpoint}...")
        ckpt = torch.load(args.checkpoint, map_location=device)
        model.load_state_dict(ckpt["model"])
        optimizer.load_state_dict(ckpt["optimizer"])
        scheduler.load_state_dict(ckpt["scheduler"])
        start_epoch = ckpt["epoch"] + 1
        best_val_loss = ckpt.get("best_val_loss", float("inf"))
        print(f"  Resumed at epoch {start_epoch}, best val loss: {best_val_loss:.4f}")

    # Checkpoints directory
    ckpt_dir = os.path.join(args.training_dir, "checkpoints")
    os.makedirs(ckpt_dir, exist_ok=True)

    # Training loop
    print(f"\n{'='*60}")
    print(f"Training for {args.epochs} epochs")
    print(f"  Batch size: {args.batch_size}")
    print(f"  LR: {args.lr}")
    print(f"  Batches/epoch: {len(train_loader)}")
    print(f"{'='*60}\n")

    for epoch in range(start_epoch, args.epochs):
        t0 = time.time()

        # Train
        train_loss, train_acc = train_epoch(
            model, diffusion, train_loader, optimizer, device, epoch
        )

        # Validate
        val_loss, val_acc = validate(model, diffusion, val_loader, device)

        # Step scheduler
        scheduler.step()
        lr = scheduler.get_last_lr()[0]

        elapsed = time.time() - t0

        print(
            f"Epoch {epoch:3d}/{args.epochs} | "
            f"train loss={train_loss:.4f} acc={train_acc:.3f} | "
            f"val loss={val_loss:.4f} acc={val_acc:.3f} | "
            f"lr={lr:.6f} | {elapsed:.1f}s"
        )

        # Save checkpoint
        is_best = val_loss < best_val_loss
        if is_best:
            best_val_loss = val_loss

        if (epoch + 1) % args.save_every == 0 or is_best:
            ckpt = {
                "epoch": epoch,
                "model": model.state_dict(),
                "optimizer": optimizer.state_dict(),
                "scheduler": scheduler.state_dict(),
                "train_loss": train_loss,
                "val_loss": val_loss,
                "best_val_loss": best_val_loss,
                "vocab_size": dataset.vocab_size,
                "chunk_size": dataset.chunk_size,
            }
            if is_best:
                best_path = os.path.join(ckpt_dir, "best.pt")
                torch.save(ckpt, best_path)
                print(f"  >> New best model saved (val_loss={val_loss:.4f})")
            if (epoch + 1) % args.save_every == 0:
                # Remove previous periodic checkpoint to save disk space
                prev_epoch = epoch + 1 - args.save_every
                prev_path = os.path.join(ckpt_dir, f"epoch_{prev_epoch:04d}.pt")
                if os.path.exists(prev_path):
                    os.remove(prev_path)
                ckpt_path = os.path.join(ckpt_dir, f"epoch_{epoch:04d}.pt")
                torch.save(ckpt, ckpt_path)

        # Generate samples
        if (epoch + 1) % args.sample_every == 0:
            print("\n  Generated samples:")
            generate_samples(diffusion, dataset, device)
            print()

    print(f"\nTraining complete. Best val loss: {best_val_loss:.4f}")
    print(f"Checkpoints saved to: {ckpt_dir}")


if __name__ == "__main__":
    main()

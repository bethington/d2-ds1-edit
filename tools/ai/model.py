#!/usr/bin/env python3
"""
model.py -- Masked Diffusion Model for D2 tile grid generation.

Architecture: Transformer-based masked prediction model.
- Input: 8x8 grid of tile vocab IDs (some masked)
- Output: predicted tile ID at each masked position
- Training: randomly mask tiles, predict originals (like BERT)
- Generation: iteratively unmask from fully masked grid

Designed for RTX 3090 (24GB VRAM).
"""

import math
import torch
import torch.nn as nn
import torch.nn.functional as F


class PositionalEncoding2D(nn.Module):
    """Learnable 2D positional encoding for grid positions."""

    def __init__(self, d_model, max_size=64):
        super().__init__()
        self.row_embed = nn.Embedding(max_size, d_model // 2)
        self.col_embed = nn.Embedding(max_size, d_model // 2)

    def forward(self, h, w, device):
        """Return positional encoding of shape (h*w, d_model)."""
        rows = torch.arange(h, device=device)
        cols = torch.arange(w, device=device)
        row_emb = self.row_embed(rows).unsqueeze(1).expand(h, w, -1)  # (h, w, d/2)
        col_emb = self.col_embed(cols).unsqueeze(0).expand(h, w, -1)  # (h, w, d/2)
        pos = torch.cat([row_emb, col_emb], dim=-1)  # (h, w, d)
        return pos.view(h * w, -1)  # (h*w, d)


class TileTransformer(nn.Module):
    """
    Transformer for tile grid masked prediction.

    Input:  (batch, h, w) tensor of tile vocab IDs (with MASK tokens)
    Output: (batch, h, w, vocab_size) logits for each position
    """

    def __init__(
        self,
        vocab_size,
        d_model=256,
        nhead=8,
        num_layers=6,
        dim_feedforward=1024,
        dropout=0.1,
        max_grid_size=64,
    ):
        super().__init__()
        self.vocab_size = vocab_size
        self.d_model = d_model
        self.mask_token_id = vocab_size  # MASK is one past the last vocab ID

        # Embedding: vocab_size + 1 for MASK token
        self.tile_embed = nn.Embedding(vocab_size + 1, d_model)
        self.pos_encode = PositionalEncoding2D(d_model, max_grid_size)

        # Transformer encoder
        encoder_layer = nn.TransformerEncoderLayer(
            d_model=d_model,
            nhead=nhead,
            dim_feedforward=dim_feedforward,
            dropout=dropout,
            batch_first=True,
            norm_first=True,
        )
        self.transformer = nn.TransformerEncoder(
            encoder_layer,
            num_layers=num_layers,
        )

        # Output projection: predict tile ID at each position
        self.output_proj = nn.Linear(d_model, vocab_size)

        # Layer norm
        self.norm = nn.LayerNorm(d_model)

        self._init_weights()

    def _init_weights(self):
        """Initialize weights with small values."""
        for p in self.parameters():
            if p.dim() > 1:
                nn.init.xavier_uniform_(p)

    def forward(self, x):
        """
        Args:
            x: (batch, h, w) LongTensor of tile IDs (may contain mask_token_id)

        Returns:
            logits: (batch, h, w, vocab_size) prediction logits
        """
        batch, h, w = x.shape

        # Flatten grid to sequence
        x_flat = x.view(batch, h * w)  # (batch, seq_len)

        # Embed tiles
        tok_emb = self.tile_embed(x_flat)  # (batch, seq_len, d_model)

        # Add 2D positional encoding
        pos_emb = self.pos_encode(h, w, x.device)  # (seq_len, d_model)
        x_emb = tok_emb + pos_emb.unsqueeze(0)  # (batch, seq_len, d_model)

        # Transformer
        x_out = self.transformer(x_emb)  # (batch, seq_len, d_model)
        x_out = self.norm(x_out)

        # Project to vocab logits
        logits = self.output_proj(x_out)  # (batch, seq_len, vocab_size)

        # Reshape back to grid
        logits = logits.view(batch, h, w, self.vocab_size)

        return logits


class MaskedDiffusion:
    """
    Masked diffusion training and generation logic.

    Training: randomly mask a fraction of tiles, predict originals.
    Generation: start fully masked, iteratively unmask most-confident predictions.
    """

    def __init__(self, model, mask_token_id, class_weights=None):
        self.model = model
        self.mask_token_id = mask_token_id
        self.class_weights = class_weights  # (vocab_size,) tensor or None

    def training_step(self, grid, mask_ratio=None):
        """
        One training step.

        Args:
            grid: (batch, h, w) LongTensor of true tile IDs
            mask_ratio: float [0, 1], fraction of tiles to mask.
                        If None, randomly sampled per batch.

        Returns:
            loss: scalar cross-entropy loss on masked positions
            accuracy: fraction of masked positions correctly predicted
        """
        batch, h, w = grid.shape
        num_tokens = h * w

        if mask_ratio is None:
            # Cosine schedule: sample random ratio biased toward higher masking
            mask_ratio = torch.cos(
                torch.rand(1, device=grid.device) * math.pi * 0.5
            ).item()
            mask_ratio = max(0.1, min(0.9, mask_ratio))

        # Create random mask
        num_masked = max(1, int(num_tokens * mask_ratio))
        noise = torch.rand(batch, num_tokens, device=grid.device)
        mask_indices = noise.argsort(dim=-1)[:, :num_masked]  # (batch, num_masked)

        # Build masked input
        grid_flat = grid.view(batch, num_tokens)
        masked_grid = grid_flat.clone()
        masked_grid.scatter_(1, mask_indices, self.mask_token_id)
        masked_input = masked_grid.view(batch, h, w)

        # Forward pass
        logits = self.model(masked_input)  # (batch, h, w, vocab_size)
        logits_flat = logits.view(batch, num_tokens, -1)  # (batch, num_tokens, vocab_size)

        # Loss only on masked positions
        target = grid_flat  # (batch, num_tokens)

        # Gather logits at masked positions
        mask_logits = logits_flat.gather(
            1,
            mask_indices.unsqueeze(-1).expand(-1, -1, logits_flat.size(-1))
        )  # (batch, num_masked, vocab_size)
        mask_targets = target.gather(1, mask_indices)  # (batch, num_masked)

        loss = F.cross_entropy(
            mask_logits.reshape(-1, mask_logits.size(-1)),
            mask_targets.reshape(-1),
            weight=self.class_weights,
        )

        # Accuracy
        with torch.no_grad():
            preds = mask_logits.argmax(dim=-1)  # (batch, num_masked)
            accuracy = (preds == mask_targets).float().mean().item()

        return loss, accuracy

    @torch.no_grad()
    def generate(self, batch_size=1, h=8, w=8, num_steps=16, temperature=1.0,
                 device="cuda", seed_grid=None):
        """
        Generate tile grids by iterative unmasking.

        Args:
            batch_size: number of grids to generate
            h, w: grid dimensions
            num_steps: number of unmasking steps
            temperature: sampling temperature (lower = more deterministic)
            device: torch device
            seed_grid: optional (batch_size, h, w) LongTensor with some tiles
                       already placed. Positions with mask_token_id will be generated.
                       Non-mask positions are kept fixed throughout generation.

        Returns:
            grid: (batch_size, h, w) LongTensor of generated tile IDs
        """
        self.model.eval()
        num_tokens = h * w

        if seed_grid is not None:
            grid = seed_grid.clone().to(device)
            # Track which positions were seeded (fixed, never overwrite)
            fixed_mask = (grid != self.mask_token_id)
        else:
            # Start fully masked
            grid = torch.full(
                (batch_size, h, w), self.mask_token_id,
                dtype=torch.long, device=device
            )
            fixed_mask = torch.zeros(batch_size, h, w, dtype=torch.bool, device=device)

        # Cosine schedule: unmask more tokens in later steps
        for step in range(num_steps):
            # How many tokens should be unmasked after this step
            ratio = (step + 1) / num_steps
            # Cosine schedule
            target_unmasked = int(num_tokens * (1 - math.cos(ratio * math.pi * 0.5)))
            target_unmasked = min(target_unmasked, num_tokens)

            # Current mask (excluding fixed/seeded positions)
            is_masked = (grid.view(batch_size, -1) == self.mask_token_id)  # (batch, num_tokens)
            is_fixed = fixed_mask.view(batch_size, -1)  # (batch, num_tokens)
            is_masked = is_masked & ~is_fixed  # don't touch fixed positions
            num_currently_masked = is_masked.sum(dim=-1)  # (batch,)

            if num_currently_masked.max() == 0:
                break  # all unmasked

            # Forward pass
            logits = self.model(grid)  # (batch, h, w, vocab_size)
            logits_flat = logits.view(batch_size, num_tokens, -1)

            # Apply temperature
            if temperature != 1.0:
                logits_flat = logits_flat / temperature

            # Sample from logits
            probs = F.softmax(logits_flat, dim=-1)
            sampled = torch.multinomial(
                probs.view(-1, probs.size(-1)), 1
            ).view(batch_size, num_tokens)  # (batch, num_tokens)

            # Confidence of sampled tokens
            confidence = probs.gather(2, sampled.unsqueeze(-1)).squeeze(-1)  # (batch, num_tokens)

            # Only consider masked positions
            confidence[~is_masked] = float("inf")  # already unmasked = infinite confidence

            # How many to unmask this step
            for b in range(batch_size):
                n_masked = int(num_currently_masked[b].item())
                if n_masked == 0:
                    continue
                n_to_unmask = max(1, target_unmasked - (num_tokens - n_masked))
                n_to_unmask = min(n_to_unmask, n_masked)

                # Pick most confident masked positions
                conf_b = confidence[b]
                conf_b[~is_masked[b]] = float("inf")
                _, unmask_order = conf_b.sort()
                # Sort puts lowest confidence first, but inf last
                # We want to unmask the MOST confident masked ones
                # Actually sort descending among masked positions
                masked_confs = conf_b[is_masked[b]]
                _, sorted_idx = masked_confs.sort(descending=True)
                masked_positions = is_masked[b].nonzero(as_tuple=True)[0]
                positions_to_unmask = masked_positions[sorted_idx[:n_to_unmask]]

                # Unmask
                grid_flat = grid.view(batch_size, num_tokens)
                grid_flat[b, positions_to_unmask] = sampled[b, positions_to_unmask]

            grid = grid_flat.view(batch_size, h, w)

        # Fill any remaining masks with most likely token
        remaining = (grid == self.mask_token_id)
        if remaining.any():
            logits = self.model(grid)
            preds = logits.argmax(dim=-1)
            grid[remaining] = preds[remaining]

        return grid


def compute_class_weights(chunks_encoded, vocab_size, smoothing=0.1, max_weight=10.0):
    """
    Compute inverse-frequency class weights for cross-entropy loss.
    Rare tiles get higher weight, common tiles (like floor 0,0) get lower weight.

    Args:
        chunks_encoded: numpy array (N, h, w) of vocab-encoded tile IDs
        vocab_size: number of classes in the output
        smoothing: Laplace smoothing to prevent division by zero
        max_weight: cap to prevent extreme weights on very rare tiles

    Returns:
        weights: (vocab_size,) tensor
    """
    import numpy as np
    from collections import Counter

    flat = chunks_encoded.flatten()
    counts = Counter(flat.tolist())

    total = len(flat)
    weights = torch.ones(vocab_size)

    for vid, count in counts.items():
        if vid < vocab_size:
            # Inverse frequency with smoothing
            freq = count / total
            weights[vid] = 1.0 / (freq + smoothing)

    # Normalize so mean weight = 1.0
    weights = weights / weights.mean()

    # Cap extreme weights
    weights = weights.clamp(max=max_weight)

    return weights


def create_model(vocab_size, device="cuda", class_weights=None):
    """Create model with good defaults for RTX 3090 + our data.
    vocab_size is the number of distinct tile IDs in the data.
    IDs range from 0 to vocab_size inclusive, so we need vocab_size+1 output classes."""
    actual_vocab = vocab_size + 1  # IDs are 1-indexed, range [0, vocab_size]
    model = TileTransformer(
        vocab_size=actual_vocab,
        d_model=256,
        nhead=8,
        num_layers=6,
        dim_feedforward=1024,
        dropout=0.1,
    ).to(device)

    # Move class weights to device if provided
    if class_weights is not None:
        # Pad weights to match actual_vocab size
        if len(class_weights) < actual_vocab:
            padded = torch.ones(actual_vocab)
            padded[:len(class_weights)] = class_weights
            class_weights = padded
        class_weights = class_weights.to(device)

    diffusion = MaskedDiffusion(model, mask_token_id=actual_vocab,
                                class_weights=class_weights)

    # Print model size
    num_params = sum(p.numel() for p in model.parameters())
    print(f"Model parameters: {num_params:,} ({num_params/1e6:.1f}M)")

    return model, diffusion

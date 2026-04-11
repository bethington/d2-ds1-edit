#!/usr/bin/env python3
"""
caption.py -- Generate map descriptions from rendered screenshots using vision AI.

Supports multiple providers: openai, anthropic, minimax.
Reads the vision prompt from vision_prompt.md, sends each image to the
selected provider, and saves the JSON response as a caption file.

Usage:
    python caption.py <renders_dir> <captions_dir> --provider openai [--limit N] [--skip-existing]

Environment variables:
    OPENAI_API_KEY    - Required for --provider openai
    ANTHROPIC_API_KEY - Required for --provider anthropic
    MINIMAX_API_KEY   - Required for --provider minimax
    MINIMAX_GROUP_ID  - Required for --provider minimax
"""

import sys
import os
import json
import time
import base64
import argparse
import re
from pathlib import Path
from dotenv import load_dotenv

# Load .env from the same directory as this script (override system env vars)
load_dotenv(os.path.join(os.path.dirname(__file__), ".env"), override=True)


# ---------------------------------------------------------------------------
#  Load the vision prompt
# ---------------------------------------------------------------------------

def load_vision_prompt():
    """Load the vision prompt from vision_prompt.md next to this script."""
    prompt_path = os.path.join(os.path.dirname(__file__), "vision_prompt.md")
    with open(prompt_path, "r") as f:
        return f.read().strip()


def encode_image_base64(image_path):
    """Read an image file and return its base64 encoding."""
    with open(image_path, "rb") as f:
        return base64.b64encode(f.read()).decode("utf-8")


def image_media_type(image_path):
    """Return the MIME type for an image file."""
    ext = os.path.splitext(image_path)[1].lower()
    return {
        ".png": "image/png",
        ".jpg": "image/jpeg",
        ".jpeg": "image/jpeg",
        ".bmp": "image/bmp",
        ".webp": "image/webp",
    }.get(ext, "image/png")


# ---------------------------------------------------------------------------
#  Provider: OpenAI (GPT-4o)
# ---------------------------------------------------------------------------

def caption_openai(image_path, prompt):
    """Send image to OpenAI GPT-4o and return the response text."""
    import openai

    client = openai.OpenAI()
    b64 = encode_image_base64(image_path)
    mime = image_media_type(image_path)

    response = client.chat.completions.create(
        model="gpt-4o",
        messages=[
            {
                "role": "user",
                "content": [
                    {"type": "text", "text": prompt},
                    {
                        "type": "image_url",
                        "image_url": {
                            "url": f"data:{mime};base64,{b64}",
                        },
                    },
                ],
            }
        ],
        max_tokens=1000,
    )
    return response.choices[0].message.content


# ---------------------------------------------------------------------------
#  Provider: Anthropic (Claude)
# ---------------------------------------------------------------------------

def caption_anthropic(image_path, prompt):
    """Send image to Anthropic Claude and return the response text."""
    import anthropic

    client = anthropic.Anthropic()
    b64 = encode_image_base64(image_path)
    mime = image_media_type(image_path)

    response = client.messages.create(
        model="claude-sonnet-4-20250514",
        max_tokens=1000,
        messages=[
            {
                "role": "user",
                "content": [
                    {
                        "type": "image",
                        "source": {
                            "type": "base64",
                            "media_type": mime,
                            "data": b64,
                        },
                    },
                    {"type": "text", "text": prompt},
                ],
            }
        ],
    )
    return response.content[0].text


# ---------------------------------------------------------------------------
#  Provider: MiniMax
# ---------------------------------------------------------------------------

def caption_minimax(image_path, prompt):
    """Send image to MiniMax vision API and return the response text."""
    import urllib.request
    import urllib.error

    api_key = os.environ.get("MINIMAX_API_KEY", "")
    group_id = os.environ.get("MINIMAX_GROUP_ID", "")
    if not api_key or not group_id:
        raise RuntimeError("MINIMAX_API_KEY and MINIMAX_GROUP_ID must be set")

    b64 = encode_image_base64(image_path)
    mime = image_media_type(image_path)

    url = f"https://api.minimax.chat/v1/text/chatcompletion_v2?GroupId={group_id}"

    payload = {
        "model": "MiniMax-Text-01",
        "messages": [
            {
                "role": "user",
                "content": [
                    {"type": "text", "text": prompt},
                    {
                        "type": "image_url",
                        "image_url": {
                            "url": f"data:{mime};base64,{b64}",
                        },
                    },
                ],
            }
        ],
        "max_tokens": 1000,
    }

    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(
        url,
        data=data,
        headers={
            "Content-Type": "application/json",
            "Authorization": f"Bearer {api_key}",
        },
        method="POST",
    )

    with urllib.request.urlopen(req, timeout=60) as resp:
        result = json.loads(resp.read().decode("utf-8"))

    return result["choices"][0]["message"]["content"]


# ---------------------------------------------------------------------------
#  Parse JSON from response
# ---------------------------------------------------------------------------

def parse_caption_json(response_text):
    """
    Extract JSON from a vision model response.
    Handles responses wrapped in markdown code blocks or with extra text.
    """
    # Try direct JSON parse first
    text = response_text.strip()
    try:
        return json.loads(text)
    except json.JSONDecodeError:
        pass

    # Try extracting from markdown code block
    m = re.search(r'```(?:json)?\s*\n?(.*?)\n?```', text, re.DOTALL)
    if m:
        try:
            return json.loads(m.group(1).strip())
        except json.JSONDecodeError:
            pass

    # Try finding the first { ... } block
    start = text.find('{')
    end = text.rfind('}')
    if start >= 0 and end > start:
        try:
            return json.loads(text[start:end + 1])
        except json.JSONDecodeError:
            pass

    # Give up — return raw text as caption
    return {
        "layout": "",
        "theme": "",
        "purpose": "",
        "caption": text,
        "_parse_error": True,
    }


# ---------------------------------------------------------------------------
#  Main
# ---------------------------------------------------------------------------

PROVIDERS = {
    "openai": caption_openai,
    "anthropic": caption_anthropic,
    "minimax": caption_minimax,
}


def main():
    parser = argparse.ArgumentParser(
        description="Generate map captions from rendered screenshots using vision AI."
    )
    parser.add_argument("renders_dir", help="Directory containing rendered map PNGs")
    parser.add_argument("captions_dir", help="Output directory for caption JSONs")
    parser.add_argument(
        "--grids-dir",
        default=None,
        help="Directory containing enriched grid JSONs (for metadata context in prompts)",
    )
    parser.add_argument(
        "--provider",
        choices=list(PROVIDERS.keys()),
        default="openai",
        help="Vision AI provider (default: openai)",
    )
    parser.add_argument(
        "--limit",
        type=int,
        default=0,
        help="Process at most N images (0 = all)",
    )
    parser.add_argument(
        "--skip-existing",
        action="store_true",
        help="Skip images that already have a caption file",
    )
    parser.add_argument(
        "--delay",
        type=float,
        default=1.0,
        help="Seconds to wait between API calls (rate limiting)",
    )
    args = parser.parse_args()

    prompt_template = load_vision_prompt()
    caption_fn = PROVIDERS[args.provider]

    # Load grid metadata if available
    grid_metadata = {}
    if args.grids_dir and os.path.isdir(args.grids_dir):
        for root, dirs, files in os.walk(args.grids_dir):
            for fname in sorted(files):
                if not fname.endswith(".json"):
                    continue
                rel = os.path.relpath(os.path.join(root, fname), args.grids_dir)
                try:
                    with open(os.path.join(root, fname)) as f:
                        grid_metadata[rel] = json.load(f)
                except Exception:
                    pass
        print(f"Loaded metadata for {len(grid_metadata)} grids")

    # Collect all PNG files
    image_files = []
    for root, dirs, files in os.walk(args.renders_dir):
        for fname in sorted(files):
            if not fname.lower().endswith(".png"):
                continue
            rel = os.path.relpath(os.path.join(root, fname), args.renders_dir)
            image_files.append(rel)

    print(f"Found {len(image_files)} images in {args.renders_dir}")
    print(f"Provider: {args.provider}")
    print(f"Output: {args.captions_dir}")
    print()

    ok_count = 0
    err_count = 0
    skip_count = 0

    for i, rel in enumerate(image_files):
        if args.limit and ok_count >= args.limit:
            break

        image_path = os.path.join(args.renders_dir, rel)
        caption_rel = os.path.splitext(rel)[0] + ".json"
        caption_path = os.path.join(args.captions_dir, caption_rel)

        if args.skip_existing and os.path.exists(caption_path):
            skip_count += 1
            continue

        print(f"  [{ok_count + err_count + 1}/{len(image_files)}] {rel} ... ", end="", flush=True)

        try:
            # Fill prompt template with metadata if available
            grid_key = os.path.splitext(rel)[0] + ".json"
            meta = grid_metadata.get(grid_key, {})
            replacements = {
                "{area_type}": str(meta.get("area_type", "unknown")),
                "{tileset_name}": str(meta.get("tileset_name", "unknown")),
                "{act}": str(meta.get("act", "unknown")),
                "{type}": str(meta.get("type", "unknown")),
                "{exits}": ", ".join(meta.get("exits", [])) or "none",
                "{indoor}": "yes" if meta.get("indoor", True) else "no",
            }
            prompt = prompt_template
            for key, val in replacements.items():
                prompt = prompt.replace(key, val)

            response_text = caption_fn(image_path, prompt)
            caption_data = parse_caption_json(response_text)

            # Add source metadata
            caption_data["source"] = rel.replace("\\", "/").replace(".png", ".ds1")
            caption_data["render"] = rel.replace("\\", "/")
            caption_data["provider"] = args.provider

            # Ensure output directory exists
            os.makedirs(os.path.dirname(caption_path), exist_ok=True)

            with open(caption_path, "w") as f:
                json.dump(caption_data, f, indent=2)
                f.write("\n")

            parse_err = caption_data.get("_parse_error", False)
            if parse_err:
                print("OK (parse warning)")
            else:
                print("OK")
            ok_count += 1

        except Exception as e:
            err_msg = str(e)
            print(f"ERROR: {err_msg}")
            err_count += 1

            # Abort on auth/billing errors — no point retrying all images
            if "401" in err_msg or "403" in err_msg or "invalid_api_key" in err_msg:
                print("\nFATAL: Authentication failed. Check your API key in tools/ai/.env")
                sys.exit(1)
            if "429" in err_msg or "insufficient_quota" in err_msg:
                print("\nFATAL: Quota exceeded. Add credits at https://platform.openai.com/settings/organization/billing")
                sys.exit(1)

        # Rate limit
        if args.delay > 0:
            time.sleep(args.delay)

    print()
    print(f"Complete: {ok_count} OK, {err_count} errors, {skip_count} skipped")


if __name__ == "__main__":
    main()

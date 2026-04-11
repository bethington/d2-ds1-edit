#!/usr/bin/env python3
"""
verify_captions.py -- Validate captions against grid metadata.

Cross-checks each caption JSON against its corresponding grid JSON to detect
mismatches in area name, exit directions, act number, and indoor/outdoor.

Flagged captions can optionally be deleted so caption.py can regenerate them
with --skip-existing.

Usage:
    python verify_captions.py <grids_dir> <captions_dir> [--fix]

    --fix    Delete flagged caption files so they can be regenerated
"""

import sys
import os
import json
import re
import argparse


# ---------------------------------------------------------------------------
#  Area name keywords for each tileset/area type
# ---------------------------------------------------------------------------

AREA_KEYWORDS = {
    "catacomb": ["catacomb", "catacombs"],
    "barracks": ["barracks"],
    "cave": ["cave", "cavern", "underground"],
    "crypt": ["crypt", "burial"],
    "jail": ["jail", "prison", "cell"],
    "town": ["town", "encampment", "village", "market", "harbor", "dock"],
    "outdoor": ["outdoor", "wilderness", "field", "moor", "clearing"],
    "jungle": ["jungle", "canopy", "swamp", "bog"],
    "tomb": ["tomb", "burial", "sarcophag"],
    "sewer": ["sewer", "drain", "waterway"],
    "desert": ["desert", "sand", "arid", "oasis"],
    "arcane": ["arcane", "sanctuary", "floating", "magical"],
    "palace": ["palace", "harem", "royal"],
    "kurast": ["kurast", "bazaar", "temple"],
    "travincal": ["travincal", "temple", "council"],
    "spider": ["spider", "web", "nest"],
    "lava": ["lava", "magma", "molten", "hellfire"],
    "mesa": ["mesa", "hell", "infernal", "damned"],
    "ice": ["ice", "frozen", "glacial", "frost", "snow"],
    "siege": ["siege", "battlefield", "barricade", "foothill"],
    "baal": ["baal", "worldstone", "throne"],
    "cathedral": ["cathedral", "church", "chapel"],
    "court": ["court", "courtyard"],
    "tristram": ["tristram"],
    "graveyard": ["graveyard", "cemetery"],
    "monastery": ["monastery", "monestary"],
    "dungeon": ["dungeon"],
    "maggot": ["maggot", "insect", "larva"],
}

# Map tileset paths and area_types to expected keywords
def get_expected_area_keywords(meta):
    """Return a list of keywords we expect to find in the caption for this area."""
    tileset = (meta.get("tileset_name") or "").lower()
    area_type = (meta.get("area_type") or "").lower()
    lvlprest_name = (meta.get("lvlprest_name") or "").lower()

    keywords = set()

    # Check tileset name against known areas
    for area, kws in AREA_KEYWORDS.items():
        if area in tileset or area in lvlprest_name:
            keywords.update(kws)

    # If nothing matched from tileset, try area_type
    if not keywords:
        for area, kws in AREA_KEYWORDS.items():
            if area in area_type:
                keywords.update(kws)

    return keywords


# Generic words that can describe any indoor space -- not a mismatch signal
GENERIC_WORDS = {
    "dungeon", "chamber", "corridor", "passage", "room", "hall",
    "temple", "interior", "underground", "encampment", "village",
    "courtyard", "nest", "field", "battlefield", "clearing",
    "canopy", "web", "sand", "frozen", "frost", "snow",
    "hell", "infernal", "church", "chapel",
    # These are often used generically to describe similar-looking spaces
    "catacombs", "catacomb", "cave", "cavern", "outdoor", "town",
    "crypt", "burial", "wilderness", "spider", "magical",
}


def get_wrong_area_keywords(expected_keywords):
    """Return keywords from OTHER areas that would indicate a mismatch."""
    wrong = set()
    for area, kws in AREA_KEYWORDS.items():
        area_kws = set(kws)
        if not area_kws.intersection(expected_keywords):
            wrong.update(area_kws)
    # Remove generic words that can describe any area
    wrong -= GENERIC_WORDS
    return wrong


EXIT_MAP = {
    "N": ["north", "northern", "northward"],
    "S": ["south", "southern", "southward"],
    "E": ["east", "eastern", "eastward"],
    "W": ["west", "western", "westward"],
}


def check_exits(caption_text, expected_exits):
    """Check if the caption mentions the correct exit directions."""
    issues = []
    text = caption_text.lower()

    for direction in expected_exits:
        dir_words = EXIT_MAP.get(direction, [])
        if not any(w in text for w in dir_words):
            issues.append(f"missing exit {direction}")

    # Check for exits mentioned that shouldn't be there
    for direction, dir_words in EXIT_MAP.items():
        if direction not in expected_exits:
            if any(w in text for w in dir_words):
                # Could be false positive ("western wall" doesn't mean W exit)
                # Only flag if "exit" or "passage" or "opening" is nearby
                for w in dir_words:
                    idx = text.find(w)
                    if idx >= 0:
                        context = text[max(0, idx - 30):idx + len(w) + 30]
                        if any(t in context for t in ["exit", "passage", "opening", "leads", "connect"]):
                            issues.append(f"extra exit {direction} mentioned")
                            break

    return issues


def check_area_name(caption_text, meta):
    """Check if the caption uses the correct area name."""
    issues = []
    text = caption_text.lower()

    expected = get_expected_area_keywords(meta)
    if not expected:
        return issues  # can't check if we don't know what to expect

    wrong = get_wrong_area_keywords(expected)

    # Check if any expected keyword appears
    has_expected = any(kw in text for kw in expected)

    # Check if any wrong keyword appears prominently
    wrong_found = []
    for kw in wrong:
        if kw in text:
            # Make sure it's not a substring match (e.g., "cathedral" in "catacomb")
            # and it appears as a standalone word
            pattern = r'\b' + re.escape(kw) + r'\b'
            if re.search(pattern, text):
                wrong_found.append(kw)

    if not has_expected and wrong_found:
        issues.append(f"area mismatch: says '{wrong_found[0]}' but should reference {sorted(expected)[:3]}")
    elif wrong_found and has_expected:
        issues.append(f"area confusion: mentions both correct and wrong area '{wrong_found[0]}'")

    return issues


def check_act(caption_text, expected_act):
    """Check if the caption mentions the correct act number."""
    issues = []
    text = caption_text.lower()

    # Find any "act N" mentions
    act_mentions = re.findall(r'act\s*(\d)', text)
    for mentioned in act_mentions:
        if int(mentioned) != expected_act:
            issues.append(f"act mismatch: says Act {mentioned} but should be Act {expected_act}")

    return issues


def check_indoor_outdoor(caption_text, is_indoor, meta):
    """Check for obvious indoor/outdoor mismatches.
    Skip this check when metadata is inferred (unreliable indoor flag)
    or when the area_type/tileset clearly contradicts the indoor flag."""
    issues = []

    # Don't check inferred metadata -- the indoor default is unreliable
    if meta.get("metadata_source") == "inferred":
        return issues

    # Don't check if area_type or tileset contradicts the indoor flag
    area = (meta.get("area_type") or "").lower()
    tileset = (meta.get("tileset_name") or "").lower()
    if is_indoor and ("outdoor" in area or "outdoor" in tileset or "jungle" in area
                      or "siege" in area or "desert" in area or "wilderness" in area):
        return issues

    text = caption_text.lower()

    outdoor_words = ["open field", "open sky", "sunlit"]
    indoor_words = ["underground", "ceiling"]

    if is_indoor:
        for w in outdoor_words:
            if w in text:
                issues.append(f"indoor/outdoor mismatch: says '{w}' but map is indoor")
                break
    else:
        for w in indoor_words:
            if w in text:
                issues.append(f"indoor/outdoor mismatch: says '{w}' but map is outdoor")
                break

    return issues


def verify_caption(caption_data, grid_data):
    """Verify a caption against its grid metadata. Returns list of issues."""
    all_issues = []

    # Combine all text fields for checking
    full_text = " ".join([
        caption_data.get("layout", ""),
        caption_data.get("theme", ""),
        caption_data.get("purpose", ""),
        caption_data.get("caption", ""),
    ])

    # Check exits
    expected_exits = grid_data.get("exits", [])
    if expected_exits:
        exit_issues = check_exits(full_text, expected_exits)
        all_issues.extend(exit_issues)

    # Check area name
    area_issues = check_area_name(full_text, grid_data)
    all_issues.extend(area_issues)

    # Check act number
    act = grid_data.get("act", 0)
    if act > 0:
        act_issues = check_act(full_text, act)
        all_issues.extend(act_issues)

    # Check indoor/outdoor
    indoor = grid_data.get("indoor", None)
    if indoor is not None:
        io_issues = check_indoor_outdoor(full_text, indoor, grid_data)
        all_issues.extend(io_issues)

    return all_issues


def main():
    parser = argparse.ArgumentParser(description="Verify captions against grid metadata.")
    parser.add_argument("grids_dir", help="Directory containing enriched grid JSONs")
    parser.add_argument("captions_dir", help="Directory containing caption JSONs")
    parser.add_argument("--fix", action="store_true",
                        help="Delete flagged captions so they can be regenerated")
    parser.add_argument("--severity", choices=["all", "area", "exit", "act"],
                        default="all", help="Only show specific issue types")
    args = parser.parse_args()

    ok_count = 0
    flagged_count = 0
    missing_grid = 0
    total = 0

    flagged_files = []

    for root, dirs, files in os.walk(args.captions_dir):
        for fname in sorted(files):
            if not fname.endswith(".json"):
                continue

            caption_path = os.path.join(root, fname)
            rel = os.path.relpath(caption_path, args.captions_dir)
            grid_path = os.path.join(args.grids_dir, rel)

            total += 1

            if not os.path.exists(grid_path):
                missing_grid += 1
                continue

            try:
                with open(caption_path) as f:
                    caption_data = json.load(f)
                with open(grid_path) as f:
                    grid_data = json.load(f)
            except Exception:
                continue

            issues = verify_caption(caption_data, grid_data)

            # Filter by severity if requested
            if args.severity != "all":
                issues = [i for i in issues if args.severity in i.lower()]

            if issues:
                flagged_count += 1
                flagged_files.append(caption_path)
                source = caption_data.get("source", rel)
                print(f"  FLAGGED: {source}")
                for issue in issues:
                    print(f"    - {issue}")
            else:
                ok_count += 1

    print()
    print(f"Verification complete:")
    print(f"  Total:        {total}")
    print(f"  OK:           {ok_count}")
    print(f"  Flagged:      {flagged_count}")
    print(f"  Missing grid: {missing_grid}")

    if flagged_count > 0:
        pct = 100 * flagged_count / max(total, 1)
        print(f"  Error rate:   {pct:.1f}%")

    if args.fix and flagged_files:
        print(f"\nDeleting {len(flagged_files)} flagged captions for regeneration...")
        for path in flagged_files:
            os.remove(path)
        print("Done. Re-run caption.py with --skip-existing to regenerate.")


if __name__ == "__main__":
    main()

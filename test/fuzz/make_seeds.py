#!/usr/bin/env python3
"""
Seed inputs for the libFuzzer harnesses in test/fuzz.

Every seed is authored here or by test/fixtures/make_ds1_fixtures.py; no game
data is read or embedded. The DCC and DC6 harnesses also start from the
authored decoder fixtures under test/equivalence/fixtures (run_fuzzers.py
passes those directories as they are).

  ds1/  every case make_ds1_fixtures.py writes (all versions, cut tails,
        rejected headers)
  dt1/  minimal tile sets: an isometric floor, an RLE wall, a roof, a special
        tile, several blocks, and a header with no blocks
  mpq/  small MPQ v1 archives holding the member names fuzz_mpq.c looks up,
        stored, zlib, DCL (both the Diablo II and the Diablo I sector forms),
        encrypted, multi-sector with a sector-CRC table

Usage:
    python test/fuzz/make_seeds.py --out DIR
"""

from __future__ import annotations

import argparse
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
M32 = 0xFFFFFFFF


# --------------------------------------------------------------------------
# DT1

def dt1_block(orientation: int, size_x: int, size_y: int, tiles_ptr: int,
              subtiles: list[bytes], main_index: int = 0, sub_index: int = 0) -> bytes:
    """One 96-byte block header (layout read by dt1_bh_update)."""
    b = bytearray(96)
    struct.pack_into("<iHBBii", b, 0, 0, 0, 0, 0, size_y, size_x)
    struct.pack_into("<iiii", b, 20, orientation, main_index, sub_index, 1)
    struct.pack_into("<iii", b, 72, tiles_ptr, sum(len(s) for s in subtiles), len(subtiles))
    return bytes(b)


def dt1_subtile_header(x: int, y: int, fmt: int, length: int, data_offset: int) -> bytes:
    """One 20-byte sub-tile header (layout read by dt1_fill_subt)."""
    h = bytearray(20)
    struct.pack_into("<HH", h, 0, x & 0xFFFF, y & 0xFFFF)
    struct.pack_into("<HH", h, 8, fmt, length)
    struct.pack_into("<i", h, 16, data_offset)
    return bytes(h)


def iso_subtile() -> bytes:
    return bytes(1 + i % 200 for i in range(256))


def rle_subtile(rows: int = 4) -> bytes:
    out = bytearray()
    for r in range(rows):
        out += bytes([2, 6]) + bytes(10 + r + i for i in range(6))
        out += bytes([0, 0])
    return bytes(out)


def dt1_file(blocks: list[tuple[int, int, int, list[tuple[int, int, int, bytes]]]]) -> bytes:
    """blocks: (orientation, size_x, size_y, [(x, y, fmt, data), ...])."""
    head = bytearray(276)
    struct.pack_into("<ii", head, 0, 7, 6)
    struct.pack_into("<ii", head, 268, len(blocks), 276)
    tiles_at = 276 + 96 * len(blocks)
    headers = bytearray()
    payload = bytearray()
    for orientation, sx, sy, subs in blocks:
        ptr = tiles_at + len(payload)
        sub_hdrs = bytearray()
        sub_data = bytearray()
        for x, y, fmt, data in subs:
            sub_hdrs += dt1_subtile_header(x, y, fmt, len(data), 20 * len(subs) + len(sub_data))
            sub_data += data
        headers += dt1_block(orientation, sx, sy, ptr, [d for *_, d in subs])
        payload += sub_hdrs + sub_data
    return bytes(head + headers + payload)


def dt1_seeds() -> dict[str, bytes]:
    floor = (0, 160, -80, [(0, 0, 1, iso_subtile()), (32, 16, 1, iso_subtile())])
    wall = (1, 160, -192, [(0, 0, 5, rle_subtile()), (32, 8, 5, rle_subtile(6))])
    lower = (16, 160, -96, [(0, 0, 5, rle_subtile(3))])
    roof = (15, 160, -80, [(0, 0, 1, iso_subtile())])
    special = (10, 160, -80, [(0, 0, 1, iso_subtile())])
    return {
        "floor.dt1": dt1_file([floor]),
        "wall.dt1": dt1_file([wall]),
        "roof_lower.dt1": dt1_file([roof, lower]),
        "special.dt1": dt1_file([special]),
        "mixed.dt1": dt1_file([floor, wall, roof, special, lower]),
        "no_blocks.dt1": dt1_file([]),
    }


# --------------------------------------------------------------------------
# MPQ v1 (the layout src/mpq/MpqView.c reads)

def _crypt_table() -> list[int]:
    table = [0] * 0x500
    seed = 0x00100001
    for i in range(256):
        idx = i
        for _ in range(5):
            seed = (seed * 125 + 3) % 0x2AAAAB
            hi = (seed & 0xFFFF) << 16
            seed = (seed * 125 + 3) % 0x2AAAAB
            table[idx] = hi | (seed & 0xFFFF)
            idx += 256
    return table


CRYPT = _crypt_table()


def mpq_hash(name: str, kind: int) -> int:
    seed1, seed2 = 0x7FED7FED, 0xEEEEEEEE
    for ch in name.encode("ascii"):
        if 0x61 <= ch <= 0x7A:
            ch -= 0x20
        seed1 = (CRYPT[kind * 256 + ch] ^ (seed1 + seed2)) & M32
        seed2 = (ch + seed1 + seed2 + (seed2 << 5) + 3) & M32
    return seed1


def mpq_encrypt(data: bytes, key: int) -> bytes:
    assert len(data) % 4 == 0
    seed2 = 0xEEEEEEEE
    out = bytearray()
    for (value,) in struct.iter_unpack("<I", data):
        seed2 = (seed2 + CRYPT[0x400 + (key & 0xFF)]) & M32
        out += struct.pack("<I", value ^ ((key + seed2) & M32))
        key = ((((~key) << 0x15) + 0x11111111) & M32) | (key >> 0x0B)
        seed2 = (value + seed2 + (seed2 << 5) + 3) & M32
    return bytes(out)


def mpq_encrypt_tail(data: bytes, key: int) -> bytes:
    """Encrypt the whole dwords of `data`; a trailing partial dword stays as is."""
    whole = len(data) & ~3
    return mpq_encrypt(data[:whole], key) + data[whole:]


def dcl_literals(data: bytes) -> bytes:
    """A PKWARE DCL stream of literals only (binary mode, 4 KB dictionary),
    closed by the end-of-stream code: a repetition of length 519, which is
    length symbol 15 (7-bit code 0) with all 8 extra bits set."""
    bits: list[int] = []
    for b in data:
        bits.append(0)
        bits.extend((b >> i) & 1 for i in range(8))
    bits.append(1)
    bits.extend([0] * 7)
    bits.extend([1] * 8)
    out = bytearray([0, 6])
    for i in range(0, len(bits), 8):
        chunk = bits[i:i + 8]
        out.append(sum(bit << n for n, bit in enumerate(chunk)))
    return bytes(out)


SECTOR = 0x1000
F_IMPLODE, F_COMPRESS, F_ENCRYPT, F_FIXKEY = 0x100, 0x200, 0x10000, 0x20000
F_SECTOR_CRC, F_EXISTS = 0x04000000, 0x80000000


def packed_member(data: bytes, method: str, flags: int, offset: int, name: str) -> tuple[bytes, int]:
    """Sector table plus sectors for a packed member placed at `offset`."""
    sectors = [data[i:i + SECTOR] for i in range(0, len(data), SECTOR)] or [b""]
    packed = []
    for s in sectors:
        if method == "zlib":
            body = b"\x02" + zlib.compress(s, 9)
        elif method == "dcl":
            body = b"\x08" + dcl_literals(s)
        elif method == "implode":
            body = dcl_literals(s)              # Diablo I form: no method byte
        else:
            raise ValueError(method)
        # The reader takes a sector whose length is the sector size (or the
        # remainder, for the last one) as stored, and has room for one sector.
        # Literal-only DCL grows the data, which is fine within that.
        packed.append(body if len(body) != len(s) and len(body) <= SECTOR else s)
    entries = len(sectors) + 1 + (1 if flags & F_SECTOR_CRC else 0)
    table = [4 * entries]
    for p in packed:
        table.append(table[-1] + len(p))
    crc_block = b""
    if flags & F_SECTOR_CRC:
        crc_block = struct.pack("<%dI" % len(sectors), *([0] * len(sectors)))
        table.append(table[-1] + len(crc_block))
    key = 0
    if flags & F_ENCRYPT:
        key = mpq_hash(name.split("\\")[-1], 3)
        if flags & F_FIXKEY:
            key = ((key + offset) ^ len(data)) & M32
    table_bytes = struct.pack("<%dI" % len(table), *table)
    if flags & F_ENCRYPT:
        table_bytes = mpq_encrypt(table_bytes, (key - 1) & M32)
        packed = [mpq_encrypt_tail(p, (key + i) & M32) for i, p in enumerate(packed)]
    return table_bytes + b"".join(packed) + crc_block, len(data)


def stored_member(data: bytes, flags: int, offset: int, name: str) -> bytes:
    if not flags & F_ENCRYPT:
        return data
    key = mpq_hash(name.split("\\")[-1], 3)
    if flags & F_FIXKEY:
        key = ((key + offset) ^ len(data)) & M32
    # the reader decodes stored members in 4 KB blocks, each with the next key
    out = bytearray()
    for i in range(0, len(data), SECTOR):
        out += mpq_encrypt_tail(data[i:i + SECTOR], (key + i // SECTOR) & M32)
    return bytes(out)


def mpq_archive(members: list[tuple[str, bytes, str, int]], hash_entries: int = 16,
                prefix: bytes = b"") -> bytes:
    """members: (name, data, method: stored|zlib|dcl|implode, flags)."""
    body = bytearray()
    blocks = []
    for name, data, method, flags in members:
        offset = 32 + len(body)
        if method == "stored":
            raw = stored_member(data, flags, offset, name)
            csize = len(raw)
        else:
            raw, _ = packed_member(data, method, flags, offset, name)
            csize = len(raw)
        blocks.append((offset, csize, len(data), flags | F_EXISTS))
        body += raw
    hash_table = [(M32, M32, M32, M32)] * hash_entries
    for index, (name, *_rest) in enumerate(members):
        slot = mpq_hash(name, 0) & (hash_entries - 1)
        while hash_table[slot][0] != M32:   # the reader probes forward, no wrap
            slot += 1
            if slot == hash_entries:
                raise ValueError("hash table too small for " + name)
        hash_table[slot] = (mpq_hash(name, 1), mpq_hash(name, 2), 0, index)
    hash_bytes = b"".join(struct.pack("<4I", *e) for e in hash_table)
    block_bytes = b"".join(struct.pack("<4I", *e) for e in blocks)
    hash_at = 32 + len(body)
    block_at = hash_at + len(hash_bytes)
    total = block_at + len(block_bytes)
    header = struct.pack("<4sIIHHIIII", b"MPQ\x1a", 32, total, 0, 3,
                         hash_at, block_at, hash_entries, len(blocks))
    return (prefix + header + bytes(body)
            + mpq_encrypt(hash_bytes, mpq_hash("(hash table)", 3))
            + mpq_encrypt(block_bytes, mpq_hash("(block table)", 3)))


def mpq_seeds() -> dict[str, bytes]:
    text = b"".join(b"line %04d of authored member text\r\n" % i for i in range(40))
    big = bytes((i * 7) & 0xFF for i in range(SECTOR * 2 + 300))
    listfile = b"(listfile)\r\nfuzz\\stored.bin\r\nfuzz\\zlib.bin\r\n"
    levels = b"Name\tId\tPal\r\nAct 1 - Town\t1\t0\r\n"
    return {
        "stored_zlib.mpq": mpq_archive([
            ("(listfile)", listfile, "zlib", F_COMPRESS),
            ("fuzz\\stored.bin", text, "stored", 0),
            ("fuzz\\zlib.bin", big, "zlib", F_COMPRESS),
        ]),
        "dcl.mpq": mpq_archive([
            ("fuzz\\dcl.bin", text[:600], "dcl", F_COMPRESS),
            ("data\\global\\excel\\levels.txt", levels, "implode", F_IMPLODE),
        ]),
        "encrypted.mpq": mpq_archive([
            ("fuzz\\encrypted.bin", text, "stored", F_ENCRYPT),
            ("fuzz\\multi.bin", big, "zlib", F_COMPRESS | F_ENCRYPT | F_FIXKEY | F_SECTOR_CRC),
        ]),
        # the header is found by scanning, as in an archive appended to an exe
        "offset_header.mpq": mpq_archive([
            ("(listfile)", listfile, "stored", 0),
        ], hash_entries=4, prefix=b"\0" * 64),
        "empty.mpq": mpq_archive([], hash_entries=1),
    }


# --------------------------------------------------------------------------

def write_all(out: Path) -> None:
    for fmt, seeds in (("dt1", dt1_seeds()), ("mpq", mpq_seeds())):
        d = out / fmt
        d.mkdir(parents=True, exist_ok=True)
        for name, data in seeds.items():
            (d / name).write_bytes(data)
    ds1 = out / "ds1"
    ds1.mkdir(parents=True, exist_ok=True)
    subprocess.run([sys.executable, str(ROOT / "test" / "fixtures" / "make_ds1_fixtures.py"),
                    "--out", str(ds1)], check=True, stdout=subprocess.DEVNULL)
    # its expectations are not inputs, and a 100 KB seed would raise libFuzzer's
    # -max_len for every DS1 mutation
    (ds1 / "manifest.json").unlink(missing_ok=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, required=True)
    write_all(ap.parse_args().out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

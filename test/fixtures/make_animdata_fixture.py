"""Authored bucket stream; never copies an original game resource."""
from pathlib import Path
import struct

RECORDS = [(b"ABCDEF12", 17, 256), (b"BACDEF12", 31, 128), (b"ZIQQQQ01", 3, 0)]


def make_fixture():
    buckets = [[] for _ in range(256)]
    for index, (name, frames, speed) in enumerate(RECORDS):
        assert len(name) == 8
        record = struct.pack("<8sii", name, frames, speed) + bytes((i + index) % 256 for i in range(144))
        assert len(record) == 160
        buckets[sum(name) % 256].append(record)
    data = b"".join(struct.pack("<I", len(bucket)) + b"".join(bucket) for bucket in buckets)
    assert len(data) == 256 * 4 + 3 * 160
    assert sum(RECORDS[0][0]) % 256 == sum(RECORDS[1][0]) % 256
    return data


if __name__ == "__main__":
    destination = Path(__file__).resolve().parents[1] / "equivalence/fixtures/animdata-authored.bin"
    destination.write_bytes(make_fixture())
    print(destination)

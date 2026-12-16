#!/usr/bin/env python3
"""Write a small synthetic dataset in the layout delta_bench reads.

Each pair is a base chunk (4-16 KB of word-like text) and an input chunk made
from the base by a few insertions, deletions, replacements and one block move.
It exists to check that the build works; it is not one of the paper's
datasets.

    python3 scripts/make_sample_dataset.py OUT_DIR [PAIRS]
"""
import hashlib
import os
import random
import sys

WORDS = [bytes(random.Random(i).choices(b"abcdefghijklmnopqrstuvwxyz",
                                        k=random.Random(i).randint(2, 9)))
         for i in range(500)]


def text(rng, size):
    out = bytearray()
    while len(out) < size:
        out += rng.choice(WORDS) + rng.choice([b" ", b" ", b"\n", b", "])
    return bytes(out[:size])


def edit(rng, base):
    data = bytearray(base)
    for _ in range(rng.randint(1, 6)):
        pos = rng.randrange(len(data))
        n = rng.choice([rng.randint(1, 16), rng.randint(16, 512)])
        kind = rng.choice(["insert", "delete", "replace"])
        if kind == "insert":
            data[pos:pos] = text(rng, n)
        elif kind == "delete":
            del data[pos:pos + n]
        else:
            data[pos:pos + n] = text(rng, len(data[pos:pos + n]))
    # Move one block to another place (exercises long-range realignment).
    if len(data) > 2048:
        a = rng.randrange(len(data) - 1024)
        block = data[a:a + rng.randint(256, 1024)]
        del data[a:a + len(block)]
        b = rng.randrange(len(data))
        data[b:b] = block
    return bytes(data[:60 * 1024])


def save(chunk_dir, data):
    name = hashlib.sha1(data).hexdigest()
    path = os.path.join(chunk_dir, name)
    if not os.path.exists(path):
        with open(path, "wb") as f:
            f.write(data)
    return name


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    out = sys.argv[1]
    pairs = int(sys.argv[2]) if len(sys.argv) > 2 else 2000
    rng = random.Random(42)
    chunk_dir = os.path.join(out, "chunks")
    os.makedirs(chunk_dir, exist_ok=True)
    os.makedirs(os.path.join(out, "meta"), exist_ok=True)

    with open(os.path.join(out, "meta", "delta_map.csv"), "w") as m:
        m.write("delta_id,original_hash,base_hash\n")
        for i in range(pairs):
            base = text(rng, rng.randint(4096, 16384))
            inp = edit(rng, base)
            m.write(f"{i},{save(chunk_dir, inp)},{save(chunk_dir, base)}\n")
    print(f"wrote {pairs} pairs to {out}")


if __name__ == "__main__":
    main()

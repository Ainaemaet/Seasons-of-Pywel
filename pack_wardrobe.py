"""Encode qualified private outfit XML for the native appearance reader."""
from collections import defaultdict
from hashlib import sha256
import argparse
import json
from pathlib import Path
import struct
from zipfile import ZipFile

from seasonal_wardrobe import LOOK


def pack_wardrobe(archive):
    seasons = {"spring": 1, "autumn": 4, "winter": 8}
    outfits = defaultdict(dict)
    with ZipFile(archive) as source:
        for row in json.loads(source.read("index.json"))["assignments"]:
            path = row["path"]
            season = seasons[row["season"]]
            identity = LOOK.fullmatch(path)
            if not identity or identity[1] == "north" or season in outfits[path]:
                raise ValueError(f"Invalid or duplicate wardrobe assignment for {path}")
            outfits[path][season] = row["variant_sha256"]
        records = []
        for path, variants in sorted(outfits.items()):
            masks = defaultdict(int)
            for bit, digest in variants.items():
                masks[digest] |= bit
            name = path.encode("ascii")
            for digest, mask in sorted(masks.items()):
                if len(digest) != 64:
                    raise ValueError("Invalid outfit identity")
                xml = source.read("outfits/" + digest)
                if not xml or sha256(xml).hexdigest() != digest:
                    raise ValueError(f"Invalid outfit contents for {path}")
                records.append(struct.pack("<HBI", len(name), mask, len(xml)) + name + xml)
    return b"PWGAR001" + struct.pack("<I", len(records)) + b"".join(records)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qualified_zip", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = pack_wardrobe(args.qualified_zip)
    with args.output.open("xb") as out:
        out.write(data)
    print(len(data), sha256(data).hexdigest())

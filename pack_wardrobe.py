"""Encode qualified private outfit XML for the native appearance reader."""
from collections import defaultdict
from hashlib import sha256
import argparse
import json
import re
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
            origin = row.get("source", "")
            donor = b""
            if origin not in ("", "cloak", "layered", "protected child cloak"):
                if season != 8 or not re.fullmatch(rf"cd_{identity[2]}_north_[a-z0-9_]+\.app_xml", origin):
                    raise ValueError(f"Invalid northern wardrobe source for {path}")
                donor = origin.encode("ascii")
                if len(donor) > 255:
                    raise ValueError("Wardrobe source name too long")
            outfits[path][season] = (row["variant_sha256"], donor)
        records = []
        for path, variants in sorted(outfits.items()):
            masks = defaultdict(int)
            for bit, key in variants.items():
                masks[key] |= bit
            name = path.encode("ascii")
            for (digest, donor), mask in sorted(masks.items()):
                if len(digest) != 64:
                    raise ValueError("Invalid outfit identity")
                xml = source.read("outfits/" + digest)
                if not xml or sha256(xml).hexdigest() != digest:
                    raise ValueError(f"Invalid outfit contents for {path}")
                records.append(struct.pack("<HBIB", len(name), mask, len(xml), len(donor)) + name + donor + xml)
    return b"PWGAR002" + struct.pack("<I", len(records)) + b"".join(records)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qualified_zip", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = pack_wardrobe(args.qualified_zip)
    with args.output.open("xb") as out:
        out.write(data)
    print(len(data), sha256(data).hexdigest())

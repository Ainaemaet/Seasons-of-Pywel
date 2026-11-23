"""Identify completed private Winter appearance and coat reads in one outfit load."""
from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import PurePosixPath
import re
import struct
from zipfile import ZipFile

from seasonal_wardrobe import LOOK, Look


def digest(data):
    return sha256(data).hexdigest()


def coat_mesh_paths(prefab):
    """The archive stores each character mesh path as a length-prefixed string."""
    paths = set()
    for match in re.finditer(rb"character/model/[a-z0-9_./-]+?\.pac", prefab, re.I):
        size = match.end() - match.start()
        if match.start() >= 4 and struct.unpack_from("<I", prefab, match.start() - 4)[0] == size:
            paths.add(match.group().decode("ascii").lower())
    return sorted(paths)


def index_winter_reads(outfit_zip, watches, read_prefab):
    """read_prefab returns verified packed and decoded bytes for the supplied archive entry."""
    coats, outfits = {}, {}
    with ZipFile(outfit_zip) as source:
        index = json.loads(source.read("index.json"))
        if index["indexes"] != watches["archive_indexes"]:
            raise ValueError("Outfit and coat indexes belong to different archive versions")
        donors = watches["watches"]
        for row in index["assignments"]:
            donor = row["source"]
            if row["season"] != "winter" or not donor.endswith(".app_xml"):
                continue
            path = row["path"]
            entry = donors[donor]
            owner = LOOK.fullmatch(path)
            if (not owner or owner[1] == "north" or path not in entry["outfits"]
                    or not re.fullmatch(rf"cd_{owner[2]}_north_[a-z0-9_]+\.app_xml", donor)):
                raise ValueError(f"Unqualified Winter assignment for {path}")
            coat = entry["coat"]
            coat_path = coat["path"]
            xml = source.read("outfits/" + row["variant_sha256"])
            look = Look.read(xml)
            if (digest(xml) != row["variant_sha256"] or not look
                    or PurePosixPath(coat_path).stem not in {part.lower() for part in look.armor}):
                raise ValueError(f"Outfit bytes do not name the qualified coat for {path}")
            location = (f"{coat['group']}/{coat['archive']}.paz", coat["offset"], coat["packed"])
            if coat_path not in coats:
                packed, decoded = read_prefab(coat)
                if len(packed) != location[2] or not packed or not decoded:
                    raise ValueError(f"Incomplete coat resource for {coat_path}")
                coats[coat_path] = dict(archive=location[0], offset=location[1], size=location[2],
                                        packed_sha256=digest(packed), prefab_size=len(decoded), prefab_sha256=digest(decoded),
                                        meshes=coat_mesh_paths(decoded))
            known = coats[coat_path]
            if location != (known["archive"], known["offset"], known["size"]):
                raise ValueError(f"Conflicting coat archive identity for {coat_path}")
            filename = "PywelClimateRuntimeCache/" + digest(path.encode("ascii") + b"\0" + xml) + ".bin"
            if filename in outfits:
                raise ValueError(f"Duplicate Winter assignment for {path}")
            outfits[filename] = dict(look=path, source=donor, coat=coat_path, size=len(xml),
                                     sha256=row["variant_sha256"])
    expected = {(donor, path) for donor, entry in donors.items() for path in entry["outfits"]}
    actual = {(row["source"], row["look"]) for row in outfits.values()}
    if len(outfits) != len(actual) or actual != expected or len({p for _, p in actual}) != len(actual):
        raise ValueError("Winter assignments and qualified per-look watches differ")
    return dict(archive_indexes=index["indexes"], coats=coats, outfits=outfits,
                retained_sources=sorted(d for d, entry in donors.items() if entry["previously_learned"]))


@dataclass(frozen=True)
class CompletedRead:
    # A game session and one outfit-load generation shared with its dependency.
    # Startup cache validation, unrelated reads and unknown parents have load=None.
    load: tuple[str, int] | None
    file: str
    offset: int
    data: bytes
    succeeded: bool


def matched_winter_source(index, appearance, coat):
    """Attribute two correlated full transfers. A missing match has no negative meaning."""
    if (not appearance.succeeded or not coat.succeeded or appearance.load is None
            or appearance.load != coat.load or appearance.offset != 0):
        return None
    outfit = index["outfits"].get(appearance.file)
    if not outfit or len(appearance.data) != outfit["size"] or digest(appearance.data) != outfit["sha256"]:
        return None
    expected = index["coats"][outfit["coat"]]
    if coat.file == outfit["coat"]:
        offset, size, hashed = 0, expected["prefab_size"], expected["prefab_sha256"]
    elif coat.file == expected["archive"]:
        offset, size, hashed = expected["offset"], expected["size"], expected["packed_sha256"]
    else:
        return None
    if coat.offset == offset and len(coat.data) == size and digest(coat.data) == hashed:
        return outfit["source"]
    return None

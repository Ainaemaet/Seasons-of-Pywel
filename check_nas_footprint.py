"""Offline topology check for one pinned Nas River placement.

Pass the locally extracted PAM, PAMI and sector. The executable is never
loaded. No extracted assets or generated geometry are written.
"""
from collections import Counter
from hashlib import sha256
from math import hypot, sqrt
from struct import unpack_from
from xml.etree import ElementTree

PAM_SHA256 = "d4de291a0a2ce87fbce2e6d3e6c89e63c37b45483dcc5bbd9795ad024eb03241"
PAMI_SHA256 = "39bad53e5d89c1787637ae474d908392d2d3dcec538dbe0154ec2d56e9e124f3"
SECTOR_SHA256 = "81222c0db61008f9e5e6756b2a09a35d166ef6a2044bb0dd4d4a91a39819e19a"
PLACEMENT_UUID = "8b87a35554006f7a0400000000000000"
PAM_PATH = "leveldata/hda/hda_55a3878b7a6f005440.pam"
# Float32 at the pinned executable's normalizer constant, RVA 0x6141adc.
POSITION_SCALE = 1.5259021893143654e-05


def require(condition, message):
    if not condition:
        raise ValueError(message)


def polygon_edges(points):
    return zip(points, points[1:] + points[:1])


def shoreline_rings(vertices, indices):
    directed = Counter()
    for start in range(0, len(indices), 3):
        triangle = [vertices[index] for index in indices[start:start + 3]]
        directed.update((a, b) for a, b in polygon_edges(triangle) if a != b)

    # Work on packed integer coordinates. Opposing edges cancel even when
    # a vertex is stored twice. The remaining winding is the sum of the
    # projected triangle windings, so nonzero winding proves coverage.
    successors = {}
    predecessors = set()
    for (a, b), count in directed.items():
        excess = count - directed[b, a]
        if excess > 0:
            require(excess == 1 and a not in successors and b not in predecessors,
                    "ambiguous projected boundary")
            successors[a] = b
            predecessors.add(b)
    require(successors and successors.keys() == predecessors, "open shoreline")

    rings = []
    while successors:
        start = point = next(iter(successors))
        ring = []
        while point in successors:
            ring.append(point)
            point = successors.pop(point)
        require(point == start and len(ring) >= 3, "invalid boundary loop")
        rings.append(ring)
    return rings


def winding_and_clearance(rings, x, z):
    winding = 0
    clearance = float("inf")
    for ring in rings:
        for (ax, az), (bx, bz) in polygon_edges(ring):
            dx, dz = bx - ax, bz - az
            px, pz = x - ax, z - az
            side = dx * pz - dz * px
            if az <= z < bz and side > 0:
                winding += 1
            if bz <= z < az and side < 0:
                winding -= 1
            t = max(0.0, min(1.0, (dx * px + dz * pz) / (dx * dx + dz * dz)))
            clearance = min(clearance, hypot(px - t * dx, pz - t * dz))
    return winding, clearance


def audit_nas_footprint(pam, pami, sector):
    for data, expected in ((pam, PAM_SHA256), (pami, PAMI_SHA256), (sector, SECTOR_SHA256)):
        require(sha256(data).hexdigest() == expected, "unrecognized Nas River input")

    placement = sector[0x845a0:0x845b0].hex()
    uid = unpack_from("<I", sector, 0x8459c)[0]
    scale_rotation = unpack_from("<7f", sector, 0x84548)
    origin = unpack_from("<3f", sector, 0x84564)
    require(placement == PLACEMENT_UUID and uid == 395523 and scale_rotation == (1, 1, 1, 0, 0, 0, 1),
            "unsupported placement transform")
    require(sector.count((PAM_PATH + "i").encode("ascii")) == 1, "ambiguous sector path")

    instance = ElementTree.fromstring(pami)
    require(instance.find("StaticMesh").attrib["Path"] == PAM_PATH, "different surface mesh")
    expected_materials = {"shader": "Water", "watervolume": "WaterVolume"}
    materials = {m.attrib["PrimitiveName"]: m.find("Common").attrib["MaterialName"]
                 for m in instance.findall("./MaterialData/Material")}
    require(materials == expected_materials, "unexpected primitive material")

    start, size, packed_size = unpack_from("<3I", pam, 0x3c)
    require(pam[:4] == b"PAR " and packed_size == 0 and start + size + 12 == len(pam),
            "unexpected mesh section")
    counts = {}
    for offset in (0x410, 0x628):
        name = pam[offset + 0x110:offset + 0x130].split(b"\0", 1)[0].decode("ascii")
        counts[name] = unpack_from("<2I", pam, offset)
    require(list(counts) == list(expected_materials), "unexpected primitive order")
    index_start = start + 20 * sum(v for v, _ in counts.values())
    require(index_start + 2 * sum(i for _, i in counts.values()) == start + size, "incomplete streams")

    vertices_by_primitive = {}
    indices_by_primitive = {}
    offsets = {}
    vertex_at, index_at = start, index_start
    for name, (vertex_count, index_count) in counts.items():
        indices = unpack_from(f"<{index_count}H", pam, index_at)
        require(index_count % 3 == 0 and set(indices) == set(range(vertex_count)),
                "indices do not match their own primitive")
        vertices_by_primitive[name] = [unpack_from("<3H", pam, vertex_at + 20 * i)
                                       for i in range(vertex_count)]
        indices_by_primitive[name] = indices
        offsets[name] = {"vertices": vertex_at, "indices": index_at}
        vertex_at += 20 * vertex_count
        index_at += 2 * index_count

    surface = vertices_by_primitive["shader"]
    heights = {y for _, y, _ in surface}
    require(heights == {65534} and len({y for _, y, _ in vertices_by_primitive["watervolume"]}) > 1,
            "surface and volume could not be distinguished")
    rings = shoreline_rings([(x, z) for x, _, z in surface], indices_by_primitive["shader"])
    require(sorted(map(len, rings)) == [3, 166], "unexpected projected contour")
    lower = unpack_from("<3f", pam, 0x14)
    upper = unpack_from("<3f", pam, 0x20)
    minimum = tuple(o + bound for o, bound in zip(origin, lower))
    scale = tuple((high - low) * POSITION_SCALE for low, high in zip(lower, upper))
    world_rings = [[(minimum[0] + x * scale[0], minimum[2] + z * scale[2])
                    for x, z in ring] for ring in rings]

    # A 9-unit half-width square fits inside the proved coverage disc and
    # encloses every allowed opening at this offline witness center.
    center = (-10141.0, -4437.0)
    half_width = 9.0
    winding, clearance = winding_and_clearance(world_rings, *center)
    require(winding != 0 and clearance > sqrt(2) * half_width + 0.01, "witness square crosses the shoreline")
    inner, = (ring for ring in world_rings if len(ring) == 3)
    inner_point = tuple(sum(p[axis] for p in inner) / 3 for axis in range(2))
    require(winding_and_clearance(world_rings, *inner_point)[0] == 0, "unexpected inner contour winding")

    return {
        "uid": uid, "uuid": placement, "origin_xyz": origin,
        "primitives": {name: {**offsets[name], "counts": counts[name]} for name in counts},
        "surface_plane_y": minimum[1] + 65534 * scale[1],
        "contour_lengths": sorted(map(len, rings)),
        "inner_contour_excluded_xz": inner_point,
        "authored_witness_xz": center,
        "witness_clearance_world_units": clearance,
        "witness_cell_half_width": half_width,
    }


if __name__ == "__main__":
    from argparse import ArgumentParser
    from json import dumps
    from pathlib import Path

    parser = ArgumentParser(description=__doc__)
    for argument in ("pam", "pami", "sector"):
        parser.add_argument(argument, type=Path)
    inputs = parser.parse_args()
    result = audit_nas_footprint(*(p.read_bytes() for p in (inputs.pam, inputs.pami, inputs.sector)))
    print(dumps(result, indent=2))

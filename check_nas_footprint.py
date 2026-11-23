"""Offline topology check for one pinned Nas River placement.

Pass the locally extracted PAM, PAMI and sector, and optionally the HKX and actor positions.
The executable is never loaded. No extracted assets or generated geometry are written.
"""
from collections import Counter
from hashlib import sha256
from itertools import product
from math import frexp, hypot, isfinite, ldexp, sqrt
from struct import unpack_from
from xml.etree import ElementTree

PAM_SHA256 = "d4de291a0a2ce87fbce2e6d3e6c89e63c37b45483dcc5bbd9795ad024eb03241"
PAMI_SHA256 = "39bad53e5d89c1787637ae474d908392d2d3dcec538dbe0154ec2d56e9e124f3"
SECTOR_SHA256 = "81222c0db61008f9e5e6756b2a09a35d166ef6a2044bb0dd4d4a91a39819e19a"
SHIPYARD_SECTOR_SHA256 = "86f33d43f6a285a17d15f22dc779e438642f190f1e2790ab285d0ee8bb576f37"
HKX_SHA256 = "6aee30542d887527f704cab18b257cccfca80e2a0a7047c8f0ae6cd177276ba6"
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


def audit_nas_footprint(pam, pami, sector, *, actor_positions=()):
    require(sha256(sector).hexdigest() in (SECTOR_SHA256, SHIPYARD_SECTOR_SHA256), "unrecognized Nas River input")
    placement = sector[0x845a0:0x845b0].hex()
    uid = unpack_from("<I", sector, 0x8459c)[0]
    scale_rotation = unpack_from("<7f", sector, 0x84548)
    origin = unpack_from("<3f", sector, 0x84564)
    require(placement == PLACEMENT_UUID and uid == 395523 and scale_rotation == (1, 1, 1, 0, 0, 0, 1),
            "unsupported placement transform")
    require(sector.count((PAM_PATH + "i").encode("ascii")) == 1, "ambiguous sector path")
    actor_positions = tuple(actor_positions)
    report = audit_nas_surface(pam, pami, origin, shore_samples=actor_positions)
    if actor_positions:
        level = report["surface_plane_y"]
        actors = report.pop("shore_samples")
        for sample, xyz in zip(actors, actor_positions):
            x, y, z = xyz
            # At this placement half a binary32 coordinate step on each axis
            # is enough to cross the tiny interior shoreline. Preserve exact
            # winding separately from the more conservative gait qualifier.
            radius = hypot(ldexp(1.0, frexp(x)[1] - 25), ldexp(1.0, frexp(z)[1] - 25))
            sample.update(xyz=xyz, shore_rounding_radius=radius, inside_shore_and_height_band=(
                sample["over_surface"] and sample["shore_distance"] > radius
                and level - 0.5 <= y <= level + 4.0))  # retained IceStandableAt height limits
        report["actor_samples"] = actors
    return {"uid": uid, "uuid": placement, **report}


def audit_nas_surface(pam, pami, origin, *, shore_samples=()):
    """Measure the known Nas mesh at its separately verified unrotated, unit-scale placement."""
    for data, expected in ((pam, PAM_SHA256), (pami, PAMI_SHA256)):
        require(sha256(data).hexdigest() == expected, "unrecognized Nas River input")
    require(len(origin) == 3 and all(isfinite(v) for v in origin), "invalid Nas placement")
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

    report = {
        "origin_xyz": origin,
        "primitives": {name: {**offsets[name], "counts": counts[name]} for name in counts},
        "surface_plane_y": minimum[1] + 65534 * scale[1],
        "contour_lengths": sorted(map(len, rings)),
        "inner_contour_excluded_xz": inner_point,
        "authored_witness_xz": center,
        "witness_clearance_world_units": clearance,
        "witness_cell_half_width": half_width,
    }
    if shore_samples:
        samples = []
        for x, y, z in shore_samples:
            require(all(isfinite(v) for v in (x, y, z)), "non-finite shore sample")
            winding, clearance = winding_and_clearance(world_rings, x, z)
            samples.append({"over_surface": winding != 0, "shore_distance": clearance,
                            "above_surface": y - report["surface_plane_y"]})
        report["shore_samples"] = samples
    return report


def hull_vertical_span(planes, x, z, low, high):
    """Intersect a vertical line with a convex child's local half-spaces."""
    for a, b, c, d in planes:
        fixed = a * x + c * z + d
        if b > 0:
            high = min(high, -fixed / b)
        elif b < 0:
            low = max(low, -fixed / b)
        elif fixed > 0:
            return None
        if low > high:
            return None
    return low, high


def audit_nas_collision(hkx, render):
    require(sha256(hkx).hexdigest() == HKX_SHA256, "unrecognized Nas River physics asset")

    # This is a check of one exact TAG0 file, with no general HKX decoder.
    def section(offset, tag, end):
        length = unpack_from(">I", hkx, offset)[0] & 0x3fffffff
        require(hkx[offset + 4:offset + 8] == tag and offset + length == end, "unexpected HKX section")
        return offset + 8

    section(0, b"TAG0", len(hkx))
    sdk = section(8, b"SDKV", 24)
    require(hkx[sdk:24] == b"20240200", "unexpected HKX SDK")
    data = section(24, b"DATA", 12848)
    section(12848, b"TYPE", 13396)
    index = section(13396, b"INDX", len(hkx))
    entries = section(index, b"ITEM", 15104)
    items = [unpack_from("<3I", hkx, offset) for offset in range(entries, 15104, 12)]
    by_offset = {data + offset: (kind, count) for kind, offset, count in items if kind}
    next_offset = dict(zip(sorted(by_offset), sorted(by_offset)[1:] + [12848]))

    def relative_item(field, kind, count, stride, link_format):
        target = field + unpack_from(link_format, hkx, field)[0]
        require(by_offset.get(target) == (kind, count) and target + count * stride <= next_offset[target],
                "shape link disagrees with the item table")
        return target

    kind, offset, count = items[3]
    require((kind, count) == (0x10000005, 1), "missing compound shape")
    compound = data + offset
    children = unpack_from("<I", hkx, compound + 0x40)[0]
    require(children == 15, "unexpected shape instance count")
    instances = relative_item(compound + 0x38, 0x20000006, children, 64, "<q")

    def plane_value(plane, point):
        a, b, c, d = plane
        x, y, z = point
        return a * x + b * y + c * z + d

    def array(shape, field, kind, format, stride):
        count = unpack_from("<I", hkx, shape + field + 4)[0]
        require(count > 0, "empty convex shape array")
        start = relative_item(shape + field, kind, count, stride, "<i")
        return [unpack_from(format, hkx, start + i * stride) for i in range(count)]

    ox, oy, oz = render["origin_xyz"]
    x, z = render["authored_witness_xz"]
    half_width = render["witness_cell_half_width"]
    covered = []
    samples = render.get("actor_samples", ())
    columns = [[] for _ in samples]
    for child in range(children):
        instance = instances + child * 64
        shape = relative_item(instance + 0x30, 0x10000009, 1, 0x48, "<q")
        require(shape == data + items[6 + child][1], "unexpected child shape order")
        # Named fields in the pinned runtime type descriptor at RVA 0x6ce6250.
        rotation = unpack_from("<4f", hkx, instance)
        translation = unpack_from("<3f", hkx, instance + 0x10)
        leaf_flags = unpack_from("<I", hkx, instance + 0x1c)[0]
        scale = unpack_from("<3f", hkx, instance + 0x20)
        require(rotation == (0, 0, 0, 1) and translation == (0, 0, 0) and scale == (1, 1, 1),
                "nonidentity serialized child transform")
        require(leaf_flags & 1 == 0, "child would be skipped by the native compound walk")
        points = array(shape, 0x38, 0x2000000b, "<3f", 12)
        planes = array(shape, 0x40, 0x2000000c, "<4f", 16)
        require(all(isfinite(v) for row in points + planes for v in row), "nonfinite hull data")
        require(all(abs(sum(v * v for v in plane[:3]) - 1) < 0.00001
                    and abs(max(plane_value(plane, point) for point in points)) < 0.00002
                    for plane in planes), "convex planes do not support the linked points")

        low, high = min(p[1] for p in points), max(p[1] for p in points)
        require((0, 1, 0, -high) in planes and (0, -1, 0, low) in planes,
                "vertical planes disagree with stored point extrema")
        for sample, column in zip(samples, columns):
            actor_x, _, actor_z = sample["xyz"]
            span = hull_vertical_span(planes, actor_x - ox, actor_z - oz, low, high)
            if span is not None:
                column.append({"child": child, "bottom_y": oy + span[0], "top_y": oy + span[1]})

        # The serialized child transform is identity. Use the authored
        # scene origin for this projection. The live body pose may differ.
        # A linear half-space reaches its maximum at one of the box corners.
        corners = list(product((x - ox - half_width, x - ox + half_width), (low, high),
                               (z - oz - half_width, z - oz + half_width)))
        side_planes = [plane for plane in planes if plane[0] or plane[2]]
        require(side_planes, "convex shape has no side planes")
        clearance = -max(plane_value(plane, point) for plane in side_planes for point in corners)
        if clearance > 0.01:
            covered.append((child, low, high, clearance))

    require(len(covered) == 1, "expected one child covering the offline witness square")
    child, low, high, clearance = covered[0]
    report = {
        "shape_instances": children,
        "covering_child": child,
        "stored_local_y": (low, high),
        "serialized_child_transform": "identity",
        "authored_pose_projection_world_y": (oy + low, oy + high),
        "witness_side_plane_clearance_world_units": clearance,
        "render_plane_minus_projected_shape_top": render["surface_plane_y"] - (oy + high),
        "scope": "Serialized shape and authored scene pose. The live body pose, loaded shape and fluid height are unverified.",
    }
    if samples:
        report["actor_columns"] = [
            {"xyz": sample["xyz"], "hulls": column,
             "projected_top_y": max((hit["top_y"] for hit in column), default=None)}
            for sample, column in zip(samples, columns)]
    return report


if __name__ == "__main__":
    from argparse import ArgumentParser
    from json import dumps
    from pathlib import Path

    parser = ArgumentParser(description=__doc__)
    for argument in ("pam", "pami", "sector"):
        parser.add_argument(argument, type=Path)
    parser.add_argument("--hkx", type=Path)
    parser.add_argument("--actor", nargs=3, action="append", type=float, metavar=("X", "Y", "Z"),
                        help="sample the authored surface and optional collision column at this actor position")
    inputs = parser.parse_args()
    result = audit_nas_footprint(*(p.read_bytes() for p in (inputs.pam, inputs.pami, inputs.sector)),
                                 actor_positions=inputs.actor or ())
    if inputs.hkx:
        result["source_collision"] = audit_nas_collision(inputs.hkx.read_bytes(), result)
    print(dumps(result, indent=2))

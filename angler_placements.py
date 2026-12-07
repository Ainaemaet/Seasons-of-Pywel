"""Resolve retained Nas fishing-bank positions to current game action-point keys."""
import math
import struct


SECTOR_PREFIX = "LevelActionPoint_Sector_m10_m05_OperationAction_Fishing_"
FISHING_PREFAB = "/object/levelactionpoint/levelactionpoint_operationaction_fishing.prefab"


def _sector_fishing_rows(header, body):
    if len(header) < 2:
        raise ValueError("Missing action-point directory")
    count, = struct.unpack_from("<H", header)
    if not count or len(header) != 2 + 8 * count:
        raise ValueError("Invalid action-point directory length")
    rows = list(struct.iter_unpack("<II", header[2:]))
    if rows[0][1] != 0 or len({key for key, _ in rows}) != count:
        raise ValueError("Invalid action-point directory keys or origin")

    result = {}
    prefix = SECTOR_PREFIX.encode("ascii")
    for index, (key, start) in enumerate(rows):
        end = rows[index + 1][1] if index + 1 < count else len(body)
        if not start + 8 <= end <= len(body):
            raise ValueError("Invalid action-point row extent")
        size, = struct.unpack_from("<I", body, start)
        tail = start + 4 + size
        if tail + 4 > end or struct.unpack_from("<I", body, tail)[0] != key:
            raise ValueError("Action-point body disagrees with its directory")
        name = body[start + 4:tail]
        if name.startswith(prefix):
            suffix = name[len(prefix):].split(b",")
            if len(suffix) != 4 or any(not n.isdigit() or len(n) > 10 for n in suffix):
                raise ValueError("Invalid fishing placement UUID")
            words = tuple(map(int, suffix))
            if max(words) > 0xffffffff:
                raise ValueError("Invalid fishing placement UUID word")
            uuid = struct.pack("<4I", *words).hex()
            if uuid in result:
                raise ValueError("Multiple fishing rows claim one placement")
            result[uuid] = key
    return result


def resolve_nas_fishing_banks(header, body, sector, decoder, retained_positions):
    """Return unique indexed placements at the previously verified bank coordinates.

    Current table rows identify placements by UUID. The matching sector supplies
    the world transforms. A changed or ambiguous bank needs a new map.
    """
    expected = [tuple(p) for p in retained_positions]
    positions = set(expected)
    if not expected or len(positions) != len(expected) or any(
            len(p) != 3 or not all(math.isfinite(v) for v in p) for p in expected):
        raise ValueError("Invalid retained bank positions")

    keys = _sector_fishing_rows(header, body)
    level = decoder.Level(sector)
    banks = {}
    # The directory names the target prefab's placements. Read its top-level
    # instances only. Other scene classes may have different record layouts.
    for obj in level.objects:
        if obj.name != FISHING_PREFAB:
            continue
        uuid = obj.get("_sceneObjectUuid")
        transform = obj.get("_worldTransform")
        if obj.get("_error") or uuid not in keys or not transform:
            raise ValueError("Unmatched current fishing placement")
        key = keys.pop(uuid)
        xyz = tuple(transform["pos"])
        if len(xyz) != 3 or not all(math.isfinite(v) for v in xyz):
            raise ValueError("Invalid current fishing position")
        if xyz in positions:
            if xyz in banks:
                raise ValueError("Ambiguous retained bank position")
            banks[xyz] = {"action_point_key": key, "placement_uuid": uuid, "position": xyz}
    if keys or banks.keys() != positions:
        raise ValueError("Incomplete fishing placement match")
    return [banks[xyz] for xyz in expected]

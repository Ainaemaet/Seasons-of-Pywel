"""Read current field bounds and compile settlement depth allowances in CPU climate order."""
from collections.abc import Iterable
from math import isfinite
from struct import Struct


SIDE = 512
WORLD = 1000000
_U32 = Struct('<I')
_BOUNDS = Struct('<6fIB')


def field_bounds(data: bytes, world: int = WORLD) -> list[tuple[str, tuple[float, ...]]]:
    """Read one world's finite, ordered boxes from a decoded fieldlevelnametable misc file."""
    offset = 0

    def take(size: int) -> int:
        nonlocal offset
        start = offset
        offset += size
        if offset > len(data):
            raise ValueError('Truncated field-name table')
        return start

    def integer() -> int:
        return _U32.unpack_from(data, take(4))[0]

    def name() -> str:
        size = integer()
        if not size:
            raise ValueError('Empty field name')
        start = take(size)
        return data[start:start + size].decode('utf-8')

    found = []
    worlds = set()
    for _ in range(integer()):
        key = integer()
        if key in worlds:
            raise ValueError('Repeated world in field-name table')
        worlds.add(key)
        for _ in range(integer()):
            label = name()
            box = _BOUNDS.unpack_from(data, take(_BOUNDS.size))[:6]
            for _ in range(integer()):
                name()  # Parent field names follow each bounding box.
            if key == world and all(isfinite(v) for v in box) and all(a <= b for a, b in zip(box[:3], box[3:])):
                found.append((label, tuple(box)))
    if offset != len(data) or world not in worlds:
        raise ValueError('Unexpected field-name table or world')
    return found


def settlement_caps(boxes: Iterable[tuple[float, float, float, float]],
                    disputed: Iterable[tuple[float, float, float, float]] = ()) -> bytes:
    """Return 0..100 depth limits, or 255 where disputed bounds could affect depth.

    Ground cover is independent of settlement limits. Consumers retain the
    native presentation wherever the applicable rule is unknown.
    """
    caps = bytearray([100]) * (SIDE * SIDE)

    def cell(value: float) -> int:
        q = value / 80
        # The native CPU sampler subtracts one before truncating negative quotients.
        return min(SIDE - 1, max(0, SIDE // 2 + int(q - 1 if q < 0 else q)))

    for x0, z0, x1, z1 in boxes:
        if not all(map(isfinite, (x0, z0, x1, z1))) or x0 > x1 or z0 > z1:
            raise ValueError('Invalid settlement bounds')
        half = SIDE * 40
        if x1 < -half or z1 < -half or x0 >= half or z0 >= half:
            continue
        left, bottom, right, top = map(cell, (x0, z0, x1, z1))
        # Draw the three Chebyshev-distance rings and keep the most restrictive
        # cap where settlements meet. Rows run from south to north.
        for radius in (3, 2, 1, 0):
            level = radius * 25
            start = max(0, left - radius)
            stop = min(SIDE, right + radius + 1)
            for row in range(max(0, bottom - radius), min(SIDE, top + radius + 1)):
                a, b = row * SIDE + start, row * SIDE + stop
                caps[a:b] = bytes(min(level, current) for current in caps[a:b])
    uncertain = tuple(disputed)
    if uncertain:
        possible = settlement_caps(uncertain)
        for i, level in enumerate(possible):
            if level < caps[i]:
                caps[i] = 255  # The two possible maps disagree at this texel.
    return bytes(caps)

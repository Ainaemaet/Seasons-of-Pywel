"""Build regional wind membership from verified world bounds, elevations and settlements."""
from math import isfinite
from struct import iter_unpack

from snow_regions import SIDE


PROVINCES = ('Hernand', 'Pailune', 'Demeniss', 'Delesyia', 'Crimson Desert')
MOUNTAIN, DESERT, SETTLEMENT = 8, 16, 32


def wind_regions(place_rows: str, terrain: bytes, settlement_depth: bytes) -> bytes:
    """Return one byte per climate cell, in south-first CPU order."""
    count = SIDE * SIDE
    if len(terrain) != 2 * count or len(settlement_depth) != count:
        raise ValueError('Regional wind requires a complete terrain and settlement map')
    bounds = {}
    for line in place_rows.splitlines():
        if not line or line.startswith('#'):
            continue
        kind, name, *coords = line.split('|')
        if kind not in ('province', 'desert') or name not in PROVINCES:
            continue
        x0, z0, x1, z1 = map(float, coords)
        if name in bounds or not all(map(isfinite, (x0, z0, x1, z1))) or x0 > x1 or z0 > z1:
            raise ValueError('Invalid province bounds')
        bounds[name] = (x0, z0, x1, z1)
    if set(bounds) != set(PROVINCES):
        raise ValueError('Regional wind requires all five province bounds')

    def distance(box, x, z):
        x0, z0, x1, z1 = box
        dx = max(x0 - x, x - x1, 0)
        dz = max(z0 - z, z - z1, 0)
        return dx * dx + dz * dz

    # Province ties retain the established order. A desert rule takes effect
    # inside the admitted desert bounds, independently of the nearest province.
    boxes = [bounds[name] for name in PROVINCES]
    output = bytearray(count)
    for cell, (height,) in enumerate(iter_unpack('<H', terrain)):
        col, row = cell % SIDE, cell // SIDE
        x, z = (col - (SIDE - 1) / 2) * 80, (row - (SIDE - 1) / 2) * 80
        distances = [distance(box, x, z) for box in boxes]
        membership = distances.index(min(distances)) + 1
        if height * 2.5 >= 1100:
            membership |= MOUNTAIN
        if distances[-1] == 0:
            membership |= DESERT
        if settlement_depth[cell] == 0:
            membership |= SETTLEMENT
        output[cell] = membership
    return bytes(output)

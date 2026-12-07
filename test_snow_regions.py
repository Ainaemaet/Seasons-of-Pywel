import struct
import unittest

from snow_regions import SIDE, field_bounds, settlement_caps


def text(value):
    return struct.pack('<I', len(value)) + value


def row(label, box, parents=()):
    return text(label) + struct.pack('<6fIBI', *box, 3, 0, len(parents)) + b''.join(map(text, parents))


class RegionalBoundsTest(unittest.TestCase):
    def test_records_and_world_separation(self):
        valid = (-80, 10, -100, 0, 15, -10)
        empty = (1, 1, 1, -1, -1, -1)
        data = (struct.pack('<3I', 2, 1000000, 2) + row(b'Farm', valid, (b'rootlevel',))
                + row(b'Empty', empty) + struct.pack('<2I', 1000121, 1) + row(b'Test', valid))
        self.assertEqual(field_bounds(data), [('Farm', valid)])
        for damaged in (data[:-1], data + b'X', data.replace(struct.pack('<I', 1000121), struct.pack('<I', 1000000))):
            with self.assertRaises(ValueError):
                field_bounds(damaged)

    def test_native_axes_and_overlapping_caps(self):
        def at(column, z):
            return caps[(256 + z) * SIDE + 256 + column]

        caps = settlement_caps([(-80, -1, -80, -1), (0, -1, 0, -1)])
        self.assertEqual([at(i, -1) for i in range(-2, 5)], [0, 25, 0, 25, 50, 75, 100])
        self.assertEqual(at(3, 2), 75)
        self.assertEqual(at(0, -5), 100)
        caps = settlement_caps([(0, 0, 0, 0)], [(80, 0, 80, 0)])
        self.assertEqual([at(i, 0) for i in (-1, 0, 1, 4, 5)], [25, 0, 255, 255, 100])
        self.assertEqual(settlement_caps([(30000, 0, 40000, 40)]), bytes([100]) * SIDE**2)

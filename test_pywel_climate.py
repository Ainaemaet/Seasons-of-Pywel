from io import BytesIO
from pathlib import Path
from struct import pack_into
import tempfile
import unittest
from zipfile import ZipFile

from pywel_climate import (
    cool_rectangle, dmm_probe_zip, read_native_climate, shift_rectangle, startup_comparison_zip,
    world_probe_rectangle, write_new_file,
)


def sample(temperature: int = 200) -> bytes:
    header = bytearray(128)
    header[:4] = b'DDS '
    pack_into('<7I', header, 4, 124, 0x2100F, 512, 512, 2048, 1, 1)
    pack_into('<9I', header, 76, 32, 0x41, 0, 32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000, 0x1000)
    return bytes(header) + bytes((temperature, 91, 62, 201)) * (512 * 512)


class ClimateTests(unittest.TestCase):
    def test_cooling_changes_only_first_byte_in_rectangle(self):
        original = sample()
        winter, changed = cool_rectangle(original, (510, 5, 512, 7), 10)
        expected = bytearray(original)
        for x, y in ((510, 5), (511, 5), (510, 6), (511, 6)):
            expected[128 + 4 * (y * 512 + x)] = 174
        self.assertEqual(winter, expected)
        self.assertEqual(changed, 4)

    def test_clamps_cold_bytes_at_zero(self):
        winter, changed = cool_rectangle(sample(5), (0, 0, 1, 1), 25)
        self.assertEqual(winter[128:132], bytes((0, 91, 62, 201)))
        self.assertEqual(changed, 1)

    def test_signed_shift_preserves_other_channels_and_clamps_warm_bytes(self):
        original = sample(250)
        summer, changed = shift_rectangle(original, (0, 0, 1, 1), 4)
        self.assertEqual(summer, original[:128] + bytes((255,)) + original[129:])
        self.assertEqual(changed, 1)
        saturated = sample(255)
        self.assertEqual(shift_rectangle(saturated, (0, 0, 1, 1), 4), (saturated, 0))

    def test_fractional_shift_rounds_away_from_zero_at_half_byte(self):
        original = sample(100)
        for shift, expected in ((10, 126), (-10, 74), (1.5, 104), (-1.5, 96)):
            with self.subTest(shift=shift):
                candidate, changed = shift_rectangle(original, (0, 0, 1, 1), shift)
                self.assertEqual(candidate[128:132], bytes((expected, 91, 62, 201)))
                self.assertEqual(changed, 1)

    def test_invalid_shifts_are_rejected(self):
        original = sample()
        for shift in (float('inf'), float('nan'), -100.1, 100.1):
            with self.subTest(shift=shift), self.assertRaises(ValueError):
                shift_rectangle(original, (0, 0, 1, 1), shift)

    def test_noop_preserves_exact_input(self):
        original = sample()
        self.assertEqual(cool_rectangle(original, (0, 0, 512, 512), 0), (original, 0))

    def test_bad_inputs_are_rejected(self):
        original = sample()
        for rect in ((-1, 0, 10, 10), (0, 0, 513, 1), (1, 1, 1, 2), (0, 20, 1, 10)):
            with self.subTest(rect=rect), self.assertRaises(ValueError):
                cool_rectangle(original, rect, 10)
        with self.assertRaises(ValueError):
            cool_rectangle(original, (0, 0, 1, 1), -1)
        with self.assertRaises(ValueError):
            cool_rectangle(original[:-1], (0, 0, 1, 1), 10)
        wrong_format = bytearray(original)
        pack_into('<I', wrong_format, 92, 0xFF0000)
        pack_into('<I', wrong_format, 100, 0xFF)
        with self.assertRaises(ValueError):
            cool_rectangle(wrong_format, (0, 0, 1, 1), 10)

    def test_unknown_index_refuses_before_archive_read(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = Path(tmp)
            (game / '0002').mkdir()
            (game / '0002' / '0.pamt').write_bytes(bytes(7530))
            with self.assertRaisesRegex(ValueError, 'Unrecognized climate archive index'):
                read_native_climate(game)

    def test_world_probe_covers_the_marked_nas_river_bank(self):
        self.assertEqual(world_probe_rectangle(-10141, -4437), (125, 307, 134, 316))

    def test_world_probe_uses_native_negative_boundary_and_flipped_rows(self):
        self.assertEqual(world_probe_rectangle(0, 0), (252, 251, 261, 260))
        self.assertEqual(world_probe_rectangle(-80, -80), (250, 253, 259, 262))
        self.assertEqual(world_probe_rectangle(80, 80), (253, 250, 262, 259))

    def test_world_probe_rejects_outside_edges_and_nonfinite_values(self):
        for point in ((20480, 0), (0, -20480), (float('nan'), 0), (0, float('inf'))):
            with self.subTest(point=point), self.assertRaises(ValueError):
                world_probe_rectangle(*point)

    def test_probe_packages_exact_group_and_bytes(self):
        winter, _ = cool_rectangle(sample(), (32, 44, 98, 56), 22)
        data = dmm_probe_zip(winter)
        self.assertEqual(data, dmm_probe_zip(winter))
        with ZipFile(BytesIO(data)) as archive:
            name = '0002/texture/climate_texture_1.dds'
            self.assertEqual(archive.namelist(), [name])
            self.assertEqual(archive.read(name), winter)

    def test_comparison_requires_an_observable_texture_change(self):
        with self.assertRaisesRegex(ValueError, 'changes no texels'):
            startup_comparison_zip(sample(0), (0, 0, 1, 1), -24, 91)

    def test_output_is_exclusive(self):
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / 'winter.dds'
            write_new_file(output, b'first')
            with self.assertRaises(FileExistsError):
                write_new_file(output, b'new')
            self.assertEqual(output.read_bytes(), b'first')


if __name__ == '__main__':
    unittest.main()

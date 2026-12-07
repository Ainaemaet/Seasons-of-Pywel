from io import BytesIO
import json
from pathlib import Path
from struct import pack_into
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from lz4.block import compress

from check_dmm_probe import (
    GAME_EXE_SHA, RUNTIME_SHA, climate_source, read_comparison_probe, verify_mount, verify_served_bytes,
)
from pywel_climate import COMPARISON_RECEIPT, dmm_probe_zip, digest, shift_rectangle, startup_comparison_zip
from test_pywel_climate import sample


PAVER = bytes.fromhex('0200040008000100000006000000646c635f303107000000973ad5e4')
EXE_BYTES = 326872984
SOURCE = r'H:\test\Pywel\climate_texture_1.dds'
BASE = 'texture/climate_texture_1.dds'
TERRAIN = 'leveldata/rootlevel/terrain/global/climate_texture_1.dds'


def manifest(*rows):
    lines = ['# Test manifest', '', 'dmm-runtime\t1', f'build\t{PAVER.hex()}\t{EXE_BYTES}']
    lines.extend(f'file\t{target}\t{source}' for target, source in rows)
    return ('\r\n'.join(lines) + '\r\n').encode()


class MountedProbeTests(unittest.TestCase):
    def test_exact_base_route_with_runtime_normalization(self):
        data = manifest((r'\Texture\Climate_Texture_1.dds', SOURCE), ('other.dds', r'Q:\other.dds'))
        self.assertEqual(climate_source(data, PAVER, EXE_BYTES), SOURCE)

    def test_alias_missing_and_duplicate_climate_rows_refused(self):
        for rows in ((), ((TERRAIN, SOURCE),), ((f'0002/{BASE}', SOURCE),),
                     ((BASE, SOURCE), (TERRAIN, SOURCE)), ((BASE, SOURCE), (BASE, SOURCE))):
            with self.subTest(rows=rows), self.assertRaisesRegex(ValueError, 'exactly one climate row'):
                climate_source(manifest(*rows), PAVER, EXE_BYTES)

    def test_stale_build_and_unknown_version_refused(self):
        data = manifest((BASE, SOURCE))
        with self.assertRaisesRegex(ValueError, 'build stamp'):
            climate_source(data, PAVER + b'\0', EXE_BYTES)
        with self.assertRaisesRegex(ValueError, 'build stamp'):
            climate_source(data, PAVER, EXE_BYTES + 1)
        with self.assertRaisesRegex(ValueError, 'manifest version'):
            climate_source(data.replace(b'dmm-runtime\t1', b'dmm-runtime\t2'), PAVER, EXE_BYTES)

    def test_malformed_and_repeated_file_envelope_refused(self):
        data = manifest((BASE, SOURCE))
        for row in (b'file\tmissing\n', b'build\t01\t0\n', b'file\t\tno-target\n'):
            with self.subTest(row=row), self.assertRaisesRegex(ValueError, 'manifest file row'):
                climate_source(data + row, PAVER, EXE_BYTES)

    def test_exact_dds_matches_and_wrong_payload_fails(self):
        expected = sample()
        verify_served_bytes(expected, expected)
        with self.assertRaisesRegex(ValueError, 'differ from'):
            verify_served_bytes(expected[:-1] + b'\0', expected)

    def test_mount_requires_exact_selected_source_and_payload(self):
        expected = sample()
        with TemporaryDirectory() as tmp:
            parent = Path(tmp)
            game = parent / 'game'
            runtime = game / 'bin64' / 'dmm'
            runtime.mkdir(parents=True)
            (game / 'meta').mkdir()
            (game / 'meta' / '0.paver').write_bytes(PAVER)
            exe = game / 'bin64' / 'CrimsonDesert.exe'
            exe.write_bytes(b'fixture')
            source = parent / 'imported-probe' / 'climate_texture_1.dds'
            source.parent.mkdir()
            source.write_bytes(expected)
            header = f'dmm-runtime\t1\nbuild\t{PAVER.hex()}\t{exe.stat().st_size}\n'
            (runtime / 'manifest.tsv').write_text(f'{header}file\t{BASE}\t{source}\n', encoding='utf-8')
            probe = parent / 'probe.zip'
            probe.write_bytes(dmm_probe_zip(expected))
            with patch('check_dmm_probe.file_hash', side_effect=lambda p: GAME_EXE_SHA if p == exe else RUNTIME_SHA), \
                    patch('check_dmm_probe.read_native_climate', return_value=expected):
                with self.assertRaisesRegex(ValueError, 'outside DMM staging'):
                    verify_mount(game, probe, None)
                result = verify_mount(game, probe, source.parent)
                self.assertEqual(result['dds_sha256'], digest(expected))

                rect = (20, 40, 23, 46)
                comparison, receipt = startup_comparison_zip(expected, rect, -24, 91)
                bundle = parent / 'comparison.zip'
                bundle.write_bytes(comparison)
                result = verify_mount(game, bundle, source.parent, 'control')
                self.assertEqual(result['comparison_sha256'], digest(comparison))
                self.assertEqual(result['comparison_phase'], 'control')
                with self.assertRaisesRegex(ValueError, 'differ from'):
                    verify_mount(game, bundle, source.parent, 'seasonal')
                shifted, _ = shift_rectangle(expected, rect, -24)
                source.write_bytes(shifted)
                result = verify_mount(game, bundle, source.parent, 'seasonal')
                self.assertEqual(result['dds_sha256'], receipt['probes']['seasonal']['dds_sha256'])
                self.assertEqual(result['comparison_phase'], 'seasonal')
                source.write_bytes(expected[:-1] + b'\0')
                with self.assertRaisesRegex(ValueError, 'differ from'):
                    verify_mount(game, probe, source.parent)

    def test_comparison_refuses_swapped_or_inconsistent_artifacts(self):
        original = sample()
        bundle, _ = startup_comparison_zip(original, (10, 20, 14, 26), -24, None)
        with ZipFile(BytesIO(bundle)) as archive:
            files = {name: archive.read(name) for name in archive.namelist()}
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / 'comparison.zip'

            def write_probe_set(contents):
                with ZipFile(path, 'w') as archive:
                    for name, payload in contents.items():
                        archive.writestr(name, payload)

            swapped = dict(files)
            swapped['control.zip'], swapped['seasonal.zip'] = swapped['seasonal.zip'], swapped['control.zip']
            write_probe_set(swapped)
            with self.assertRaisesRegex(ValueError, 'control DDS'):
                read_comparison_probe(path, original, 'seasonal')

            receipt = json.loads(files[COMPARISON_RECEIPT])
            receipt['rect'] = [11, 20, 15, 26]
            write_probe_set({**files, COMPARISON_RECEIPT: json.dumps(receipt).encode()})
            with self.assertRaisesRegex(ValueError, 'seasonal DDS'):
                read_comparison_probe(path, original, 'seasonal')

            receipt = json.loads(files[COMPARISON_RECEIPT])
            receipt['probes']['control']['package_sha256'] = '0' * 64
            write_probe_set({**files, COMPARISON_RECEIPT: json.dumps(receipt).encode()})
            with self.assertRaisesRegex(ValueError, 'probe hashes'):
                read_comparison_probe(path, original, 'control')

    def test_repacked_dds_with_matching_pixels_is_diagnosed(self):
        expected = sample()
        pixels = expected[128:]
        compressed = compress(pixels, store_size=False)
        header = bytearray(expected[:128])
        pack_into('<4I', header, 32, len(compressed), len(pixels), 0, 0)
        with self.assertRaisesRegex(ValueError, 'repacked the expected pixels'):
            verify_served_bytes(bytes(header) + compressed, expected)


if __name__ == '__main__':
    unittest.main()

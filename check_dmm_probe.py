"""Read and verify the exact climate DDS staged for DmmRuntime 1.1.0."""
import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
from struct import pack_into, unpack_from
from zipfile import ZIP_DEFLATED, ZIP_STORED, BadZipFile, ZipFile

from lz4.block import LZ4BlockError, decompress

from pywel_climate import (
    ASSET, COMPARISON_PHASES, COMPARISON_RECEIPT, COMPARISON_SCHEMA, DMM_PROBE_ENTRY,
    HEADER_BYTES, PIXEL_BYTES, digest, read_native_climate, shift_rectangle,
)


RUNTIME_SHA = 'e937b39c8ba35584e238df10ab55b26038be1a3eec434cb3c492258570edfcce'
GAME_EXE_SHA = 'c94ad6c3ea54970a6d2da7a2719753210a7728a91698ed3405dd9125470ed98f'
VIRTUAL_CLIMATE = 'texture/climate_texture_1.dds'
DDS_BYTES = HEADER_BYTES + PIXEL_BYTES


def read_bounded(path: Path, limit: int) -> bytes:
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f'{path.name} exceeds its expected size limit.')
    return data


def file_hash(path: Path) -> str:
    result = sha256()
    with path.open('rb') as stream:
        for part in iter(lambda: stream.read(4 << 20), b''):
            result.update(part)
    return result.hexdigest()


def climate_source(manifest: bytes, paver: bytes, exe_bytes: int) -> str:
    """Validate the observed v1 TSV envelope and return the single base climate source."""
    fields = [line.split('\t') for line in manifest.decode('utf-8').splitlines()
              if line and not line.startswith('#')]
    if not fields or fields[0] != ['dmm-runtime', '1']:
        raise ValueError('Unrecognized DMM runtime manifest version.')
    if len(fields) < 2 or fields[1] != ['build', paver.hex(), str(exe_bytes)]:
        raise ValueError('DMM manifest build stamp differs from the game on disk.')

    matches = []
    for row in fields[2:]:
        if len(row) != 3 or row[0] != 'file' or not row[1] or not row[2] or '\0' in row[1] + row[2]:
            raise ValueError('Unrecognized DMM manifest file row.')
        asset = row[1].replace('\\', '/').lstrip('/').lower()
        if asset.rsplit('/', 1)[-1] == 'climate_texture_1.dds':
            matches.append((asset, row[2]))
    if len(matches) != 1 or matches[0][0] != VIRTUAL_CLIMATE:
        raise ValueError('Expected exactly one climate row for the base texture, without a terrain or group-prefix alias.')
    return matches[0][1]


def read_probe(path: Path | BytesIO, native: bytes) -> bytes:
    with ZipFile(path) as archive:
        entries = archive.infolist()
        if (len(entries) != 1 or entries[0].filename != DMM_PROBE_ENTRY or entries[0].file_size != DDS_BYTES
                or entries[0].compress_type not in (ZIP_STORED, ZIP_DEFLATED) or entries[0].flag_bits & 1):
            raise ValueError('Expected the single-asset Pywel Climate probe ZIP.')
        data = archive.read(entries[0])
    if data[:HEADER_BYTES] != native[:HEADER_BYTES]:
        raise ValueError('The probe DDS header differs from the admitted native texture.')
    return data


def read_comparison_probe(path: Path, native: bytes, phase: str) -> tuple[bytes, str]:
    if phase not in COMPARISON_PHASES:
        raise ValueError('Expected the control or seasonal comparison phase.')
    bundle = read_bounded(path, 4 << 20)
    limits = {f'{item}.zip': 2 << 20 for item in COMPARISON_PHASES}
    limits[COMPARISON_RECEIPT] = 4096
    with ZipFile(BytesIO(bundle)) as archive:
        entries = archive.infolist()
        if (len(entries) != len(limits) or {entry.filename for entry in entries} != limits.keys()
                or any(entry.compress_type != ZIP_STORED or entry.flag_bits & 1
                       or entry.file_size > limits[entry.filename] for entry in entries)):
            raise ValueError('Expected two probe ZIPs and a bounded startup comparison receipt.')
        receipt = json.loads(archive.read(COMPARISON_RECEIPT))
        if (not isinstance(receipt, dict) or receipt.get('schema') != COMPARISON_SCHEMA
                or receipt.get('asset') != ASSET or receipt.get('native_sha256') != digest(native)):
            raise ValueError('Startup comparison receipt does not match the native asset.')
        rect = receipt.get('rect')
        shift = receipt.get('temperature_shift_c')
        if (not isinstance(rect, list) or len(rect) != 4 or any(type(value) is not int for value in rect)
                or type(shift) not in (int, float)):
            raise ValueError('Invalid startup comparison rectangle or shift.')
        day = receipt.get('supplied_game_day')
        if 'supplied_game_day' not in receipt or (day is not None and (type(day) is not int or day < 1)):
            raise ValueError('Invalid startup comparison game day.')

        seasonal, changed = shift_rectangle(native, tuple(rect), shift)
        if not changed or type(receipt.get('changed_texels')) is not int or changed != receipt['changed_texels']:
            raise ValueError('Startup comparison changed-texel count does not match the derived DDS.')
        probes = {}
        for item, expected in zip(COMPARISON_PHASES, (native, seasonal)):
            package = archive.read(f'{item}.zip')
            if read_probe(BytesIO(package), native) != expected:
                raise ValueError(f'The {item} DDS does not match the derived comparison.')
            probes[item] = {'package_sha256': digest(package), 'dds_sha256': digest(expected)}
        if receipt.get('probes') != probes:
            raise ValueError('The startup comparison receipt does not match its probe hashes.')
    return (native if phase == 'control' else seasonal), digest(bundle)


def verify_served_bytes(data: bytes, expected: bytes) -> None:
    if data == expected:
        return
    if len(data) >= HEADER_BYTES and data.startswith(b'DDS '):
        stored, decoded, reserved1, reserved2 = unpack_from('<4I', data, 32)
        if stored == len(data) - HEADER_BYTES and 0 < stored < decoded == PIXEL_BYTES and not (reserved1 or reserved2):
            header = bytearray(data[:HEADER_BYTES])
            pack_into('<4I', header, 32, 0, 0, 0, 0)
            decoded_data = decompress(data[HEADER_BYTES:], uncompressed_size=PIXEL_BYTES)
            if bytes(header) + decoded_data == expected:
                raise ValueError('DMM repacked the expected pixels as inner LZ4. Mounted delivery to both readers remains unverified.')
    raise ValueError('The mounted bytes differ from the probe DDS.')


def verify_mount(game: Path, probe: Path, source_root: Path | None,
                 comparison_phase: str | None = None) -> dict[str, str]:
    game = game.resolve(strict=True)
    bin64 = game / 'bin64'
    runtime_dir = (bin64 / 'dmm').resolve(strict=True)
    manifest = runtime_dir / 'manifest.tsv'
    exe = bin64 / 'CrimsonDesert.exe'
    if file_hash(bin64 / 'DmmRuntime.asi') != RUNTIME_SHA or file_hash(exe) != GAME_EXE_SHA:
        raise ValueError('The executable or DMM runtime differs from the qualified disk identity.')

    snapshot = read_bounded(manifest, 16 << 20)
    paver = read_bounded(game / 'meta/0.paver', 4096)
    source = Path(climate_source(snapshot, paver, exe.stat().st_size))
    if not source.is_absolute():
        raise ValueError('Expected an absolute staged source path.')
    source = source.resolve(strict=True)
    allowed = (runtime_dir,) if source_root is None else (runtime_dir, source_root.resolve(strict=True))
    if not source.is_file() or not any(source.is_relative_to(directory) for directory in allowed):
        raise ValueError('The climate file is outside DMM staging or the explicitly supplied probe folder.')

    native = read_native_climate(game)
    comparison = {}
    if comparison_phase is None:
        expected = read_probe(probe, native)
    else:
        expected, bundle_sha = read_comparison_probe(probe, native, comparison_phase)
        comparison = {'comparison_phase': comparison_phase, 'comparison_sha256': bundle_sha}
    actual = read_bounded(source, DDS_BYTES)
    verify_served_bytes(actual, expected)
    if read_bounded(manifest, 16 << 20) != snapshot:
        raise ValueError('DMM changed the manifest during verification. Retry after mounting finishes.')
    return {'status': 'exact staged DDS verified', 'asset': VIRTUAL_CLIMATE, 'dds_sha256': digest(actual),
            'manifest_sha256': digest(snapshot), **comparison}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('probe', type=Path)
    parser.add_argument('--comparison-phase', choices=COMPARISON_PHASES,
                        help='Verify this mounted phase against the original startup comparison bundle')
    parser.add_argument('--source-root', type=Path, help='Exact folder of the imported probe if DMM serves it directly')
    args = parser.parse_args()
    try:
        result = verify_mount(args.game, args.probe, args.source_root, args.comparison_phase)
    except (OSError, ValueError, BadZipFile, LZ4BlockError) as error:
        parser.exit(1, f'{parser.prog}: {error}\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()

"""Read and verify the exact climate DDS staged for DmmRuntime 1.1.0."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from struct import pack_into, unpack_from
from zipfile import BadZipFile, ZipFile

from lz4.block import LZ4BlockError, decompress

from pywel_climate import DMM_PROBE_ENTRY, HEADER_BYTES, PIXEL_BYTES, digest, read_native_climate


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


def read_probe(path: Path, native: bytes) -> bytes:
    with ZipFile(path) as archive:
        entries = archive.infolist()
        if len(entries) != 1 or entries[0].filename != DMM_PROBE_ENTRY or entries[0].file_size != DDS_BYTES:
            raise ValueError('Expected the single-asset Pywel Climate probe ZIP.')
        data = archive.read(entries[0])
    if data[:HEADER_BYTES] != native[:HEADER_BYTES]:
        raise ValueError('The probe DDS header differs from the admitted native texture.')
    return data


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


def verify_mount(game: Path, probe: Path, source_root: Path | None) -> dict[str, str]:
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

    expected = read_probe(probe, read_native_climate(game))
    actual = read_bounded(source, DDS_BYTES)
    verify_served_bytes(actual, expected)
    if read_bounded(manifest, 16 << 20) != snapshot:
        raise ValueError('DMM changed the manifest during verification. Retry after mounting finishes.')
    return {'status': 'exact staged DDS verified', 'asset': VIRTUAL_CLIMATE, 'dds_sha256': digest(actual),
            'manifest_sha256': digest(snapshot)}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('probe', type=Path)
    parser.add_argument('--source-root', type=Path, help='Exact folder of the imported probe if DMM serves it directly')
    args = parser.parse_args()
    try:
        result = verify_mount(args.game, args.probe, args.source_root)
    except (OSError, ValueError, BadZipFile, LZ4BlockError) as error:
        parser.exit(1, f'{parser.prog}: {error}\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()

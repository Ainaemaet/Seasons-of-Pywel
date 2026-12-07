"""Build a local climate candidate from an admitted Crimson Desert asset."""
import argparse
from hashlib import sha256
from io import BytesIO
import json
from math import isfinite
import os
from pathlib import Path
from struct import pack, pack_into, unpack, unpack_from
from subprocess import TimeoutExpired, run
from tempfile import NamedTemporaryFile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from lz4.block import LZ4BlockError, decompress


SIDE = 512
HEADER_BYTES = 128
PIXEL_BYTES = SIDE * SIDE * 4
RGBA_FORMAT = (32, 0x41, 0, 32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000)
ASSET = '0002:texture/climate_texture_1.dds'
DMM_PROBE_ENTRY = '0002/texture/climate_texture_1.dds'
COMPARISON_SCHEMA = 'pywel-startup-comparison-v1'
COMPARISON_RECEIPT = 'comparison.json'
COMPARISON_PHASES = ('control', 'seasonal')
INDEX_BYTES = 7530
INDEX_SHA = 'c0587fa8439b3e8b6dc4f5cf16b305a1557bc790824876a0664ab385523f8a47'
INDEX_IDENTITIES = {
    (INDEX_BYTES, INDEX_SHA),
    (7459, 'f257bf586aaebaac1f0bf89818959c224218752779ae80d668e136a56c7c50a3'),  # Steam 26776744
}
ENTRY_OFFSET = 1716240
ENTRY_BYTES = 708682
ENTRY_SHA = '5a2d6db70c72483ab0db2ffafdde437659238356aae3d814459c2fdb1af721d5'
NATIVE_SHA = 'a58a5ecf8e2633eac561b8449a2913847d7ecb55fec0c087fd1ff161294ac707'


def digest(data: bytes) -> str:
    return sha256(data).hexdigest()


def read_native_climate(game: Path) -> bytes:
    """Read one admitted asset, avoiding archive edits and general extraction."""
    group = game / '0002'
    with (group / '0.pamt').open('rb') as file:
        index = file.read(INDEX_BYTES + 1)
    if (len(index), digest(index)) not in INDEX_IDENTITIES:
        raise ValueError('Unrecognized climate archive index. Qualify this game build first.')

    with (group / '0.paz').open('rb') as file:
        file.seek(ENTRY_OFFSET)
        entry = file.read(ENTRY_BYTES)
    if len(entry) != ENTRY_BYTES or digest(entry) != ENTRY_SHA:
        raise ValueError('Climate archive entry differs from the admitted game data.')

    header = bytearray(entry[:HEADER_BYTES])
    # The game stores compressed and decoded sizes in DDS reserved words.
    if unpack_from('<4I', header, 32) != (ENTRY_BYTES - HEADER_BYTES, PIXEL_BYTES, 0, 0):
        raise ValueError('Unexpected climate storage layout.')
    pixels = decompress(entry[HEADER_BYTES:], uncompressed_size=PIXEL_BYTES)
    pack_into('<4I', header, 32, 0, 0, 0, 0)
    climate = bytes(header) + pixels
    if digest(climate) != NATIVE_SHA:
        raise ValueError('Decoded climate data differs from the admitted texture.')
    return climate


def world_probe_rectangle(x: float, z: float) -> tuple[int, int, int, int]:
    """Center a nine-texel square using the admitted native CPU sampler."""
    scale = 80.0
    radius = 4

    def float32(value: float) -> float:
        return unpack('<f', pack('<f', value))[0]

    def index(value: float) -> int:
        if not isfinite(value) or abs(value) > SIDE * scale / 2:
            raise ValueError('World coordinate is outside the qualified climate grid.')
        quotient = float32(float32(value) / scale)
        if quotient < 0:
            quotient = float32(quotient - 1.0)
        return SIDE // 2 + int(quotient)

    column, row = index(x), SIDE - 1 - index(z)
    if not (radius <= column < SIDE - radius and radius <= row < SIDE - radius):
        raise ValueError('The nine-texel probe would extend outside the climate grid.')
    return column - radius, row - radius, column + radius + 1, row + radius + 1


def cool_rectangle(climate: bytes, rect: tuple[int, int, int, int], cooling: int) -> tuple[bytes, int]:
    """Lower the high-temperature byte in a half-open rectangle of native texels."""
    if not 0 <= cooling <= 100:
        raise ValueError('Cooling must be an integer between 0 and 100 degrees.')
    return shift_rectangle(climate, rect, -cooling)


def shift_rectangle(climate: bytes, rect: tuple[int, int, int, int], shift: float) -> tuple[bytes, int]:
    """Apply a signed temperature shift to native texels in a half-open rectangle."""
    if (len(climate) != HEADER_BYTES + PIXEL_BYTES or climate[:4] != b'DDS '
            or unpack_from('<7I', climate, 4) != (124, 0x2100F, SIDE, SIDE, SIDE * 4, 1, 1)
            or unpack_from('<8I', climate, 76) != RGBA_FORMAT
            or unpack_from('<4I', climate, 32) != (0, 0, 0, 0)
            or unpack_from('<2I', climate, 108) != (0x1000, 0)):
        raise ValueError('Expected the decoded, single-level Crimson Desert RGBA climate texture.')
    left, top, right, bottom = rect
    if not (0 <= left < right <= SIDE and 0 <= top < bottom <= SIDE):
        raise ValueError(f'Rectangle must be nonempty and within {SIDE} x {SIDE} texels.')
    if not -100 <= shift <= 100:
        raise ValueError('Temperature shift must be a finite number between -100 and 100 degrees.')

    # The native sampler maps texel byte 0 onto -50..+50 degrees.
    magnitude = int(abs(shift) * 255 / 100 + 0.5)
    delta = -magnitude if shift < 0 else magnitude
    candidate = bytearray(climate)
    changed = 0
    for y in range(top, bottom):
        start = HEADER_BYTES + 4 * (y * SIDE + left)
        for pixel in range(start, start + 4 * (right - left), 4):
            shifted = max(0, min(255, candidate[pixel] + delta))
            changed += shifted != candidate[pixel]
            candidate[pixel] = shifted
    return bytes(candidate), changed


def read_profile_shift(checker: Path, profile: Path, day: int | None) -> float:
    """Ask the independently built C++ calendar checker for a single resolved shift."""
    command = [str(checker.resolve(strict=True)), '--shift', str(profile.resolve(strict=True))]
    if day is not None:
        command.append(str(day))
    result = run(command, capture_output=True, encoding='utf-8', errors='replace', timeout=10)
    if result.returncode:
        raise ValueError(result.stderr.strip() or 'Calendar checker could not resolve a shift.')
    try:
        shift = float(result.stdout.strip())
    except ValueError as error:
        raise ValueError('Calendar checker returned an invalid temperature shift.') from error
    if not -100 <= shift <= 100:
        raise ValueError('Calendar checker returned a temperature shift outside the supported range.')
    return shift


def dmm_probe_zip(dds: bytes) -> bytes:
    """Stage a single group-qualified loose DDS for a local startup test."""
    output = BytesIO()
    with ZipFile(output, 'w') as archive:
        entry = ZipInfo(DMM_PROBE_ENTRY)
        entry.compress_type = ZIP_DEFLATED
        archive.writestr(entry, dds)
    data = output.getvalue()
    with ZipFile(BytesIO(data)) as archive:
        if archive.namelist() != [DMM_PROBE_ENTRY] or archive.read(DMM_PROBE_ENTRY) != dds:
            raise ValueError('Could not verify the staged startup probe.')
    return data


def startup_comparison_zip(
    native: bytes, rect: tuple[int, int, int, int], shift: float, day: int | None,
) -> tuple[bytes, dict]:
    """Prepare two independent import ZIPs from one admitted baseline and shift."""
    seasonal, changed = shift_rectangle(native, rect, shift)
    if not changed:
        raise ValueError('The seasonal comparison changes no texels.')
    if day is not None and (type(day) is not int or day < 1):
        raise ValueError('The supplied game day must be a positive integer.')

    receipt = {'schema': COMPARISON_SCHEMA, 'asset': ASSET, 'native_sha256': digest(native),
               'rect': list(rect), 'temperature_shift_c': shift, 'supplied_game_day': day,
               'changed_texels': changed, 'probes': {}}
    files = {}
    for phase, dds in zip(COMPARISON_PHASES, (native, seasonal)):
        package = dmm_probe_zip(dds)
        files[f'{phase}.zip'] = package
        receipt['probes'][phase] = {'package_sha256': digest(package), 'dds_sha256': digest(dds)}
    files[COMPARISON_RECEIPT] = json.dumps(receipt, sort_keys=True).encode('utf-8') + b'\n'

    output = BytesIO()
    with ZipFile(output, 'w') as archive:
        for name, payload in files.items():
            archive.writestr(ZipInfo(name), payload)
    data = output.getvalue()
    with ZipFile(BytesIO(data)) as archive:
        if archive.namelist() != list(files) or any(archive.read(name) != payload for name, payload in files.items()):
            raise ValueError('Could not verify the startup comparison.')
    return data, receipt


def write_new_file(path: Path, data: bytes) -> None:
    handle = NamedTemporaryFile(dir=path.parent, prefix='.pywel-', delete=False)
    temporary = Path(handle.name)
    try:
        with handle:
            handle.write(data)
        os.link(temporary, path)  # Publish atomically and refuse an existing path.
    finally:
        temporary.unlink()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path, help='Crimson Desert installation directory')
    parser.add_argument('output', type=Path, help='A new .dds or probe .zip outside the game directory')
    delivery = parser.add_mutually_exclusive_group()
    delivery.add_argument('--dmm-probe', action='store_true', help='Stage a local single-DDS startup probe ZIP')
    delivery.add_argument('--startup-comparison', action='store_true',
                          help='Write a local bundle of separate control and seasonal import ZIPs')
    area = parser.add_mutually_exclusive_group(required=True)
    area.add_argument('--rect', type=int, nargs=4, metavar=('LEFT', 'TOP', 'RIGHT', 'BOTTOM'))
    area.add_argument('--world-xz', type=float, nargs=2, metavar=('X', 'Z'),
                      help='Center a nine-texel square at a recorded game position')
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--cooling', type=int, help='Degrees to subtract from the native daytime high (0–100)')
    mode.add_argument('--calendar-profile', type=Path, help='Directory containing PywelClimate.calendar')
    parser.add_argument('--calendar-tool', type=Path, help='Path to the independently built pywel-calendar checker')
    parser.add_argument('--game-day', type=int, help='Confirmed positive game day for a day-driven calendar profile')
    args = parser.parse_args()
    if args.startup_comparison and args.calendar_profile is None:
        parser.error('--startup-comparison requires --calendar-profile')
    if args.calendar_profile is not None and args.calendar_tool is None:
        parser.error('--calendar-profile requires --calendar-tool')
    if args.calendar_profile is None and (args.calendar_tool is not None or args.game_day is not None):
        parser.error('--calendar-tool and --game-day require --calendar-profile')
    try:
        game = args.game.resolve(strict=True)
        output = args.output.parent.resolve(strict=True) / args.output.name
        suffix = '.zip' if args.dmm_probe or args.startup_comparison else '.dds'
        if output.suffix.lower() != suffix or output.resolve().is_relative_to(game):
            raise ValueError(f'Choose a new {suffix} output outside the game directory.')
        rect = tuple(args.rect) if args.rect is not None else world_probe_rectangle(*args.world_xz)
        shift = None
        if args.calendar_profile is not None:
            shift = read_profile_shift(args.calendar_tool, args.calendar_profile, args.game_day)
        climate = read_native_climate(game)
        if args.startup_comparison:
            assert shift is not None
            artifact, result = startup_comparison_zip(climate, rect, shift, args.game_day)
            result['comparison_sha256'] = digest(artifact)
        else:
            if shift is None:
                candidate, changed = cool_rectangle(climate, rect, args.cooling)
            else:
                candidate, changed = shift_rectangle(climate, rect, shift)
            artifact = dmm_probe_zip(candidate) if args.dmm_probe else candidate
            result = {'asset': ASSET, 'native_sha256': digest(climate), 'changed_texels': changed, 'rect': rect}
            if shift is None:
                result['winter_sha256'] = digest(candidate)
            else:
                result.update(seasonal_sha256=digest(candidate), temperature_shift_c=shift)
            if args.dmm_probe:
                result.update(package_entry=DMM_PROBE_ENTRY, package_sha256=digest(artifact))
        write_new_file(output, artifact)
    except (OSError, ValueError, LZ4BlockError, TimeoutExpired) as error:
        parser.exit(1, f'{parser.prog}: {error}\n')
    print(json.dumps({**result, 'output': str(output)}))


if __name__ == '__main__':
    main()

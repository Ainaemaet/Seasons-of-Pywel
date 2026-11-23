"""Build private longer-lived snow tracks from the current game's four snow effects."""

from hashlib import sha256
import struct


# Each child can be requested separately from the combined effect.
STOCK = {
    "": "72bb22ccc0942ebaa30d2e77c01e5dd1e6ddaba3d3ec7752189ffdb6b81276cb",
    "animal": "45beb168621872ed213e594530bf4f3c1e32a751e421a2bf3554d7c08aeef80b",
    "human_left": "7c96934eee67c7ba9ee743e3fd3f7a64b85e76e0d6372ceedf25b2f8b490ec61",
    "human_right": "cbabfa48ee042db7a7209add43ccd131e17a2bda0dd7062c145b82571a4fba7b",
}
LIFETIME = 600.0
FADE_SECONDS = 30.0


def build_snow_footprint(blob, variant, parse, decode):
    """Retain the native material, geometry, spawn timing and per-variation identity."""
    if variant not in STOCK or sha256(blob).hexdigest() != STOCK[variant]:
        raise ValueError("Unknown snow footprint resource")
    scene, records, positions, present = parse(blob)
    output = bytearray(blob)
    for cls, pos, fields in [(0, positions, present), *((r[3], r[5], r[6]) for r in records)]:
        name = scene.names[cls]
        if name not in ("EffectData", "EffectVariationData", "EmitterSpawnData", "EmitterCurveData"):
            continue
        values = decode(scene, cls, pos, fields)
        if name == "EmitterCurveData":
            curve = values["_splineID"]["value"]
            if curve in (2, 5):
                start, end = values["_splineData"]["value"]["span"]
                stride = 2 if curve == 2 else 8
                samples = start + 5
                if end - samples != 128 * stride or struct.unpack_from("<BI", blob, start) != (0, 128 * stride // 2):
                    raise ValueError("Unexpected snow track curve dimensions")
                for i in range(128):
                    # Grow over the native five seconds and fade near the end.
                    if curve == 5:
                        source = min(127, round(i * LIFETIME / 5.0))
                    else:
                        source = max(0, 127 - round((127 - i) * LIFETIME / FADE_SECONDS))
                    at = samples + i * stride
                    original = samples + source * stride
                    output[at:at + stride] = blob[original:original + stride]
            continue
        for key in ("_effectLifeCycleTime", "_defaultMaxParticleLifeTime", "_maxParticleLifeTime",
                    "_lifeTimeMin", "_lifeTimeMax"):
            if key in values:
                field = values[key]
                value = LIFETIME + (field["value"] - 5.0)
                struct.pack_into("<f", output, field["at"], value)
    return bytes(output)

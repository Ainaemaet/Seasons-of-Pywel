"""Identify native HDA water material from an already decoded metadata pair."""
from enum import Enum
from xml.etree import ElementTree


class WaterMaterial(str, Enum):
    WATER = 'Water'
    POOL = 'WaterPool'
    SWAMP = 'Swamp'
    SEA = 'Sea'


MATERIALS = {material.value: material for material in WaterMaterial}
FLUID_TRIGGER = b'\x13\x00\x00\x00FluidPhysicsTrigger'


def classify_surface(pami: bytes, meshinfo: bytes) -> WaterMaterial | None:
    """Return the unambiguous material of a paired HDA surface with a fluid marker.

    The caller supplies both files from the same physical archive root and
    matching HDA record. This reads authored metadata, never spatial topology.
    """
    if FLUID_TRIGGER not in meshinfo:
        return None
    try:
        instance = ElementTree.fromstring(pami)
    except (ElementTree.ParseError, LookupError, ValueError):
        return None
    if instance.tag != 'StaticMeshInstance':
        return None
    kinds = {MATERIALS[name] for node in instance.findall('MaterialData/Material/Common')
             if (name := node.get('MaterialName')) in MATERIALS}
    return next(iter(kinds)) if len(kinds) == 1 else None

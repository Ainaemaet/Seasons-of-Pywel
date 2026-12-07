"""Build a private level variant for one authored waterfall using the project level decoder."""
from bisect import bisect_right
import struct


def bind_waterfall_prefab(data, decoder, source_class, private_class, uid, uuid):
    """Clone the prefab schema and redirect just the selected top-level placement.

    Both names include the leading slash used by the scene's reflection table.
    The retained PARC decoder records each nested object's serialized self-offset.
    """
    if not (source_class.startswith("/object/") and private_class.startswith("/pywel/")
            and source_class.endswith(".prefab") and private_class.endswith(".prefab")):
        raise ValueError("Unexpected prefab namespace")
    level = decoder.Level(data)
    if level.errors:
        raise ValueError("Incomplete level decode")
    section = level.sec
    names = [name for name, _ in section.classes]
    if names.count(source_class) != 1 or private_class in names or len(names) >= 65535:
        raise ValueError("Ambiguous or unavailable prefab class")
    source_index = names.index(source_class)
    matches = [i for i, obj in enumerate(level.objects)
               if obj.cls == source_index and obj.get("_sceneObjectUid") == uid
               and obj.get("_sceneObjectUuid") == uuid]
    if len(matches) != 1:
        raise ValueError("Waterfall placement identity mismatch")
    target = matches[0]

    # Append a class to the schema without changing any existing class index.
    # All object data moves by the same number of bytes within this section.
    _, insertion = decoder.read_schema(data, section.base)
    new_name = private_class.encode("ascii")
    schema = bytearray(struct.pack("<I", len(new_name)) + new_name)
    fields = section.classes[source_index][1]
    schema.extend(struct.pack("<H", len(fields)))
    for field, type_name, kind, width, flags in fields:
        for name in (field, type_name):
            encoded = name.encode("latin1")
            schema.extend(struct.pack("<I", len(encoded)) + encoded)
        schema.extend(struct.pack("<HHI", kind, width, flags))

    section.offsets = []
    for cls, offset, size in section.table:
        start = section.base + offset
        _, end = decoder.parse_object(section, start, cls, False)
        if end != start + size:
            raise ValueError("Unqualified object extent")
    table = section.data_start - 20 * len(section.table)
    if struct.unpack_from("<II", data, table - 8) != (len(section.table), section.end):
        raise ValueError("Unexpected object directory")
    offsets = [table - 4, *(table + i * 20 + 12 for i in range(len(section.table))),
               *section.offsets]
    result = bytearray(data)
    for position in offsets:
        before, = struct.unpack_from("<I", data, position)
        struct.pack_into("<I", result, position, before + len(schema))
    struct.pack_into("<H", result, section.base + 18, len(names) + 1)
    struct.pack_into("<I", result, table + target * 20, len(names))
    result[insertion:insertion] = schema
    checked = decoder.Level(bytes(result))
    if (checked.errors or checked.sec.classes != [*section.classes, (private_class, fields)]
            or len(checked.objects) != len(level.objects)
            or checked.objects[target].name != private_class
            or checked.objects[target].get("_sceneObjectUuid") != uuid
            or checked.sec.end != section.end + len(schema)
            or result[checked.sec.trailer:] != data[section.trailer:]):
        raise ValueError("Localized level variant failed verification")
    return bytes(result)


def disable_nas_lip_decals(data, decoder, private_class):
    """Set the two placed lip decal components to disabled in the frozen level.

    Keep the authored transform, child trigger meshes and main waterfall trigger.
    Adding a previously absent bool grows each component and its parent by one.
    """
    level = decoder.Level(data)
    if level.errors:
        raise ValueError("Incomplete waterfall level decode")
    root_uuid = '7745dc8a6409d85ed3db608f'
    roots = [obj for obj in level.objects if obj.name == private_class
             and obj.get('_sceneObjectUid') == 43
             and obj.get('_sceneObjectUuid') == root_uuid + '00000000']
    if len(roots) != 1 or not private_class.startswith('/pywel/waterfalls/'):
        raise ValueError("Expected the private Nas waterfall placement")
    root = roots[0]
    expected = {412: ('02000000', 413, '03000000'), 465: ('04000000', 466, '05000000')}
    decal_class = '/object/prefab/fx/fx_water_decal_a__decal2_1_gimmick_effect.prefab'
    spray_class = '/object/cd_gimmick/01_nature/water/waterfall_effect_spray_0001_trigger.prefab'
    decals = [obj for obj in root.get('_childSceneObjects') or [] if obj.name == decal_class]
    if sorted(obj.get('_sceneObjectUid') for obj in decals) != sorted(expected):
        raise ValueError("Nas lip decal placement mismatch")

    section = level.sec
    result = bytearray(data)
    inserts = []
    for decal in decals:
        suffix, spray_uid, spray_suffix = expected[decal.get('_sceneObjectUid')]
        children = decal.get('_childSceneObjects') or []
        components = decoder.components(decal)
        if (decal.get('_sceneObjectUuid') != root_uuid + suffix or len(children) != 1
                or children[0].name != spray_class or children[0].get('_sceneObjectUid') != spray_uid
                or children[0].get('_sceneObjectUuid') != root_uuid + spray_suffix or len(components) != 1):
            raise ValueError("Unexpected decal or spray trigger ownership")
        component = components[0]
        fields = section.classes[component.cls][1]
        if (component.name != 'EffectComponent' or fields[0][:4] != ('_isEnable', 'bool', 0, 1)
                or fields[1][:4] != ('_offsetTransform', 'Transform', 0, 40)
                or set(component.fields) != {'_offsetTransform'}):
            raise ValueError("Unexpected lip effect override")
        bitmap_size = (len(fields) + 7) // 8
        header = component.start - 15 - bitmap_size - 2
        if (struct.unpack_from('<H', data, header)[0] != bitmap_size
                or data[header + 2:header + 2 + bitmap_size] != b'\x02' + bytes(bitmap_size - 1)
                or struct.unpack_from('<H', data, header + 2 + bitmap_size)[0] != component.cls
                or component.pos['_offsetTransform'] != component.start + 4):
            raise ValueError("Unexpected effect header or field order")
        result[header + 2] |= 1
        inserts.append(component.pos['_offsetTransform'])
        for obj in (component, decal):
            end = obj.start + obj.size - 4
            stored_size, = struct.unpack_from('<I', data, end)
            if stored_size != obj.size - 4:
                raise ValueError("Unexpected nested object size")
            struct.pack_into('<I', result, end, stored_size + 1)

    inserts.sort()
    table = section.data_start - 20 * len(section.table)
    struct.pack_into('<I', result, table - 4, section.end + len(inserts))
    section.offsets = []
    for i, (cls, offset, size) in enumerate(section.table):
        start = section.base + offset
        _, end = decoder.parse_object(section, start, cls, False)
        if end != start + size:
            raise ValueError("Unexpected root object size")
        moved = bisect_right(inserts, start)
        growth = bisect_right(inserts, end) - moved
        struct.pack_into('<II', result, table + 20 * i + 12, offset + moved, size + growth)
    for pos in section.offsets:
        offset, = struct.unpack_from('<I', data, pos)
        struct.pack_into('<I', result, pos, offset + bisect_right(inserts, section.base + offset))
    for pos in reversed(inserts):
        result[pos:pos] = b'\0'

    frozen = decoder.Level(bytes(result))
    if frozen.errors or result[frozen.sec.trailer:] != data[section.trailer:]:
        raise ValueError("Invalid frozen waterfall level")
    return bytes(result)

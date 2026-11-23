"""Build a private level variant for one authored waterfall using the project level decoder."""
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

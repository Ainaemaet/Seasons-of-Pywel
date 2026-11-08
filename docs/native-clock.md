# Native world-clock conversion

The current 2.04.08 disk image for Steam build 26480954 contains a native
world-clock conversion at RVA `0x2296d30`. It divides a compressed
unsigned clock value by 75,600,000 and stores the quotient as a 32-bit day
field. The inverse at `0x2296e30` multiplies that same field by 75,600,000
before adding the compressed time of day.

The display clock covers 24 hours. Its first and last three displayed
hours each consume 90 minutes of the compressed clock. The middle 18
hours advance at the same rate. The independent decoder implements that
arithmetic for copied values and refuses day zero or a quotient outside
the native day field’s range. Its fixture verifies rollover, both speed
boundaries, default day-one noon, and the handoff to the seasons model.

Native callers reach the time record through a session reference. For
example, the call at `0x5c0a03` follows the global at `0x71c0100`, then
offset `0xc8`, to call `0x22a9bb0`. That function can use a local override
or a default record. Its fallback record begins at day 1, noon. The
call at `0xac4916` uses the same record path and compares the day field
with the result of the compressed-clock conversion.

A positive day can therefore come from a fallback. Live use requires a
verified loaded-world owner and lifecycle boundary before the calendar
can treat a copied value as confirmed. The offline decoder does not
read game memory or use the native call addresses.

## Copied FieldTime records

The exact 2.04.08 image registers 0x22a9bb0 as the CommonField method
getCurrentFieldTime at 0x1623901. The UITimeOfDayEvent producer at
0xb408d0 calls that getter and copies a 32-byte time record into its event.
The UI producer has a local-clock override path, so its outgoing payload
alone does not qualify a world snapshot.

The native arithmetic writes little-endian 32-bit day, hour, minute,
second and millisecond fields at offsets 0, 4, 8, 12 and 16. The inverse
uses those same fields. The independent decoder accepts one copied
32-byte record, validates these fields, and returns the same day and
millisecond-of-day type as the tick decoder. It leaves ancillary bytes
unused.

The two native fallback records at 0x6ead998 and 0x6ead9b8 have identical
bytes for day 1 at noon. A genuine loaded-field reading can have those
same values. The world evaluator therefore keeps field readiness separate
from clock decoding. This component supplies no native hook or lifetime
guarantee. The loaded-field witness and the clock must still be captured
from the same qualified owner.

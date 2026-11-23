# Regional temperature and freshwater ice

## Nas River on Steam build 26776744

The player saw Thick ice, walked Kliff onto it, saved Off, and saw liquid
water again on the next launch. The accepted build is commit
`36ccabdca41a`. Its reader handles the game's original request for
`leveldata/hda/hda_55a3878b7a6f005440.pami`. The request selects a private
Build 199 material that refers back to the shaped Nas river mesh and selects
the matching collision metadata. Previously the reader recognized private
donor names and waited for a scene placement that never appeared in the
failed runs. Off forwards the original surface on the next launch.

With a saved Auto water profile at authored height and a fixed season,
the startup reader samples the stock climate map at that river placement
and applies the game's local seasonal temperature calculation once. The
current archive gives a Summer high of 29.08 °C and a Winter high of
−14.92 °C, selecting open water and Thick respectively in the Windows
fixture. Thin retains fluid physics. Thick and Solid select firm collision.
Player confirmation currently covers manual Thick and Off across launches.
Day-driven Auto, in-session transitions and other waterways need separate
runtime evidence.

## Regional policy

The restored regional snow model tracks ground cover and depth separately on the
512 × 512 climate grid. At the normal rate, two hours of heavy subzero snowfall
cover bare ground and five hours reach full depth. At 4 °C, full depth melts in
ten game hours and the last ground cover takes 24. Settlement limits affect
depth, with a three-cell transition into the countryside. The Nas DDS replay on
Steam build 26776744 uses the original first channel as its baseline each time.
After complete melt, the output matches the original texture byte for byte.

The current settlement bounds are in the base and DLC field-name misc tables.
The private cap map covers 94 agreed settlement boxes. Value 255 marks cells
where a disputed DLC box would change the limit. The retained Build 116 map
and its matching time record are offline replay fixtures. The player's
Hernand dyehouse screenshot is the visual reference for the transition.
The named Delesyia Dyehouse is a different site.

The staged field simulation covers 246 cells across Nas, Hernand Castle,
Greymane Camp and Fort Anvil. The castle's settlement cells allow shallow cover.
The surrounding four-cell band uses the most restrictive nearby settlement
limit and reaches full depth in open countryside. Fixed Winter gives all 246
eligible cells shallow ground cover even in dry weather. In calendar mode,
the snowline descends from 1,300 metres at the start of Winter and rises again
near its end. A 200-metre band blends the cover at the snowline. The transition
takes up to seven days on each side, bounded by the configured changeover and
half the Winter length. The runtime reads elevations from the game's terrain
map on build 26776744. Without a matching map it uses observed weather alone.

Local precipitation can add cover and depth. Withdrawing the Winter blanket
exposes any snow that still has to melt. Where a dry Winter left only the
blanket, Spring restores the original terrain channel. The field replay and
software renderer exercise this cycle offline. The appearance at Hernand
Castle and its approaches still needs confirmation in the game.

On Steam build 26776744 the default surface cover ranges from −5 to −20 °C.
Deep snow starts below −20 °C and reaches full depth at −30 °C. The regional
display map accepts the shared threshold and keeps shallow cover on its warm
side when encoding an 8-bit texel. The Nas replay prepares matching CPU and
render buffers from the original upload and restores both on complete melt.

The current executable supplies the active thresholds and the local rain and
snowfall strengths, including the game's altitude adjustment. The weather update
passes the camera's horizontal coordinates to the named climate map. The local
snow model uses that map's 80-unit cell and the stronger of the rain and snow
channels. The cell's seasonal daytime high determines accumulation or melt.

The model estimates local precipitation between consecutive updates in the same
cell for up to one game minute. At a daytime high of 3 °C or above, rain and
dry weather share the same melt rate. Previously snowy cells can therefore
thaw during travel or passing showers. At a cell crossing, the sampled high
on arrival must agree with the regional high before the model credits that
interval there. Missing readings, clock jumps and grid replacements start a
new observation. Fresh field selections start
their own history. The offline Nas-to-Hernand replay covers those boundaries.
The native candidate reads the field clock and publishes the resulting cover to
the terrain texture when the game updates it. Restoring history across
launches also needs a save identity. The retained writer at
`bb04fad` used one `snow_depth.map` beside the mod's configuration.

The regional policy combines a qualified native daytime-high sample, the
calendar shift, a supplied sum of regional adjustments, a nonpositive
cold-wave adjustment and up to six degrees of eligible winter snow cooling.
The result stays in the native temperature-map range. The caller must
identify the region and provide the effects already resolved for that
location. The model leaves an unclassified location unavailable.

During winter, an arid region uses the Summer shift and skips deep-snow
cooling. A location identified as permanently cold keeps its authored high.
This slice leaves cold difficulty and night temperature to a separate
policy. It does not infer region class from temperature alone.

Auto ice consumes the composed daytime high. The independent thresholds
come from the recorded freshwater behavior.

| Body | Thin | Thick | Solid |
| --- | ---: | ---: | ---: |
| Lake or pond, normal or unknown depth | −2°C | −8°C | −16°C |
| Lake or pond, known depth between 0 and 1 m | 0°C | −6°C | −14°C |
| River | −6°C | −12°C | −20°C |
| Swamp | −4°C | −10°C | −18°C |

The thresholds are inclusive and apply in either warming or cooling.
Freshwater variants are selected in Winter. Sea remains open under this
policy. Missing temperature or water identity leaves an existing committed
state alone in winter. Rendering, waterfall source identity, collision and
climate-dependent sea ice need their own integration.

When the caller has verified contacts between positioned bodies in the same
world, connected freshwater sites share the mean of their centre samples.
Ponds join across any temperature difference. Each river or swamp contact
joins only if both highs are known and within 8°C. A chain of valid contacts
forms one group. Depth still selects the threshold at each site. A missing
winter sample cannot join groups, and sea never joins inland groups.
Sector-level fallback and the native geometry join remain separate.

The CPU fixture reads the exact local Nas River control DDS. A fixed Winter
shift and the documented Hernand adjustment give about 0.29°C at the
recorded mark before weather. Supplying the maximum eligible snow cooling
lowers that to about −5.71°C. That crosses the default ground-cover
threshold while leaving the river above its Thin threshold. The
fixture also supplies an additional one-degree cold wave, which moves the
same inputs across the river threshold. These are separate offline inputs.

The behavior references are the project’s recorded climate/Auto ice
contract and retained build 179 settings. This module contains newly
written policy code. The control DDS used by the fixture comes from the
local game archive and stays outside source control.

## Authored water materials

The offline classifier reads a decoded HDA PAMI and its matching meshinfo.
It checks for the length-prefixed fluid trigger name and reads the material
names from the PAMI XML. It admits one exact authored label among Water,
WaterPool, Swamp and Sea. A WaterVolume auxiliary material does not supply
a surface type. A lava material can use TileType Water and still have a
fluid trigger, so neither marker alone identifies water.

The current group 0015 comparison found 4,860 admitted base-game labels
and 76 DLC labels. The twelve other DLC fluid-marked pairs are lava. The
base and DLC archives each contain a Sea record at the same virtual path
with different PAMI content. Keep the physical root and virtual path
together when using these results.

The archive comparison uses a retained read-only extractor to verify the
new classifier against native data. That extractor and the decoded assets
stay outside the independent repository. The classifier accepts already
decoded files and leaves missing or conflicting material data unclassified.
A Water label establishes an authored surface category. The river identity
at the recorded Nas River mark has separate placement evidence. Waterfall
sources, ocean connectivity and runtime body placement each need their own
evidence.

## Evaluating a world snapshot

The world evaluator connects the native-clock decoder, calendar, base climate
sampler, regional temperature and connected Auto ice rules. It takes copied
data from one loaded field. Day-driven Auto ice needs a qualified decoded
clock reading. Auto ice with a fixed season can proceed without one when
the field and climate are ready.
The adapter must establish field readiness independently of the native
formatter's fallback clock.

Each curtain request follows the desired cover of its qualified upstream
feed. Thick and Solid freeze the curtain. Open and Thin leave it flowing.
A river feeding the sea can therefore request a frozen curtain while the sea
remains open. Unknown feed identity or an unavailable upstream result yields
no curtain request. Out-of-range body links refuse the snapshot.

The offline fixture uses the exact native climate at the recorded Nas River
mark. It supplies synthetic contacts, weather, feed links and clock records to
verify the combined decision path. The game integration must still qualify
actual field snapshots, upstream ownership, and publication.

The field callback can plan with a borrowed copy of water placements,
contacts and curtain feeds from that frame. It requires the same observer
lifetime, routed field selection and frame sequence before using the
water. With no water copy the callback can still plan climate. The
adapter must collect and hold the water copies for the call.

The menu thread can queue its newest confirmed calendar edit for the existing
field frame thread. A frame that finds the edit being written can continue
with the existing settings. A changed setting retires pending climate
preparation without resetting field identity or frame order. The owning
frame evaluates climate and water together under the new setting. A
duplicate, unqualified or superseded callback cannot consume the edit.
The adapter must plan synchronously before a later captured owner event.
It can queue validated water preferences through the same owner-frame
boundary. The latest confirmed ice and height settings carry forward
to later plans in that callback lifetime. The opening still comes from
the adapter's marked world position and must match the qualified site
and height. Native profile delivery and publication belong to the game
adapter.

The session returns the paired CPU words and RGBA rows with the request
that generated them. Before publication, it checks an authoritative
current field and current texture lifetime against that prepared request.
A missing texture, retired field or superseded request refuses the pair.
Process any newer qualified frame before this check. The game adapter
still needs to keep both observations valid while publishing the pair
together. The offline check does not write game memory or graphics state.

## Authored placements and registered water

In the base 2.04.08 archive, the known Nas River placement in sector
-40,-18 moved from record 160 to 159. Its SceneUID changed from 392475
to 395523. The 16-byte scene UUID, world/tile transforms, HDA path, PAMI
and surface mesh are identical to the retained placement. That continuity
identifies this authored placement. The UUID has to be qualified against
the current archive after each game update.

An offline water site now requires the authored and copied native
identities to agree on archive root, group 0015 PAMI path and scene UUID.
The copied registration must also belong to the currently qualified
field lifetime. The source uses the placement UUID, so repeated uses of a
PAMI and separate base/DLC assets with the same path remain distinct.
Missing or mismatched bindings leave the affected water and dependent
curtain unchanged. Material classification still comes from the verified
metadata pair. A curtain's upstream feed remains a separately qualified
relationship.

Current authored identity does not establish that the native registration
callback can supply this binding. The offline evaluator accepts it only as
copied evidence. The live collector and waterfall feed identification
remain open.


## Fixed ice, height requests and prepared parts

Fixed Off, Thin, Thick and Solid select the cover for each qualified inland
body independently of the calendar and climate map. Fixed Thick and Solid
also request a frozen curtain when the upstream feed is known. Both Auto and
Fixed keep qualified sea water open at its authored height.

The evaluator can pair ice with an offset from the authored height between
−3 and +3 world units. Zero requests the authored height. The preparation
check requires the surface, fluid, collision, swimming queries, navigation
and effects to report the current target, placement, field lifetime and
request revision. This rejects stale readiness even if it was for the same
cover and height. The check runs offline. Connected-network coverage,
native atomic publication and seasonal runoff are separate work.

A marked thaw opening adds a bounded circle in world units to one qualified
walkable-ice placement. Mark qualification takes separate authored and
registered convex cells for the same placement and level. Each cell must be
known to contain water throughout, with no dry islands. The full disc must
clear every edge in both cells. Ambiguous bindings, field changes and level
changes leave the ordinary ice target. Surface and collision preparation must
report the same request-bound contour. Its 64 chords inscribe the marked disc
with less than 0.01 world units of inset across the allowed radii. The other
water parts must report the same request. The offline contour replay uses the
audited native-height Nas River square and a synthetic registration. Within a
qualified convex cell, the planar partition keeps the original shoreline
and shares the same indexed inner edges between open water and walkable ice.
Native footprint collection, preview drawing and geometry publication are
separate adapter work.

The offline Nas River footprint check reads the base 2.04.08 sector and
named PAM/PAMI. It separates the flat Water surface from the WaterVolume
stream. Cancelling opposing triangle edges in packed XZ leaves an outer
166-edge contour and a three-edge exclusion contour. The known authored
test point has enough clearance for a conservative convex cell at native
height. This checks authored render coverage for one placement.

The optional HKX check follows all 15 convex children of the matching base
asset and verifies the stored point sets against their linked planes. One
child's side planes enclose the witness square through the entire stored Y
range. The pinned executable's shape-instance descriptor at 0x6ce6250
names quaternion, translation, leaf flags, scale and relative child shape
at offsets 0, 0x10, 0x1c, 0x20 and 0x30. The compound walk uses a 0x40-byte
stride and skips a child when bit 0 in the leaf flags is set. All 15
serialized children pass that predicate and have identity transforms.

Using the authored scene pose, the witness child's projected top is about
0.025 world units below the render plane. The native body descriptor names
its own 80-byte hkPreciseTransform at offset 0 and its shape at 0x78.
A native basis consumer reads the columns at 0, 0x10 and 0x20 from the
body accessor. The position writer at 0x45a44d4 stores float XYZ at 0x30
and the float residual at 0x40. The adjacent reader widens both triples
before adding them and compares only XYZ. The offline pose matcher
verifies the existing active body and shape witness, requires a finite,
right-handed rigid basis and preserves the position residual in double
precision.

The copied-record join keeps the Scene address and generation, Mesh
address and PAMI lifetime with the selected attachment through token
creation and world binding. It checks that the body pose and classified
fluid hit came from the same bound token, full handle, body and top shape.
The named placement still requires its original package delivery. The
join requires the hit's X and Z to equal the mark rounded to the
packet's float precision. It keeps measured fluid Y separate from the
body's translation.

The gameplay adapter still needs a protected observation of the live
compound and a hit at the marked point before it can admit the registered
footprint. The offline join does not establish that the hull, render
surface or sampled fluid covers the full opening.

The defaults and scope come from the recorded water controls and physical
water contract. The independent implementation contains new source.


## Copied native water source

The pinned 2.04.08 image has a Scene initialization call at 0x3df53df.
The caller passes the same Scene at 0x3df53cd and keeps its pointer on
return. The copied-source decoder admits this return point. The separate
guarded streaming consumer at 0x3df7140 includes removal dispatch.
Its caller return is insufficient to identify newly registered water.

The decoder takes a bounded Scene copy, its component pointer list, a
typed Mesh and its typed PAMI reference. The Scene UUID is at +0x200.
The Scene lists components through +0x210 and +0x218. The Mesh backlink
at +0x60 resolves through the weak cell's +8 to the same Scene header.
The PAMI reference starts at Mesh +0x138 and its path slot is at +0x160.
The result is a view into the copied path buffer.

The reference loader passes the virtual path to the resource manager
and retains the returned header at Mesh +0x168. Its typed readiness
method checks the byte at header +0x30. The enclosing typed PAMI
resource starts 0x28 bytes before that header. The manager call at
0x3fc2ac0 is a path-keyed resource cache lookup. It can return a
retained resource and does not identify its physical archive.

A copied source can exist while delivery is pending. Qualification
requires a ready parent, the same nonzero resource lifetime in both
observations, an observed physical archive root, and the expected
SHA-256 of that root's decoded PAMI. The catalog lookup is by root
and canonical path. Exact base and DLC bytes at the shared sea path
have different SHA-256 values. The fixture rejects cross-root
matches, earlier lifetimes at a reused address, and retired parents.

The future collector still has to connect physical delivery to the
resource lifetime. It also owns native Scene registration, streaming
guard and retirement checks. The independent decoder reads only
caller-owned copied bytes.


The synchronous package worker calls 0x1589d20 to resolve the virtual
request. It receives a concrete filename from 0x155a3f0, which formats
the selected root, group and PAZ ordinal. The worker passes that
filename to its file opener. It copies the offset, packed length,
decoded length and packing byte to the retained file descriptor.

The independent source gate compares a completed observation's
canonical absolute PAZ filename and descriptor with the verified
entry from that physical archive. It still requires the full decoded
payload digest and the matching PAMI resource lifetime. A bare
basename, loose replacement or different offset cannot qualify.
This check is for copied observations. The live link from the package
reader's successful delivery to the retained PAMI handle remains open.

### Streamed Scene removal

In the pinned image, Core table 0x60ed268 dispatches slot +0xa0 to
0x3e34e00. Its guard calls surround the context update at 0x3e34f4b,
using Core +0xf50. The update calls the stream consumer at 0x3defd86.
The consumer obtains a Scene owner from virtual +0x410 and dispatches
removal at 0x3df7507. The other direct caller at 0x3e44dd5 belongs to a
separate cleanup route.

The offline matcher requires the three return witnesses and the
copied Core/context links. It compares the Scene pointer, UUID and
generation with the earlier source copy. It resolves the same owner
header through Scene +0x78 and through context +0x58, then checks the
live-header predicate and the actual removal arguments. The observer
must assign the Scene generation independently of the PAMI generation
and carry the original token across deferred work.

This identifies one removal dispatch. The actual held lock, coverage
of other teardown paths, water registration, physics completion and
publication remain separate qualifications.

### Mesh water attachments

The 2.04.08 Mesh selector at 0x36e4300 uses the retained child header
at PAMI parent +0x90 for a named Mesh. Its alternate Mesh +0xe0 route
is outside this source matcher. A nonzero child byte at +0x39e gates
construction of the Summer companion. The selector places that object,
with table 0x6093528, at Mesh +0x248. Other branches use the primary
slot at +0x240. The two branches that construct Cold call 0x3a02a40,
whose table is 0x6094e38. Slot occupancy alone cannot identify Cold.

The offline matcher accepts the two verified selector returns and
requires the original Mesh, Scene and PAMI generations. It checks the
current Mesh-to-Scene and attachment-to-Mesh weak links, the retained
PAMI header, and the matching slot, concrete table and retain flag.

The Cold and Summer table entries at +0x3b8 reach different cleanup
bodies. Cold collects its opaque +0x1b0 token when it differs from the
all-ones sentinel. Summer collects entries from the array at +0x1b8
and count at +0x1c0. Both dispatch through the owner at global
0x70ddac8 +0x10750 when available, with a fallback virtual dispatch.
Selection does not prove token registration, and dispatch does not
prove completion.

### Attachment token stores

Cold calls its builder from 0x3a03ba4 and 0x3a0413e, then writes the
returned token at +0x1b0. Summer calls the shared factory from
0x3a316aa and appends its return to the array at +0x1b8. The append
increments +0x1c0. Summer later mirrors its first entry into +0x1b0.
Cold's builder uses the same factory. Both use all ones as the invalid
token sentinel.

The copied write matcher checks the selected attachment's address,
concrete type and lifetime generation, then compares the captured
factory result with bytes copied after the witnessed instruction.
Cold's common continuation can also be reached without the store.
For Summer the witness is the count increment. The matcher needs
only the newly appended entry and the array metadata.

Factory dispatch reaches virtual +0x60 on the selected interface.
The default interface can route to different owner subobjects. A
token stored in an attachment establishes its identity for subsequent
checks. Physical owner membership and collision or swimming activation
need their own evidence.

### Owner queue retirement

The concrete physics owner has table 0x60e16a0 and publishes itself at
global 0x70ddac8. Its constructor puts the queue at +0x10750. Cold
and Summer cleanup pass a scalar or a list, respectively, to
0x3cd9040. Both derive the lane from the inverse of attachment +0x64
bit 0. The fallback virtual call is a separate route.

The ordinary queue path appends tokens to lane-specific lists.
The normal owner update at 0x3cec2c0 calls the first drain at
0x3cec4ce. It filters body tokens into two batches at 0x3cd9c10.
The proxy at 0x6e90190 receives lane 0 at 0x3cd9cb6 and lane 1 at
0x3cd9ccf through slot +0x80. The slot resolves to removeBodies at
0x34f25b0. The separate +0x210 dispatch at 0x3cd9d7e removes
constraints. The later bounded pass at 0x3cda140 uses separate
containers at queue +0x140 and +0x190.

The offline matchers bind a cleanup token to its attachment lifetime
and the published owner/queue pair. The body drain match checks the
lane-specific call, proxy target and exact indexed token copy.
Completion, ambiguous duplicate requests and the shutdown and
fallback routes require separate evidence.

On the default world, the removal wrapper's +0x80 dispatch resolves
to 0x453db40 on world +0x18. Its per-body loop loads the packed handle
at 0x453e870, derives the row from the low 24-bit index, and clears
active bit 0 at 0x453e8d5. At 0x453e873, R10D still holds the full
handle. At the clear, RBX holds the row, R12 the world interface,
and RDI still identifies the same batch entry. There are no calls
between these two observations. The replay requires the same stack,
receiver and batch entry, then checks the remaining row index in R10D.
Its pre-store event invalidates an earlier observation with the same
world, row and full handle. The caller must supply those events in
order. The event describes deactivation on this route. Allocation
removal and other deactivation writers require separate evidence.

The pinned image also clears the low state bits at 0x45332d3 before
writing the packed handle and allocation flags. At 0x4542ef5 a
different route clears the state, marks the packed index invalid,
and clears the allocation flags before copying the replacement
row. At 0x4534dc4 a state update clears the same low bits and then
sets them from a register. The removal-loop event alone cannot
maintain a body cache across these routes. Use a fresh membership
observation inside a verified native ownership interval.

### World token membership

The qualified factory call at 0x3505a7d selects a world and calls its
+0x18 interface. The independent matcher binds that receiver and the
result to the originating attachment lifetime and the same factory
invocation. It currently admits
the typed default world shared by context +0x60 and the fallback
global. An override pointing to a different world needs its own
qualification.

The terminal world +0x20 predicates at 0x3ccfef0 and 0x3ccff90 check
presence and active membership. A token with its top bit set supplies
the packed handle directly. Otherwise the native resolver translates
it for the same world. The low 24 bits select one row from a page of
42. The predicate checks the full packed handle and flags +0x54.
The active predicate also checks bit 0 at +0x8c.

The matcher requires the exact page and row addresses and the native
predicate result from the same owned observation. It can distinguish
an absent or recycled row from an allocated inactive or active row.
That active bit describes the native predicate. It does not certify
complete collision, fluid or visual publication, or establish why
a token is absent.

A separate copied-register replay follows the active predicate from
0x3ccff9c to its success branch at 0x3cd0020. Both observations use
the same original RSP and RBX receiver. At success, before AL changes,
RAX is the page, RCX the row offset, R8D the page index, and R9D the
packed handle. The replay checks the page and row arithmetic against
that handle, and confirms the same bound token is current. The
negative branch, nested entry, missing event or retired token clears
the pending observation. The result describes membership at the
native test and carries no later body lifetime.

### Active body mass-property dispatch

In the pinned executable, the caller checks the active predicate at
return 0x3cbcd71, then looks up the same token through world +0x20
slot +0x80. At return 0x3cbcd8d it reads the body's shape pointer at
+0x78. The byte at shape +0x18 indexes the dispatch table through image
RVA 0x704f550. The caller takes the function pointer from the type's
0x200-byte row at +0x38 and passes the shape to it at 0x3cbcdb1.

The matcher checks the active predicate, returned body and shape, and
the exact dispatch entry from one owned invocation. Indirect tokens
require the body accessor's separate resolution at 0x3ccfe92 to match
the full packed handle, including its generation. A recycled index can
otherwise select the same body address. The caller uses the signed
output to select a fallback, then stores a scalar in its per-token
property array. The same dispatch and
fallback fill the source record for a converter that writes the typed
hknpShapeMassProperties property. This is a shape-property consumer.
Player contact and swimming require separate evidence.

The executable's AICondition_CheckSwimable virtual at 0x24ca7a0 reads
an actor's +0x2d0 virtual result. The checked ClientActor-family tables
resolve it to 0x5bb180. Its position-query branch calls 0x209f0a0,
which compares object IDs from its selected query record and a list of
candidates before calling 0x20b33a0. That helper calls 0x20b4410 and
compares its scalar output against two thresholds. This route gives a
separate swimability anchor. The records' relationship to Cold and
Summer tokens, player movement and native lifetime synchronization
still need qualification.

The AI evaluator has a second branch. ClientActor +0x2d0 at 0x5bb180
reads its actor state through actor +0x68, context +0x40 and owner
+0xd8. It copies the 0x70-byte record at +0x108. When status +0x58
is zero, 0x5bb39d recomputes that stack copy with 0x7d5bf0. The
recompute helper tests the selected user and active actor flag. A
separate actor flag also permits the detailed builder, so reaching
that builder does not by itself establish player ownership. This
detailed branch can issue the class-8 fallback when its preceding
sample leaves the fallback path eligible.

The cached or recomputed condition returns 2 if status +0x59 is zero.
Otherwise it returns 1 when +0x52 is zero, or 0 when +0x52 is nonzero.
The named AICondition_CheckSwimable caller preserves return 2 and
normalizes the other returns to 0 or 1. Its position-query branch
instead uses 0x209f0a0. Keep all three condition outcomes distinct
until the AI graph's consumer establishes what each means.

The movement predicate at 0x9763d0 copies the same record layout
through its movement receiver +0x60, context +0xd8 and status +0x108.
It also recomputes when +0x58 is zero. Its outcome requires +0x50 to
be zero and checks additional movement state at +0x2ee and +0x458
on context +0x140, along with the earlier +0xf90 and +0xf70 gates.
A return from this predicate and a return from the AI condition
therefore describe different decisions.

The native update writes the working status at +0x1478 through
0x7d6660, then copies 0x70 bytes to +0x108 at 0x7e065c. Its detailed
builder can take the fallback at 0x7d62ef. The fallback publishes the
first ray's XYZ only after its clearance query misses. R8 points to
the XYZ output at caller RSP+0x40. R9 points to its success byte.
The depth arithmetic at 0x7d62fe reads caller RSP+0x5c, which is Y
from the separate RDX input vector. At 0x7d630b the caller passes
the R8 result slot to a helper that overwrites it. The result must
be copied before that reuse.

The offline fallback replay joins the selected player's first hit
with the clearance miss on the same receiver and the same RDX and
R8 query packets. It checks the invocation, success byte, return
value, and exact XYZ bits copied before the caller reuses the result
slot. The condition and movement readers consume fields of the
rebuilt or cached record. The first ray's body key remains within
the contact route. A separate consumer still needs to establish
which native state selects swimming or footing for the player.

### Actor water queries and physical contact

The current CheckHeadInWater evaluator at 0x24ca850 reads a selected
actor position and calls 0x209f5c0. The helper forwards to 0x20b41d0,
which calls the navigation sampler at 0x217ca50 for its default and
candidate voxel levels. When the sample returns class 4, the actor
evaluator compares the returned surface Y with the head position.
This qualifies the navigation height route. The marker
ApplyUnderWaterPhysics in the graphics instance path selects a
shader permutation from a shared byte.

The older movement-query notes provided candidate locations for
the generic physics path. Current executable bytes confirm that
0x3cfc5e0 calls 0x3cf8fc0 and converts its last 0xa0-byte hit through
0x3cfa980. The normal dispatcher at 0x3512f50 selects a world by
the TLS lane and calls through world +0x20. Its current default
target at 0x45b4ec0 reads +0xb70 and +0xbc0 relative to that subobject.
The fields are +0xb90 and +0xbe0 relative to the whole world.

In the pinned executable, the query returning at 0x7d80a7 requires a
hit and classification 8 from the same receiver. Classification
takes the converted packet's key at +0x40. The route reads the
original hit's XYZ at +0x08 before its separate clearance query.
The converter rounds raw +0x18 to float, then adds the current
origin Y at RVA 0x71c08f4. For X and Z it splits the rounded raw
position into 1000-unit tiles using truncation toward zero, adds
the origin tile and local offsets, and normalizes the local carry.
The offline matcher checks the stored tile, local and recombined
values and rejects a wrapped tile. Its +0x60 raw key reaches the top-shape
accessor, which reads body +0x78 before any child selection. The
offline matcher checks the copied query, classification and active
body identity together. Its result reports the hit position in
the converted packet's frame. The height stays separate from the
authored render height and the stored collision shape top.

The default presence path keeps the generation bits. The converter
passes the raw hit key from +0x60 to 0x3d0c940. Physics proxy slot +0x70
resolves to 0x3509790. On the default lane it dispatches to 0x3ccfef0
through the world +0x20 interface. A direct key supplies its packed
handle. An indirect key uses the world's resolver. The low 24 bits
choose the row, and 0x3ccff72 compares the full 32-bit handle to row
+0x50 after checking allocation flags.

The classified fallback keeps the key only within the first query
packet. It reads result +0x40 for the class check at 0x7d80c9. The
clearance query at 0x7d816a reuses that packet. On success the helper
copies the saved XYZ and sets its output flag at 0x7d8184. Neither
the first key nor the resolved object from result +0x50 is returned
to its actor caller. The first result is the body-identity witness.

The actor status builder can take that fallback at 0x7d62ef. Its
depth branches store a normalized value at status +0x48 and
comparison flags at +0x50 and +0x52. The update at 0x7e0eb9 works on
the status at receiver +0x1478. At 0x7e065c the update caller starts
copying that record back to +0x108 under an actor guard. The consumer
at 0x9763d0 reads the cached record and can recompute it when needed.
Its result depends on status +0x50 and other actor flags. One caller
at 0x98cb59 uses that result to gate a path that updates two actor
scalars at +0x3d4 and +0x3d8.

The upstream dispatcher iterates actor records. Its actor update
can enter through the session identity test or a separate predicate.
The identity test compares ClientActor +0xa0 to the selected pointer
at session actor manager +0x58 and checks ClientActor +0x94. Slot
+0x178 on the three typed ClientActor-family tables implements the
same comparison at 0x5b3aa0. The guard table 0x5946978 identifies
the selected pointer as a CommonUserActor. The independently named
main-player error path at 0x6f49da uses 0x192d830 to follow that user
pointer to its +0xd0 actor and acquire a guard. The identity test at
0x5e2185 also calls this helper. A copied owner witness can require
the session selection and the guarded actor to agree, without
admitting the alternate predicate by itself.

The separate offline player-hit matcher qualifies the fallback returning
at 0x7d62f4. The fallback receiver is the status object. Its +0x68
context links to the typed actor at +0x08. The replay checks the current
session selection, the actor's user link and the user's main actor, and
requires the successful CommonActor guard from the selected-player path
at 0x5e21bb. It then matches the first class-8 hit against the same active
water body through the existing matcher. The caller must supply the
nested hit and the separate ownership witness under their protected
lifetimes. No native collection or invocation is wired to this replay.

The scalar update is part of position correction. The actor-list
update reaches 0x976b70 through 0x9463d0. One of its paths reaches
0x98cad0 through 0x9775a0 and 0x960460. The correction uses the
cached-water predicate and a separate query at 0x98ccef. The
result packet's +0x40 key must classify as 0x38 or 0x39 on that path.
This packet has its own body identity, separate from the first
class-8 water hit. The correction clamps a scalar step with the
frame interval, retains the scalar and decay value at +0x3d4 and
+0x3d8, and can write XYZ and tile fields into its output packet.
It sets packet +0x101 at 0x98ceb8. One caller passes the same stack
packet to 0x979240, whose guarded handler branch copies the flag to
receiver +0x630 at 0x979487.

The exact cached predicate return at 0x98cb5e gates this correction.
It reads the movement receiver at +0x60, then context +0xd8 for
status and +0x140 for the physics object. A matching copied replay
requires cache +0x58 to be nonzero and checks the native result
against status +0x50, physics mode +0x2ee and physics byte +0x458.
The predicate can also supply an actor virtual query at slot
+0x370. Other direct consumers have different effects. The branch
at 0x7f39bc forwards the result to a boolean variant event, and the
branch at 0xe4f5f8 belongs to AbyssGlideEffectUpdaterScriptComponent.
The store at 0xe4f6f4 belongs to that effect component.

The offline correction-hit replay checks the movement type and global
enable byte, then qualifies the cached predicate and the query receiver
from the active session at +0xd8 and its query owner at +0x10.
The query returns at 0x98ccf4. Its last collector entry is converted by
the common hit converter at 0x3cfbce0. The classification at 0x98cd1b
reads the same packet key. The replay matches that key, its resolved
handle and top shape against the active world and water body. The
class-8 fallback and the correction query require their own caller
sites even though their raw packets share a converter.

The physical contact route uses the CharacterPhysicsMoveControllerScript
stored at physics +0x1b0. The factory installs vtable 0x5a9ae70 and
initializes the controller's query receiver from image +0x70dd0f8.
Slot +0x10 calls 0x1311810 with the packet and enters the worker at
0x1311840. Its query returns at 0x1311a2a with an array of 0x58-byte
converted hits. The same converter used by correction and status takes
each raw 0xa0-byte hit. It copies the body key and subkey into the
converted entry at +0x40 and +0x48. The winning entry supplies the
contact packet key at +0x78, subkey at +0x80, position and object.
The subsequent classification affects the material field. It does
not gate the key and subkey stores in the controller.

The caller at 0x397f10d passes the same packet to the contact handler.
The replay requires the eligible type-0 branch to publish both fields
at support +0x1c0 and +0x1d0 through physics +0x2c0. The type-1 and
type-2 branch clears the key and can leave the previous subkey there.
The replay uses the winning hit's body resolver and top shape to match
an active generation in the same world. Its evidence is scoped to
one physics receiver.

The scheduled movement branch at 0x999476 reads an actor from
scheduler +0x298 and calls through its component's movement owner at
+0x1a0. The owner links back to the actor. The same actor's component
+0x40 supplies the root and root +0xc8 supplies movement. The movement
object links to the actor at +0x68 and to context at +0x60. Context
+0x140 supplies the physics receiver for 0x9667bb. The same receiver
continues through 0x3983470 and 0x397b017 to the support publication.

The offline player support replay checks that chain and independently
matches the selected session user and their main actor. The native
actor and movement guards in the outer calls release before the
physics update. The substep loop at 0x3983475 can publish again in
the same movement update. After the loop, the branch at 0x39835ba
can reach 0x3977d50 and publish a reset packet for the same physics
receiver. The loop exit at 0x398347b precedes that branch.

The completed-update replay carries the selected substep as copied
values. It requires the physics return at 0x9667c0, the same update
and last publication sequence, and the matching final support record.
The current Scene, attachment, world and active body generation must
still match. A fresh protected selection must still link the same
session, selected user and active main actor at completion. A matching
Scene removal or attachment retirement clears
the collector's current lifetime. An unobserved publication or lost
lifetime invalidates completion. The replay checks protected copies
supplied by its caller. The actor guards already released before the
physics call, so this return alone does not authorize a native read.

The offline trace accepts an outer call at 0x9667bb and its return at
0x9667c0 with the same original stack and physics receiver. Inside
that interval, the publisher at 0x397f710 receives physics in RCX,
the packet in RDX, and its caller return at the top of the native stack.
The six verified direct callers all advance the publication sequence.
A later publisher clears the previous sample even if the bytes happen
to stay equal. Only the selected substep caller can supply a new
qualified sample. The trace now requires register observations just
after both primary stores, at 0x397f9c4 and 0x397f9d7. Each has
the publisher entry stack minus 0x58, RBX physics and RDI packet.
RCX is record +0x1c0 after the key store and record after the subkey
store. RAX and EAX contain the corresponding stored values. The
shared tail is reachable without either primary store. The publisher
can also copy the previous primary key and subkey into the alternate
fields on entry. That copy is separate from a new support sample.
Unknown sites, mismatched receivers, lost events and nested outer
updates invalidate the trace. It still expects protected copies for
selection, completed support and current body membership.

The scheduler can invoke the same movement loop from two sites,
0x9a0703 and 0x9a0738. Both reach 0x9a07a0, which clears the phase
word at image +0x70dc13c before tail-dispatching 0x9993e0. Use the
actual invocation and stack identity to pair support observations.
That phase word supplies no ownership witness at the movement call.

On the checked movement branch, the physics call at 0xb08784 returns
before 0xb08790 calls the follow-on consumer. In its eligible
support path, R8 contains physics and RAX the support record. The
native read at 0xb0275b puts the primary key into R14. At 0xb02762
the key is still primary, before the all-ones test and the alternate
key load at 0xb02768. The replay records the movement call first,
then requires the same physics and support record after completion.
The two callees' stack frames place the physics call at movement
RSP minus 0x1a0 and the key read at movement RSP minus 0x80. A
consumer observation must match both the movement owner and the
caller's return. It can confirm the primary key once. A subsequent
movement call, publisher or reported loss discards the expectation.
This observation supplies no fresh subkey or body membership.
The consumer releases its initial actor guard at 0xb026e1 before the
key read. The later entity lookup does not protect that earlier read.
The other checked consumer reads support +0x1c0 at 0xb7c505
after releasing its actor guard at 0xb7c29f. Its apparent +0x1d0
read is a stack array, not the support subkey. The selected-actor
guard at 0x5e21bb follows a native comparison of actor +0xa0
against manager +0x58. Its constructor follows that user's +0xd0
and retains the resulting actor. At 0x5e21bb the original lookup
guard and the main-actor guard are both live. Their stack offsets
are +0x118 and +0xf8. The read-only source pairs 0x5e21b6 with
0x5e21bb on the same stack, copies both guards in one read, then
copies the retained actor header and verifies its type, active
flag and user link. It does not follow the session or manager
pointers. It reports the actor selected by this invocation. The
movement return does not inherit either guard.

The physics owner's mode-zero world update has a separate outer scope.
At 0x3cec57a the owner passes the TLS receiver and a 0x60 descriptor
at RSP +0x278. A completed descriptor of 0xe5 at 0x3cec593 means
this invocation acquired the two exclusive SRW locks at image
+0x71751c8 and +0x71751e0. The low success bit also occurs on
inherited scopes. The alternate TLS path uses a different lock.
The matching release starts at 0x3ceca96.

Within that interval, 0x3cec59c passes the manager from owner +0x340
to 0x34ed1d0 with mode zero. Its queue loop reads the world from
manager +0x60 at 0x34ed770. At 0x34ed782 it dispatches to the
command interpreter using world +0x18. One interpreter branch reaches
the default removal slot +0x80. The outer return at 0x3cec5a1 is a
candidate for a fresh copy after the dispatch. In initialization,
0x3cea5d8 constructs the manager with the fallback world, and
0x3cea5fa stores that manager at owner +0x340. The constructor
stores the world at +0x60, publishes the manager at 0x70dc2f0 and
returns that same address. A collector can check these links again
for the current observation. The earlier owner drain precedes this
scope. When image +0x7174b28 is zero, the removal wrapper also
reaches the default world via 0x34f2916 and the removal slot at
0x34f2934 without constructing its own local scope. The known
owner drain acquires an enclosing scope at 0x3cd9bd2 before both
lane dispatches. For zero mode, this helper enters a lock scope
or selects a thread-local command buffer. In the buffer branch,
the wrapper uses TLS +0x98 while the scope depth at +0xd4 is
positive. The concrete buffer interface has table 0x5fa4748.
Its slot +0x80 writes opcode 3 and one token and lane per 0x20-byte
record. The mode-zero manager queue interprets that record under
its own scope. At 0x452a11b the default world receives a one-token
removal. The copied matcher checks the exact call, world, target,
record, token and lane. That observation supplies request identity.
The later body-row store supplies the deactivation event. Other
callers, Scene streaming and the actor's completed support record
still need separate ownership evidence.

The indirect membership predicate calls 0x443bcd0 with the resolver
at world +0x10e8. Its table address, mask and shift live at offsets
+0, +8 and +0x10. It multiplies the opaque token by
0xff51afd7ed558ccd, selects a 0x80-byte bucket using the shifted
hash and mask, and uses the top hash byte to shortlist occupied
entries. The full token and occupancy byte are checked again before
the value is returned. The copied-byte reader checks up to 16
consecutive probe buckets in that order, including wraparound.
The home bucket supplies the native probe limit. A hit must match
the full key before its packed handle is compared to the current
row. Direct tokens go straight to the same row decoder. Unresolved
indirect lookups supply no membership result. The reader expects
the caller to supply copies from one protected observation.

The separate actor status update takes the counted actor guard at
0x7e05ec, then publishes its status record. That interval belongs to
the status publication, not the movement support update. Connect
their observations only through independently qualified ownership
and ordered events.

The actor movement update reaches the mode selection at returns
0x96063d and 0x960e75. The typed actor's virtual slot +0x370
establishes its movement link through actor +0x68, component +0x40,
and actor root +0xc8. The selection reads physics through movement
+0x60 and context +0x140. It captures the old mode from physics
+0x2ee, calls the selector at 0x9755e7, and forwards the new value
to the setter at 0x9755fe if it changed. The setter stores that
byte at 0x397cdbf. Movement +0x3ad is the early override for mode 2.
The remaining selector branches produce 0 or 1. Separate reset
and reset-recovery callers can enter the same setter.

The offline replay checks these call sites and the actor, movement
and physics receiver chain against copies from one protected update.
It requires a witnessed store and matching mode before and after.
The replay establishes a raw mode change on a typed actor. Selected
player identity, a connection to the water-body hit, and the meaning
of each mode in swimming or footing remain open.

The exact native AI chart factory maps 0x289 to
`AICondition_CheckSwimable` and 0x28a to `AICondition_CheckHeadInWater`.
The swimability condition's typed virtual at 0x24ca7a0 calls the
actor slot +0x2d0. All three identified client actor types use
0x5bb180. The actor method obtains its status owner through actor
+0x68, component +0x40 and actor root +0xd8. Its native gate at
0x5bb1b0 chooses between a spatial query and a copy of status +0x108.

The cached branch checks record +0x58 and rebuilds its local copy
when stale. With a fresh copy it returns 2 when record +0x59 is
zero and returns the inverse of record +0x52 otherwise. The typed
condition preserves 2 and normalizes the remaining results to a
boolean. The offline replay covers the already-fresh path. These
are a named AI water condition's results. Its caller and cache
fields do not establish the controlled player's locomotion mode
or the ground-contact transition on refreeze.

The status builder resets record +0x52 at 0x7d5705. On the detailed
path, 0x7d6470 sets it from the movement conditions or the comparison
of normalized depth against the actor threshold. Later checks can
override that value at 0x7d648c and 0x7d6495. The zero-mode branch
sets the same field from its own depth comparison at 0x7d64f7.
Record +0x50 is a separate comparison. The spatial swimability path
does its own query and does not consume these cached fields.

The status update also has a selected-player path outside the AI
condition. At 0x7e6ac8, client actor slot +0x178 identifies the
active actor whose user matches the current session selection.
That branch reads owner +0x15a at 0x7e6aec, corresponding to record
+0x52. It returns whether the byte is nonzero. The caller writes
that boolean to the same owner at +0x1be0 at 0x7e64a3. It compares
the previous value at 0x7e6575 and has a native event path on change.
The offline replay also checks the selected user's main actor link,
the status owner and the exact read, return and store.

On the direct native update path, 0x7e05cd calls the worker at
0x7e0bb0. The worker rebuilds owner +0x1478 at 0x7e0eb9 and calls
the water-state writer at 0x7e10ea. The selected branch still reads
owner +0x108 during that call. The outer update acquires an actor
guard at 0x7e05ec after the worker returns and copies +0x1478 into
+0x108. All 0x70 bytes have been copied at 0x7e069c. The replay
requires the same owner and update and checks the copied bytes. It
can observe different values at the earlier write and the later
publication. The first hit's body is not carried into either record.

The reader at 0xa0f020 is slot +0x338 of ClientAiActorComponent.
The optional change call at 0xc7e970 serializes the actor ID and two
one-byte fields into a message with ID 0xa8f. These routes establish
state exposure and notification. The collision and character footing
transition remains a separate native path to verify.

### Native water observation lifetime

The marked-point caller writes zero to query descriptor +0x28 before
0x7d80a2. The ray helper's object-specific scope at 0x3cf9444 requires
type 4. Its destructor runs at 0x3cf94a8, before the hit conversion.
That scope does not cover this marked-point route.

The ray dispatcher and top-shape accessor both branch on 0x7174b28.
Their alternate paths enter 0x34eaa70 with flags 0x42 and release
through 0x34eae20 before returning. The helper may take a native lock
or rely on the current thread's existing scope. The ray and shape
scopes are separate. The default branches have no corresponding
scope around the dispatch. Body removal has its own conditional
0x40 scope at 0x34f280c and a path that bypasses it.

The top-shape accessor stores body +0x78 and calls 0x44272c0. When
shape +0x08 is nonzero, that helper increments the reference at +0x10
atomically. A successful converter call can therefore hold the top
shape from 0x3cfad2a to its release at 0x3cfad91. This covers the
shape allocation. Body membership, Scene ownership and the hit's
origin still need independent lifetime evidence. The caller classifies
the hit after the converter releases the reference.

The physics owner update releases its pre-drain scope at 0x3cec4c2,
then drains queued bodies at 0x3cec4ce. It enters a separate 0x60
scope at 0x3cec57a and releases it at 0x3ceca96. The return from the
drain is outside both of those scopes. Scene streaming dispatches
through another receiver at 0x719cb28 around its consumer. A second
writer at 0x40ee822 and 0x40ee909 uses the same Scene receiver. The
checked paths provide no shared owner interval for the Scene, body
and hit.

The actor status fallback at 0x5bb39d calls 0x7d5bf0 after releasing
its local object scope. One branch then tail-calls 0x7d5c90, which
can enter the classified water query at 0x7d62ef. The actor update
at 0x7e0eb9 reaches the same helper through 0x7d6660. These paths
identify actor consumers of the query. Player ownership, a common
writer barrier and the timing of an in-game observation remain open.

A live collector needs a proven owner interval or separately held
lifetimes with checks for intervening changes. A shape reference
and a callback return are insufficient to admit an opening.

### Navigation tile selection

The position query at 0x20b3a80 visits copied candidate records with
a 0xb0-byte stride. The selected receiver at 0x20b3c17 reads a
NavigationVoxelLevel under its own guard. The level's +0x198 table
holds tile pointers. The lookup returns at 0x217c9dc and checks the
tile's stored coordinates before sampling it at 0x217ca32. The tile
also links back to the level at +0xa0.

The independent matcher requires the exact table slot observed in
that invocation, the matching tile coordinates and level ownership,
and the same tile at the sample call. The query path merges compact
voxel samples and later derives a scalar from their heights. This
evidence qualifies the source of one navigation sample. Seasonal
attachment ownership and the player's physical water and footing
results still require their own evidence.

### Navigation cache refresh

The cache miss branch generates an 11-byte sample before the write
at 0x217e6c3. The provider comes from image slot 0x70dbfe0. Setup
constructs it at 0x3ce87b0 with the same table as the physics owner
used for seasonal attachment cleanup. The table resolves the guarded
voxel dispatch at 0x2179d8a to 0x3ce2390 and the separate column
dispatch at 0x217a05a to 0x3ce6f90.

The voxel method initializes the sample, then calls 0x3ce25b0 and
0x3ce2dc0 on its ordinary geometry path. Both reach the collector
at 0x3ce1160. Its shared query object can forward the bounds to a
physics world +0x20 interface and gather shape data. The compact
sample can combine results. The type and index of an individual
contributor still need to be tied to a seasonal attachment.

The write at 0x217db70 replaces nine sample bytes and merges
classification bits at the cell indexed by the same coordinates.
The native reader retries at 0x217e7b8. The independent matcher ties
the generation, write and reread to one tile, level lifetime, cache
block and cell. It requires both published owner slots to point to
the observed provider, and the voxel dispatch and writer to share
the same unchanged sample buffer. It accepts a classified sample
when the stored and returned bytes agree. The adapter must supply
copies from the same protected invocation.

### Resident navigation cache reset

The serialized import sets block +0x29 and adds occupancy. The
regional reset takes a separate route. NavigationUpdater consumes
0x40-byte requests from its manager and passes the selected bounds
and mode to the level reset. The producer at 0x20a1320 queues the
two bounds, region key, readiness value and two mode bytes.

The bounds walk reaches the guarded tile at 0x217c688. Its direct
indexed clear returns at 0x217def3. The clear writes nine empty
height bytes and clears the classification and material bytes. It
decrements block, tile and level occupancy once. The filtered mode
clears only a previously classified cell with bit 0x40 set.

The offline matcher links that clear to the next cache miss and
regeneration in the same retained block and level lifetime. It
requires protected, ordered copies and stable aggregate counters
around the clear. Column, shared-block and released-block paths
need separate evidence. The relationship between the queue request
and a seasonal physics attachment change remains unverified.

### Physics notification and navigation reset

The field setup at 0xb94d91 passes the same physics provider it
publishes at 0x70dbfe0. The field stores that provider at +0x210 and
registers a callback through its +0x138 slot. The callback thunk at
0xab8dd0 leads to 0xab3b30.

On its guarded path, the callback passes the event token to
getBodyPhysicsData at 0x3514e00. The default world branch calls the
body accessor at 0x3514f0f and reads the row's retained scene
reference at +0xb8. The scene bounds helper at 0x824190 can produce
the region key through the linked object. The callback queues bounds
and that key at 0xab3de0 with both mode bytes clear. Event kind 1
skips that queue call. The four (1,0) keyed callers inspected use
the scene bounds helper, while the (0,1) call at 0xb96e9a is wired
through the phase termination path.

Registration appends a 0x20-byte entry to the provider at +0x10688.
The provider's +0x148 slot at 0x3cf1d20 dispatches that list via
0x3d29450. The registered entry with mode zero follows the direct
call branch, which forwards the token, event kind and bounds.

The default-world removeBodies route reaches 0x453db40 through
world +0x18. Its callback phase reads a separate list. A connection
from that phase to the provider registry and delivery for a seasonal
token still need evidence. Physical player contact is also open.

### Navigation shape contribution

The default world bounds collector at 0x45b5100 delegates through
its +0xb70 field and names the scope TtWorldQueryAabb. Its returned
keys pass through a filter before being copied into 0x40-byte
candidate records. The ordinary secondary collector preserves the
full key in the 0x18-byte records consumed at 0x3ce2c8c.

The conversion at 0x3ce7870 can pass that key to 0x3513c00. On
the qualified default world branch, slot +0x80 on the world +0x20
interface selects the body. The accessor returns its shape at
body +0x78. The non-compound branch can change sample byte +0xa.

The matcher checks that one selected list entry resolved to the
active seasonal body and its top shape in the same world and
changed byte +0xa of the provider sample. Direct keys need the
full packed handle. Indirect keys need the original seasonal key
and its separate body resolution. Other contributors can update
the sample again. Compound children, the alternate world and
physical player contact still need separate qualification.

The concrete SIMD bounds query at 0x46a7200 reaches the key
append at 0x46a6e87. It finds a body row using the tree hit index
and reads the emitted key from body +0xb0. The matcher checks
the published query owner, its world body manager and the appended
key against the active membership row. A query may instead pass
through a checking wrapper, which has a separate receiver path.

The generic query conversion at 0x3cfa980 copies the hit value at
record +0x60 into result +0x40 and copies the adjacent fields
individually. It passes that same value to 0x3d0c940, which checks
it through the physics proxy and uses the body-physics lookup at
0x3514e00. When the guarded object lookup reaches its store, it
writes the resolved pointer at result +0x50. These fields are
evidence for generic hit identity. The current player movement
caller and its consumption of the result remain unverified.

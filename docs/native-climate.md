# Climate transfer on Crimson Desert 2.04.08

Observed on the on-disk executable for Steam build 26480954, SHA-256
`c94ad6c3ea54970a6d2da7a2719753210a7728a91698ed3405dd9125470ed98f`.
Addresses below are relative to the executable image. The exact code-window
hashes and fixture evidence are in the project transition receipt.

- The path at `0x5ef9668` names `texture/climate_texture_1.dds`. The whole-file
  route at `0x2ebecb0` uses that literal and calls `0x28ceb30` to decode the DDS.
  The typed `PAClimateTexture` route from `0x40c3d20` through `0x40c47a0` calls
  the same decoder. The exact native file has a single 512 × 512 RGBA8 level.
- Both CPU paths then call `0x28cf1a0`, which jumps to `0xde277a0`. The callee
  gets dimensions and row scale from its arguments and allocates the typed
  map's own storage. The loop at `0xde27847` reverses rows and reads file bytes
  0, 1, 2 and 3 into bits 24–31, 16–23, 8–15 and 0–7. The resulting word is
  stored at the vertically mirrored position. The CPU grid component implements
  this transform for the admitted square file layout. The writer frees the
  previous grid at object offset 0x18 before replacing it. A resident update
  needs a qualified phase that protects readers for that entire operation.
- Two distinct callers pass the same path to `0xc12fe0` through a named
  resource-reference route. This establishes a separate resource request from
  the CPU DDS conversion. GPU resource dimensions, upload ownership and when
  those references become resident still require qualification.
- The predecessor described the first file byte as B and mapped the high
  byte of the packed CPU word to the daily high. The actual native header
  names the first byte red. The offline sampler below uses that channel.
  Its connection to visible snow still needs a player comparison.

The offline fixture checks every word in both the original and the locally
generated winter DDS. Compile with a C++20 compiler and run the fixture with
two paths outside the game directory. The Windows verification used
MSVC 14.37.32822 and SDK 10.0.22000.0. WSL used GCC 11.4.0.

```text
g++ -std=c++20 -Wall -Wextra -Werror runtime/climate_grid.cpp runtime/test_climate_grid.cpp -o test_climate_grid
./test_climate_grid /path/to/baseline.dds /path/to/winter.dds
```

The decoder returns caller-owned words. A future runtime needs to pair CPU
and rendered changes through verified resource lifetimes and keep the native
map available when either route refuses. This batch performs no calls into
the game and installs no hooks.

The independent transfer preflight takes an immutable observation of the
named, completed RGBA upload. It compares every row with the decoded native
file, respecting row pitch and the accessible byte range. This rejects
matches based on just a prefix. Both returned representations come from the
same winter candidate. Changing the DDS header, raising the temperature
byte or altering any other channel rejects the whole pair.

The upload fixture uses local copies of the actual native and winter DDS
payloads. Its padded upload footprint is synthetic. It verifies identity,
channel ordering and arithmetic without claiming that the game's live
allocation, copy state or lifetime has been observed. The path-aware
constructor at `0xc12fe0` calls `0x3650eb0` and returns a texture reference
with table `0x5ff4828`. That constructor keeps the normalized path at offset
0x28 and initializes offset 0x30 to null. The caller at `0x3acb4fb` creates
the reference in guarded static storage at `0x74f8f00`. The caller at
`0x10f2d8d3` constructs an embedded reference at owner offset 0x40. Both
are request identities.

The same reference table dispatches through slot 0x2c0 to the resolver at
0x3651400. It passes the path at offset 0x28 to the texture manager, whose
slot 0x10 reaches the routine containing the native LoadTexture label.
The resolver releases the old retained handle at reference offset 0x30 and
moves the returned handle into that slot. Its readiness predicate at
0x36513d0 requires both the handle and its inner texture, then reads the
inner texture's byte at offset 0xae. This gives a native readiness signal.
GPU copy completion and the data lifetime after that signal remain open.

One named LoadTexture branch calls 0x3a4f870. Its fallback normalizes the
original resource path through 0x28ceae0, also used by both CPU climate
readers. The texture file reader has additional branches with different
owners. The shared path helper does not establish that they use the same
physical read, the same archive group, or the same time of completion.
The bootstrap now checks the exact resolver and file-reader code windows on
disk. It does not call or attach to these routines.

- [D3D12 subresource footprint](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_subresource_footprint)
- [D3D12 row size and row pitch](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-getcopyablefootprints)

### Native coordinates for the startup probe

The current sampler at `0x28cf380` divides X and Z by the grid spacing.
For each negative quotient it subtracts one before truncating to an
integer. It then adds half the map dimension. That negative branch is
observable at exact negative grid boundaries. The DDS uses the reverse
of the CPU grid's row order. The result selects the centre region used by
the sampler, which blends nearby texels. The test patch includes all
adjacent texels around the mark.

Initializers at `0x241993` and `0x241a93` assign 80.0 to the two defaults
copied by the CPU map reader. The sampler reads the high byte of each
packed word, divides by 255 and scales the interpolated result to the
-50 to +50 range. This confirms the current CPU temperature input. The
rendered-snow response still needs the control/winter comparison.

The offline C++ sampler uses the default 80-unit map. The native sampler
chooses one adjacent cell per axis by comparing distances to its two
neighbors. It interpolates four normalized high bytes, along X first and
then along Z. The independent implementation rejects nonfinite inputs,
incomplete grids and positions that would cross the native one-cell
border. Its return value represents the climate-map input before any
in-game time, altitude or weather adjustments.

Using the exact Nas River trial DDS files, MSVC and GCC both report about
25.29 C for the control and -14.71 C for winter at the recorded bank.
The four contributing DDS texels are columns 128 and 129 in rows 310 and
311. These are offline values for the requested data. A player comparison
will establish how the current game uses that data.

### Single-level DDS compression

The CPU reader passes the loaded buffer and byte at RVA 0x70dbebe to
0x28ce900. Its target at 0xde24b90 checks that byte and the DDS stored length
at file offset 32. With both nonzero, a single-level RGBA DDS follows the
fallback descriptor branch at 0xde24c5f. The native package reader sets the
flag when it selects the Package worker. With the flag or stored length
zero, the CPU path transfers the buffer as-is. That makes an exact raw
payload independent of this flag on the CPU route.

The graphics DDS header parser at 0x3b8dd00 uses the same flag. It copies
the header and clears the compression fields in its descriptor when the
flag is off. For the single-level format, the fallback at 0x3b8e49a supplies
the header length and the two recorded size fields. The texture data worker
at 0x3a4bc10 dispatches to the same decompression routine as the CPU reader
at 0x1589380. In the one-block branch that routine passes the compressed
and decoded lengths to 0x1467f80.

The paths establish native support for the exact representation used by the
admitted base archive. They leave open how a particular DMM manifest entry
is delivered to each reader, including which descriptor and sizes reach the
graphics worker. The mounted preflight continues to accept exact raw bytes
and identifies matching repacks separately.

### D3D12 initial-data call

For the pinned executable, the outer table at RVA 0x6132cc0 maps
factory slot +0x78 to 0x416c310. Its result receives the TextureD3D12
table at 0x6132b90 and retains the outer owner at +0x10. The native
factory stores that same result in the outer owner at +0x30. The inner
table maps +0x128 to 0x416c3e0.

The backend invokes 0x3c07520 at 0x416c62c only on its initial-data
branch, after successful allocation and with a nonzero first source
pointer. It returns the saved allocation result at 0x416c631. A separate
positive branch at 0x416c64f sets +0xae to 1 and returns success without
the initial-data call. Load success and the readiness byte alone cannot
establish an upload.

The copied-call check joins the exact 0x416c631 return site, receiver,
source descriptor and reciprocal D3D12 owner links to the named
texture generation. It represents entry into the initial-data routine.
The routine can repack data through 0x3c05d50 and send it through
separate command paths. This initial-data call check stops at invocation.
The direct path below qualifies later submission and completion evidence
for the same texture lifetime.

### Native creation descriptor

The register producer qualifies the allocation before accepting the initial
upload. The ordinary graphics method builds the resource descriptor at its
RSP +0x60 and passes it to 0x416cb70. At either qualified creation call,
the native frame is 0x158 bytes below the initial-data entry stack.
The saved descriptor and caller chain identify the same selected worker.
RSI preserves the typed graphics object and RBX is its +0x100 output slot.

| Pre-call RVA | Device and output arguments |
| --- | --- |
| 0x416d537 | The graphics backend's device at +0x918 and COM slot +0xd8. The IID and output are at RSP +0x30 and +0x38. |
| 0x416d2a9 | The extended device at +0x928 and COM slot +0x260. The IID and output are at RSP +0x48 and +0x50. |

Both routes pass the descriptor in R9 and heap properties in RDX. The
producer requires the default heap, a 512 by 512 Texture2D with one array
slice, one mip, one sample and quality zero. It admits RGBA8 typeless or
UNORM, the default texture layout, and flags zero or simultaneous access.
This excludes render-target, depth-stencil, and unordered-access bindings
for this admitted resource. Qualified copy and resolve writers still count.

The output slot must be readable and null before the call. The common result
at 0x416d53a supplies HRESULT and the filled output on the same stack.
The resource identity must still match at the initial upload and before
the copy. An occupied output, failed return, rebound resource or creation
without the qualified call pair refuses publication. The alternate call
at 0x416d4be and reuse branches still need separate qualification.
The descriptor does not establish that previously submitted queue work
has completed.

### Retained D3D12 timeline demand

The initial-data handler has a path that acquires a command context
at 0x3c076eb, stages through 0x3c0796c, and reaches the command-context
wrapper at 0x3c07986. The initial handler discards the wrapper's result,
so the copied matcher requires its positive return separately.

When context +0x7f0 is empty, 0x3c07acc passes the current timeline pair
at context +0x5b0 to the owning texture. The native helper selects
a texture +0x20 entry using the nested timeline owner's +0x4c index.
It can retain a larger value in the same slot. The matcher requires
the pre-merge entry to identify the same timeline for that larger
value. The caller stores the index in the texture at +0xaa. The
matcher joins these copies for
the same named texture generation and upload invocation.

This establishes the retained timeline demand before the acquired
context is returned. The immediate submission matcher for lane 2 also requires the
CopyTextureRegion, successful Close, ExecuteCommandLists and
successful Signal observations for the same command recording.
A fresh native fence result after submission and name retention must reach
the retained demand.

The offline replay admits an original map from a complete, ordered
capture of that path. It checks a full RGBA8 copy into subresource zero
and compares the staging rows captured at that exact record event to
the verified archive fixture. The final comparison must occur within
the capture window.
It rejects resource replacement, an intervening command-list reset,
a competing submission to the same destination and overlapping staging
changes before the observed fence completion. The replay takes one
capture spanning at most 4,096 observation ordinals and 256 invalidation
events. The returned map owns its pixel snapshot.

The capture interface requires lossless lifecycle observations and
immutable copies supplied by its caller. The CPU fixtures simulate those
observations. The ASI does not yet collect them from the running game.

### Ordered D3D12 capture

The bounded CPU collector assembles a replay from one candidate upload and
its ordered event window. It requires the actual observation at each ordinal
through the supplied endpoint, even when an observation is unrelated to the
candidate. Gaps, duplicate candidate events, missing stages, producer-reported
loss, more than 4,096 events or more than 256 invalidations refuse replay.
The producer must supply immutable snapshots and accurately classify events.

The staging reservation start at `0x2f02769` stores the resource-relative
byte offset. The cursor write at `0x2f027ac` stores that offset plus the
requested byte count. On the owned-context route returning to `0x3ba4586`,
those fields become the selected slot's offset and length. The collector
requires the same cursor and buffer owner at both stores, and ties their
range to the native resource and successful staging allocation at
`0x3c07910`. Retirement or overlapping reuse of that resource before fence
completion invalidates the replay, including reuse before the allocator
returns. Pool footprint disposal at `0x3b80750` invalidates a pending copy
using that metadata. After CopyTextureRegion records, that disposal leaves the
copied footprint intact and does not count as backing resource reuse.

Replay also requires distinct record, Close, Execute, Signal, native fence
return and resident entry snapshot events. A synthetic ordered stream assembled
around the existing DDS fixtures covers this route. Live event collection and
gameplay qualification are pending.

### Observed texture copy

For the named worker's default upload, the pre-call observation at
`0x3b7f71f` checks the native frame's dispatch return and stack-local
copy locations. The list holder from context +0x8c0 must contain the
RCX receiver, and its COM slot +0x80 must match the R10 target.
The adapter requires zero destination coordinates and a null source box.

The destination location must point to the named texture's current native
resource, subresource zero. The source footprint must match the selected
pool layout plus the reserved offset. Before reading mapped data, the
adapter checks the retained buffer owner, resource, mapping and capacity
again. It copies the span from the placed offset through the last used
texel, including inter-row padding. Replay checks that the copied span
lies inside the reservation and compares each row to the archive fixture.
The paired return at `0x3b7f722` must be observed on the same worker
and native stack before any later candidate submission event is accepted.
This is a void COM call.

### Observed direct submission

The bounded submission adapter accepts Close at 0x3b76d25 only from the
ordinary upload's dispatch. The two caller return addresses and the
typed context must lead to the retained holder, base list and COM
receiver. The matching 0x3b76d28 return must have a nonnegative HRESULT.

At 0x3b80ef4 it verifies immediate lane 2 submission, the exact context and recording,
the engine queue and native receiver, and the actual list-array header
and count. It copies at most 64 base-list pointers from the verified
inline or grown array. The recording's base list must occur exactly
once, at the end. The paired 0x3b80ef7 void return is required before
Signal. An intervening reset of that holder invalidates the recording.

At 0x3b80844 it matches the native queue, fence and value to the same
typed timeline and checks the lane 2 caller. The 0x3b80847 return must
have a nonnegative HRESULT. The fixture supplies copied observations
for these stages. Signal submission alone does not establish completion.

### Observed fence completion

The prior-entry comparison at 0x3c07a66 runs during the upload before
retention and submission. It excludes the active queue. The bridge uses
the fresh GetCompletedValue call for the signalled fence instead. It
qualifies the timeline's typed getter slot, the COM call at 0x3b74dd0
and the same-stack returns at 0x3b74dd3 and 0x33ba094. The native wrapper
stores the fresh result at timeline +0x30 before the outer return.
A result below the retained value leaves the candidate waiting for a
later poll. The engine cache at +0x28 can still be older at this site.

After a sufficient return the adapter copies the named owner's retained
resource and exact timeline slot before replay. Observed retirement,
overlap or a competing write invalidates the candidate where applicable.
The fixture exercises a lower sample followed by a sufficient sample.
The engine can invoke the getter from multiple paths. Static evidence
and the fixture establish the observation contract. How frequently
the running game polls this fence while the named texture is resident
still requires live observation.

### Startup capture profile

For 2.04.08 the existing Windows bootstrap checks the base profile first.
A separate SHA-256 covers 5,113 bytes in 93 raw PE windows for the D3D12
route. These include the initial-data and staging calls, recording and
submission, queue and fence construction, primary assignment, native queue
binding and the known retirement sites. The profile also covers the
alternate queue type and its adoption site, which the D3D12 observer refuses.
A capture-window mismatch leaves the calendar request available. The ASI
checks the mapped image separately after both disk checks pass.

An observation producer supplies readable views from the verified native
phase while the source is still valid. The capture buffer copies every byte
and list span as each event arrives. It accepts at most 4,096 ordered events
and 2 MiB of snapshot payload for one candidate. A gap, failed copy or budget
overflow discards the window. Finish seals it and passes the owned snapshots
to the existing replay checks. Native addresses are identifiers in replay.
The admitted map owns its pixel snapshot.

The caller serializes access and reports dropped observations. A live
producer still needs to establish coverage for every invalidating event.
The CPU fixture overwrites and releases the original staging pixels, copy
arguments, Execute array and name bytes before replay.

### Mapped climate image

The pinned PE strips base relocations and has an empty relocation data
directory. The loaded check requires base `0x140000000`. It checks the
1,024-byte header first and then the 93 windows at their mapped RVAs in the
same digest order as the disk profile. The ASI copies only committed image
ranges of its own main module, refuses guard and inaccessible pages, and
requires a complete copy. A range that spans page regions is checked in
chunks. The bootstrap reports disk and loaded results separately.

The offline fixture reconstructs only the approved ranges from the pinned
file. It checks wrong base, changed header, changed queue binding and fence
lifetime code, unavailable ranges and short reads. The checked windows do
not cover mutable game state or establish native callback coverage. The ASI
build contains the passive startup check. Live startup remains pending.

The local 9.7.4 winmm loader resolves and calls InitializeASI at 0x21894
and 0x2189f. Its GetStartupInfoW and GetSystemTimeAsFileTime wrappers
pass the caller and API name into the deferred dispatcher at 0x31260.
The pinned game imports both APIs. Its image also has protected TLS
callbacks and an entry stub in .tls$. The checked imports and call sites
provide no ordering proof between loader dispatch and the first renderer
queue birth. The ASI leaves startup capture unattached.

The deferred dispatcher has an optional caller-origin check at
0x312a7. When enabled, it passes the wrapper return address to
GetModuleHandleExW with flags 6 and compares the result with
GetModuleHandleW(NULL). This can constrain caller identity. The checked
callers, protected TLS and process entry still leave first dispatch
relative to renderer initialization unverified.

### Named worker capture

The ordinary texture worker called at `0x3a4fa22` carries the path descriptor
in RDX and the outer owner in R9. The worker follows the descriptor to
StringData and text. The bridge asks its provider for three complete,
bounded copies of that chain before it allocates an upload capture. It
requires the exact native virtual path `texture/climate_texture_1.dds`.
It retains the selected invocation identity and owner after the request
bytes expire.

The factory call at `0x3a4fc9c` passes that owner to graphics construction.
At the admitted initial-data entry, RCX identifies the graphics receiver
and R8 the source descriptor. The bridge copies the verified owner,
receiver and descriptor into the existing capture. At the ordinary worker
return it accepts AL equal to one, then copies the owner to read the
retained graphics pointer and file child.

The named snapshot is taken at `0x36515e2` after the owner store. It verifies
RDI as the reference, RSI as its owner slot and RCX as the same retained
owner before copying its path and children. It checks the same generation
and file child through the existing named readiness and replay matchers.
The successful D3D12 allocation path writes the readiness byte before
returning to the initial-data caller.

The producer supplies unique thread and invocation identities and reports
overlapping worker entries. It provides readable copies for each admitted
phase and classifies unrelated observations before passing them to the
replay. The offline fixture uses register values and copied memory ranges.
Native capture callbacks and coverage are pending.

### Staging register observations

The capture derives the reservation and cursor records at `0x2f02769`
and `0x2f027ac`. It reads the saved cursor and verifies the typed upload
buffer, native resource and available range. The cursor's retained buffer
and the observed next offset must match the reservation.

The allocator's positive return at 0x3c07910 links the command context,
pool and the RDX output at the upload's RSP+0x70. The fifth argument at
RBP-0x70 is separate layout scratch. The staging-copy return at
0x3c0796f precedes the validator. Its Map return at 0x3ba47b9 must match
the RDX output and slot and reproduce the reserved pointer. The
positive return at `0x3ba4856` must return that slot and leave the descriptor
consumed. The adapter then copies the bounded pool, buffer and layout
records for the existing replay checks. Before copy recording, an observed
overlap, buffer retirement or selected pool disposal ends the candidate
before further reads. Replay also checks for reuse after recording.

The CPU fixture uses copied registers and local byte ranges, including a
separate decoy for the layout scratch. Runtime coverage remains pending.

### Observed timeline retention

The context acquisition return at 0x3c076f0 must identify the typed
context inside the exact initial-data stack. The same context and stack
must survive through staging and the positive recording-wrapper return
at 0x3c0798b. At 0x3c07acc the adapter checks the typed graphics object
and timeline pair. It copies the previous entry after checking the
owner's slot index against the graphics object's table length.

The helper must return that index in AX at 0x3c07ad1, and 0x3c07ad8
must observe the matching stored index and entry. A larger retained
value requires a previous entry for the same timeline. Close cannot
advance without the matched store. The CPU fixture covers this sequence
and also checks that a new slot receives the current context value.


### Register observation producer

The offline producer accepts a serialized, contiguous stream of register
snapshots. The source associates nested callbacks with the ordinary
worker's entry stack. The producer verifies that entry, all four upload
return addresses, and the reservation caller before selecting the
existing bounded readers. It uses the stream ordinals to identify the
worker, upload, list recording, retained timeline and fence poll.
The name and fence may arrive on a different thread. They join by the
retained owner or signalled fence rather than the worker stack.

| Phase | Pinned callback RVAs |
| --- | --- |
| Worker and graphics entry | 0x3a4fa90, 0x3c07520 |
| Native resource allocation and result | 0x416d2a9, 0x416d537, 0x416d53a |
| Context and reservation | 0x3c076f0, 0x2f02769, 0x2f027ac |
| Allocation, staging and Map | 0x3c07910, 0x3c0796f, 0x3ba47b9, 0x3ba4856 |
| Copy call and returns | 0x3b7f71f, 0x3b7f722, 0x3c0798b |
| Timeline helper and index | 0x3c07acc, 0x3c07ad1, 0x3c07ad8 |
| Close, Execute and Signal | 0x3b76d25, 0x3b76d28, 0x3b80ef4, 0x3b80ef7, 0x3b80844, 0x3b80847 |
| Worker result and name | 0x3a4fa27, 0x36515e2 |
| Fresh fence call and returns | 0x3b74dd0, 0x3b74dd3, 0x33ba094 |

The producer derives these invalidations from pinned register sites and
readable object identities. The same ordered replay checks their
impact on the candidate.

| Callback RVA | Captured identity and effect |
| --- | --- |
| 0x416b6a0 | Graphics texture in RCX, table 0x6132b90. Clears readiness and the texture index before resource release. The destructor at 0x416b590 calls this same method. |
| 0x3b814f0 | Engine timeline in RCX, table 0x60be980. Releases its native fence from +0x38. |
| 0x4144e30 | Staging buffer in RCX, table 0x6131aa8. Retires the native resource at +0xd8. |
| 0x3b802d0, 0x3b80750 | Staging pool in RCX, table 0x60be960. The destructor destroys the vector at +0x30, and the separate disposal method releases its footprint layouts. |
| 0x3b76993, 0x3b7699b | RDI retains the typed command context on both branches. Its +0x8c0 points to the holder whose +8 matches the COM Reset receiver. The producer verifies slot +0x50, the branch discriminator at holder +0x10 and the branch-specific R8 before recording the holder identity. |
| 0x2f02769 | A reservation outside the selected worker uses EDI and R12D for its byte range. RBX +0x30 identifies the typed buffer, whose +0xb4 capacity bounds the range on the resource at +0xd8. |

A matching reset before Execute conservatively invalidates the
recording at the pre-call site, including when Reset would fail.
A staging reservation is checked for overlap through fresh fence
completion. Missing or untyped identities refuse the capture. Known
sites may still emit unrelated events when their exact lifetime differs.

### Competing texture writes

The producer retains destination resource identities on the native
base list, using the typed context in RBX, its holder at +0x8c0 and the
COM graphics receiver at holder +8. Both region-copy sites use RDX
for the destination location, at RSP +0xa8 for 0x3b7f71f and RSP +0x88
for 0x3b7e28f. Both verify the target at slot +0x80. The whole-resource
copy at 0x3b7dd68 uses RDX directly and dispatches through slot +0x88.
The resolve at 0x3b7f9b6 also uses RDX directly, through slot +0x98.
The producer accounts for writes from the first stream event, including
before the climate worker starts recording.

At ExecuteCommandLists, the producer verifies the engine queue in R13,
its native receiver and slot +0x50. It copies the bounded array at R8
using EDX and checks the base list of the typed context in RDI against
the last submitted entry. A matching resource on any submitted list
invalidates the candidate. An earlier submission retains its resource
identity until the candidate's own copy identifies its destination.
A foreign Execute of the candidate's recorded list also refuses.
A recording outside the submitted array does not count as a write.

Every recording needs a successful Reset observed in the current
stream before either recording or submission. Both pinned branches
reach 0x3b7699e before EAX is overwritten. The producer matches the
thread, stack, typed context, holder, base and graphics interface.
Successful Reset clears the prior writes and establishes the new
recording. Failure keeps an established recording or leaves a new
list unknown. Every submitted list, including an auxiliary one, must
match its observed holder and graphics interface. Pending or missing
resets, changing list identities and table overflow refuse capture.
The observer bounds list identities, list/resource pairs and early
submitted resource identities to 64 each.

### Queue work before the selected worker

The producer accepts an inventory of typed engine queues before the
first stream event. Each queue at table 0x60be910 retains its native
queue at +0x3e8 and its primary timeline at +0x118. The timeline at
table 0x60be980 points back to that engine queue at +8 and retains the
native fence at +0x38. Engine queues, timelines and fences must have
distinct identities and must match again at the worker boundary.

The pinned initializer can give multiple engine lane 2 wrappers the
same receiver. The queue factory sets +0x3f0 from +0x3d0. The initializer
creates a native queue or retrieves the backend's cached queue at
+0xaa0, copies it into the wrapper's native slot and adds a reference.
Lane 2 maps to D3D12 COPY (3). In the submission path, "direct" refers
to an immediate call instead of a batched submission. A duplicate
native pointer requires both wrappers to have lane 2, the same backend
in both fields, and a matching cache pointer.

For every native queue, the producer observes a fresh completed fence
value, a later successful Signal at a strictly larger value, and a fresh
same-fence poll reaching that value. Either wrapper's primary fence can
qualify an aliased native queue. The Signal must follow the last
observed Execute across all its wrappers. The paired callback sites are 0x3b80ef4 and 0x3b80ef7
for Execute, 0x3b80844 and 0x3b80847 for Signal, and 0x3b74dd0 and
0x3b74dd3 for GetCompletedValue. Each pair matches the thread and stack,
and the queue operations cannot overlap within this preamble. The
pinned Wait at 0x3b808cb does not signal or submit a list.

The fresh value must equal the last observed Signal. A value already
complete before Signal, a failed or missing return, an unexplained
advance, or later Execute leaves the queue unproven. Observed queue
clear, destruction, initialization, swap at 0x3b80bc0, or tracked
fence retirement invalidates the inventory. A different queue cannot signal a tracked
primary fence through the qualified wrapper.

The retained upload must signal a value strictly above the last completed
sample and every previously observed Signal to its own primary fence.
A completed alias can drain the native queue, but it does not supply the
upload fence's starting value. The producer pairs each
primary Signal call with the same timeline, engine queue, thread, stack,
value and native fence at return. It refuses overlap on that fence and
raises the completion bound only on a successful HRESULT. The upload's
own request must advance the bound. A fresh poll above the confirmed
bound refuses the observation, while a later confirmed same-fence
Signal can explain a higher sample. The fixture checks a successful
later signal, an omitted or failed one, and a return from a wrong stack.

This observes drain of work queued through the recorded Signal. Reset
does not discharge previously submitted commands. The source still
needs complete inventory and callback coverage and proof that each
primary fence has a single writer, including work queued before the
stream began. The constructor at 0x11b0d09d increments backend +0x5a
to allocate an identifier. It provides no active inventory by itself.
The primary timeline is created before the D3D12 wrapper is initialized.
The base constructor uses backend +0x3d0 and calls its factory slot +0x60
at 0xf8e7ff2. For the D3D12 backend table 0x6122fa8, the slot leads through
0x40f54b0 to the CreateFence path. The observer pairs 0x11b0dbff and
0x11b0dc02 using the base queue type, backend, factory return address,
thread and stack. It also checks the device, initial value and flags,
timeline +0x38 output and successful HRESULT.

The constructor stores the returned timeline at queue +0x118 and copies
it to +8. The observer requires the matching assignment at 0xf8e802c.
The derived factory installs the D3D12 queue table and sets +0x3f0 later.
The fixture leaves +0x3f0 unset during fence creation and rejects a queue
whose assignment event was omitted even when its memory matches.

The observer then accepts CreateCommandQueue at 0x11018f1b, its return at
0x11018f1e and the wrapper binding at 0x11018fa0. The call checks the
lane-mapped descriptor and the output at queue +0x3e8. A cached binding
requires an observed native origin on the same backend. Sealing rechecks
the recorded primary timeline, native identities and shared cache. Loss
or incomplete pairs refuse the inventory.

The handoff consumes the startup observer at its last accepted ordinal.
The drain observer imports the inventory, compares its native identities
against the recorded births and continues at the next ordinal. A seal's
coverage must start at the first startup event. Explicit loss, missing
ordinals or rebinding between verification and import refuse the handoff.
The startup phase accepts birth callbacks and explicit unrelated events.
If relevant work, retirement or unsupported dispatch precedes the
handoff, the source must report it and the startup replay refuses it.

The alternate wrapper uses the same base constructor via 0x33bc9e0 and
subsequently sets table 0x60bf1b8. It keeps a backend object at +0x3e8
and uses +0x3f0 for a lane index. Those fields have different types from
the D3D12 queue and backend pointers.

A complete live source still needs verified callback and lifetime
coverage. In Windows SDK 10.0.22000, the CPU ID3D12Fence::Signal method is
at byte offset +0x50 of the native x64 fence vtable. The known game
timeline wrapper exposes GetCompletedValue and SetEventOnCompletion at
the native slots +0x40 and +0x48. Their observation gives no evidence
about CPU Signal. A native method observation must cover the actual
fence identity and any interface aliases. The handoff creates no
coverage or exclusive-writer receipt. Only the offline fixture supplies
those claims for its scripted events.

### Alternate queue and CPU fence writers

On the alternate queue table, slot +0x10 at 0x60bf1c8 resolves
to 0x33bda40 and queues a timeline and value at wrapper +0x198.
Slot +8 at 0x60bf1c0 reaches 0x3b8b130. That path consumes the
buffered timeline's +0x38 handle and its value into the signal
arrays. It calls the delay-import slot at 0x703e728 with the
queue from wrapper +0x400 and a submission with a timeline-info
extension. The delay descriptor at 0x6cc1c28 resolves this entry
to vulkan-1.dll vkQueueSubmit. The D3D12 capture refuses this
alternate wrapper. These observations establish its API and
object layout without proving whether any interop exists.

The D3D12 timeline's native +0x38 interface has two observed
wrappers. 0x3b74dc0 calls slot +0x40 to get completion.
0x3b81580 calls slot +0x48 to register an event. The SDK also
assigns CPU Signal to +0x50 on both ID3D12Fence and ID3D12Fence1.
Neither observed game wrapper calls that slot. Queue Signal
uses +0x70 on a different receiver. Full startup observation
still needs coverage of the actual native fence identity,
including any aliases and writes outside the checked queue wrapper.

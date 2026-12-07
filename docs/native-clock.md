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

## Client field ownership and update order

During session initialization, 0xbdc205 copies the context's +0x38 field
wrapper into the descriptor passed to the client owner initializer. That
initializer stores the wrapper at owner +0x1260. It supplies that same
wrapper to the time producer at owner +0x11a0, member +0x20, and to the
transition controller at owner +0x11c0, member +0xc0. The independently
traced session publication copies the same context +0x38 into its +0xc8.

The CommonField base has separate ClientField and ServerField
constructors. ClientField's time getter index virtual at +0x60 returns
the 16-bit field at +0x2ba. A controller selection path writes this index.
Its clear path copies the old index into +0x2b8 and writes 0xffff to
+0x2ba. The frame path advances the controller before calling the time
producer. A valid selection index can precede loading completion, so
these observations establish owner identity and update order only. They
do not make the index a readiness signal.

The bootstrap disk profile now covers the shared-reference assignments,
frame calls, getter, select and clear edges, and named loading condition.
An eventual observer must obtain readiness and clock from the same
current owner in a verified native phase. The bootstrap remains a disk
check, with no native calls, hooks or live reads.

## Ordinary completion and copied observations

For the pinned image, the frame controller dispatch at 0x855d66 handles
phases 1 through 0x17. Its ordinary terminal edge writes 0x18 at
0x8565ed and dispatches a byte-valued notification at 0x85662a. This
follows the stage-0x17 guard at 0x85658d through 0x8565d6. The same
terminal value and notification also occur in a separate finalization
routine at 0x859754 and 0x859789. A caller at 0x9652639 can invoke that
routine while an earlier phase is active. A terminal phase alone is
therefore insufficient.

The offline world evaluator requires a copied ordinary-completion identity
and matching before/after terminal observations for the same selected
ClientField lifetime. The collector must issue a new nonzero generation
for a new lifetime or transition, including when a field index is reused,
and invalidate old completion before taking further copies. The frame
controller's optional guarded object and the separate script loading
condition both read a byte at +0xc3. Their object identity and the
semantics of that byte across both paths remain open.

At 0x22a9bd0 the getter branches to fallback on an unselected index.
It also falls back if the indexed registry entry's +0x6a byte is zero.
Otherwise it copies the 32 bytes at entry +0x48. The copied-field
collector accepts time only from the registered write at 0x22a9bf2.
It issues a new generation at the selection store at 0xaaae2f, retires
the matching token on the clear store at 0x98308df, and accepts ordinary
completion only at 0x8565ed. Alternate finalization or an observed
departure from terminal phase retires the matching lifetime. A fixed
season can operate on a qualified field without a clock.

The adapter must deliver events in native order and bind later callbacks
to the token from their original selection. The collector processes
caller-owned copies offline. The session owns the collector and parsed
calendar settings. It plans climate and water from the same qualified frame
and refuses preparation when the field retires or the request is superseded.
The bootstrap disk profile includes the two exact terminal stores. The
fixture replays copied events. Native interception and the event order at
an installed observer remain unverified.

## Why the shared notification cannot replace the observer

In the pinned image, the ordinary notification at 0x85662a and
the alternate notification at 0x859789 both pass byte 1 to object
0x713eca0 via 0x1544960. The alternate caller at 0x9652639 accepts
phases 1 through 0x17, so a subscriber can receive true without the
ordinary completion edge. The dispatch compares the new byte with
object +0x38 and returns before delivery if it has not changed. An
alternate true can therefore hide a later ordinary true.

The false publisher at 0x8551a4 is in a separate initializer at
0x854b40. The checked path sends the global event object and the byte;
the dispatch does not pass the originating controller, field index
or a generation. A false transition is not a qualified clear for a
particular field. This rules out consuming the shared notification by
itself, including reading its cached byte as a readiness flag. It does
not rule out observing each sender directly under a verified lifetime.

The enclosing frame function at 0xbdfbd0 has a confirmed direct
caller at 0x6d689c, which loads its receiver from RSI +0x30. It calls
the transition at 0xbdffbd and the owner update at 0xbdffea. The owner
then calls the time producer at 0xa2f4a8. That producer can skip the
getter, and the getter can fall back before the registered copy.
An enclosing return by itself does not distinguish those outcomes.
### WinApp dispatch and the late callback list

WinApp and WinAppLauncher both route virtual slot +0x48 to
0x4245210. That routine pumps messages with PeekMessageW,
TranslateMessage and DispatchMessageW before it calls 0x6d6730.
This confirms which dispatcher reaches the enclosing field frame;
message handling provides no exclusion across game workers.

At 0x6d6893 the dispatcher calls 0x15e7db0 with WinApp +0x18.
The inspected lock branches release their guarded objects inside
that helper. The field call at 0x6d689c follows the helper's return,
so those scopes cannot bracket it.

The immediate indirect call at 0x6d68a8 uses WinApp +0x40, a
separate owned object assigned at 0x6d5839. The factory constructs
PackFileDownloadManager_Temp or PackFileDownloadManager_PASync;
their +0x10 slots resolve to 0x14932a0 and 0x1494a10. This call
belongs to the pack-file service and is not a field observer.

There is a separate late callback loop at 0x6d6a10. Its entries come
from 0x712e1e8, with count 0x712e1f0. A callback receives its own
receiver and the frame delta in XMM1, with no field or clock passed
on this route. The lock at 0x712e1b8 reaches EnterCriticalSection
before the traversal and LeaveCriticalSection afterward. It is
acquired after the field call and cannot protect that earlier
execution. No supported registration or lifetime contract for a
plugin was established. These observations are from the exact disk
image; they do not establish live dispatch order across threads.

## Copied owner route

For the pinned image, the frame calls the transition controller at
0xbdffbd and the owner update at 0xbdffea. The transition's clear helper
call at 0x856069 and select helper call at 0x8560f9 both take the same
controller. Each helper loads the wrapper from controller +0xc0 and uses
its pointee as the ClientField receiver. The select call at 0x857249 and
clear call at 0x857117 establish distinct return witnesses for the stores.

The owner update reaches the time producer at 0xa2f4a8. Its call at
0xb40918 loads the pointee of producer +0x20 and takes the registered
clock before any UI override. Initialization stores the same controller
at producer +0x18. At the registered copy, RBX retains the field receiver,
while RDI is the destination and YMM0 holds the 32 copied bytes.

The offline route decoder requires these links to agree in the supplied
copies and checks the ClientField vtable. The selection token keeps the
whole route as well as the generation and index. The caller must copy the
actual native receivers, caller return sites and previous completion phase,
in order. This fixture does not establish a safe live interception point
or cross-thread ordering.

The planning session takes routed selection, clear and completion events,
then checks both route copies around each planning frame. It qualifies the
clock's own caller, producer and selection before using the day. A current
frame whose owner, route or index disappears or changes retires the field
and drops queued climate requests. Reacquisition requires a new selection
and ordinary completion. A delayed frame or clear from an older generation
cannot retire the new selection. The observer assigns increasing frame
numbers at capture so a delayed or duplicate frame within the same selection
cannot replace a newer plan.

Only ordered observations from the authoritative current frame may report
loss. Planning frames can be delayed and cannot report loss on their own.
The Windows replay reads its settings through the exact bootstrap disk
check and profile parser. Its field events are copied fixtures. The ASI
does not subscribe to these events or publish native state.

## Bounded frame reader

The copied-register adapter accepts the transition call at 0xbdffbd
and the owner update call at 0xbdffea. At both sites R13 +0x28 points
to the current frame owner. RCX identifies the controller for the first
call and the owner for the second. The adapter checks that relationship
before following the owner links.

It reads only the verified pointers, field vtable, previous and current
indices, and transition phase. Two full sparse samples must agree,
including all links and state fields. The resulting frame owns those
values. It shares route checks with the bulk-copy decoder. The CPU
fixture covers both sites, 154 bytes of reads for one accepted frame,
and refusals for short reads, foreign callers, receiver swaps, address
overflow and changes across the samples.

A caller still supplies the authoritative register snapshots and
serializes native lifecycle events. Two equal samples cannot detect a
transition that changes and restores the same values between reads.
This adapter adds no event subscription or native calls.

## Registered day copy

The owner update at 0xa2f4a8 calls the time producer with the owner
+0x11a0 receiver. At the registered store at 0x22a9bf2, RBX holds the
ClientField, RDI holds the destination and YMM0 holds the record. The
copy adapter checks the destination against the producer's RBP -0x40.

The getter's RSP is producer RBP -0xe0. It holds the saved producer at
+0x60, return to 0xb4091d at +0x68 and sampled field index at +0x70.
Producer RBP +8 returns to 0xa2f4ad, +0x20 holds the saved owner and
+0xf8 returns to the owner-update caller at 0xbdffef. These stack
locations, the selected route and the registered branch must agree.

The adapter checks that the entry is registered at +0x6a, that its
32 bytes at +0x48 match the copied YMM0, and that the record decodes.
The resulting clock record owns its bytes so queued frames can outlive
the native buffer. The source of ordered register snapshots and safe
read lifetimes must still be established before enabling observation.

## Ordered session input

A stream binds the planning session to the provider's qualified frame
thread. The provider assigns consecutive ordinals before handing off
events. Duplicate or older deliveries cannot change the current field.
A forward gap or explicit loss retires the selection and its prepared
work. Recovery requires a fresh select and the ordinary terminal store
with matching snapshots of the selected route immediately before and
after that store. Clear and alternate completion retire the field.

The stream copies the sparse field route at the owner-update call
0xbdffea and again at its return 0xbdffef. Both boundaries must use the
same stack and the same current selection. At the clock store, the
producer's RBP is the owner-update caller's pre-call RSP minus 0x100.
That relation ties the registered clock to the open update. A missing
or invalid clock leaves the frame without a day. Two qualified clock
stores in one update retire the ambiguous selection. The finished frame
carries its closing ordinal and owned field and clock copies.

The provider must still establish the frame thread, copy the real
transition-store registers and detect any relevant write on another
thread. Foreign thread calls cannot mutate the session directly. If a
relevant event is lost or occurs outside the bound stream, the provider
must report a gap on the frame thread before admitting further work.
The offline replay supplies these observations. The ASI has no live
subscription or publication path for this stream.

## Native transition store copies

The capture adapter takes the current frame's transition call at
0xbdffbd, including the pre-call RSP. The transition prologue saves
the frame context R13 and moves the controller into R13. At the
ordinary store, RSP is the outer pre-call RSP minus 0x1f0, the
return is at RSP +0x1e8 and the saved context is at RSP +0x1c0.

Selection and clear have two additional frames. Their store RSPs
are the outer pre-call RSP minus 0xbd0 and 0x320 respectively.
Selection keeps the field in R14 and the new index in DI, loaded
from RBP +0x820. Clear keeps the field in RBP and the old index in
AX. Before clearing +0x2ba it writes that old index to +0x2b8.
Both paths verify all three returns, the saved controller in each
nested frame and the saved frame context. The clear entry jumps
to 0x98307c0 without creating another frame.

The pre-store sample records the route and the expected single
change. A sample at the next instruction must match that result
with the same RSP. For ordinary completion the phase must move
from 0x17 to 0x18. Changes to unrelated route, phase or index
fields refuse the observation. A provider can submit the accepted
before and after copies to the ordered stream.

Alternate finalization at 0x859754 uses RDI for its controller.
The known caller returns to 0x965263e, read at RSP +0x58. This
path can invalidate work only. It does not have the verified
ordinary frame parent. The code does not infer its running thread.
A provider must report potentially relevant unscoped writes as a
gap on the frame thread before admitting more work.

## Paired transition and update stream

The stream opens the transition at 0xbdffbd, takes qualified pre-store
and continuation samples inside that call, and matches the return at
0xbdffc2 on the same outer stack. It uses the store adapter directly.
A missing continuation or changed route discards the selection and any
pending work. Clear retires the field while letting the transition close.
A known alternate write on the selected controller retires the field.
Unscoped or intervening alternate writes invalidate the open frame.

The owner-update call at 0xbdffea must follow the returned transition
with the same frame context, outer stack, route, phase and index state.
The next transition cannot start while either half is still pending.
A transition that fails admission cannot qualify the clock. After an
ordinary completion, the owned registered day can reach the planner
through the matching owner update and return.

The CPU replay drives both calls, the exact store contexts and the
registered clock through the same stream. An attached provider still
must qualify the loaded code, establish the frame thread and report
relevant writes it cannot capture in order. Neither the passive ASI
nor the private startup trial attaches this stream.

## Loaded field image check

The passive Windows bootstrap can check the field observer's loaded
instruction profile separately from the climate capture profile. It
first checks the fixed image base and the shared PE header, then hashes
25 mapped windows totaling 1022 bytes. The windows cover the frame calls
and returns, transition dispatch, store and continuation instructions,
caller stack witnesses, and the registered clock route.

The Windows reader admits only committed, accessible pages owned by the
process main image. Unreadable or changed windows refuse the field
profile. A climate match and a field refusal are reported separately.
The offline fixture verifies every field window and checks that the
clear-store file offset is refused in place of its mapped address.

A loaded match describes the code read at that point. Event delivery,
frame-thread coverage and later publication still need separate
validation. The ASI remains detached. The privately staged startup
trial uses the earlier passive build and does not include this check.

## Copied context delivery

The capture adapter takes immutable copies of the instruction pointer,
the required general registers, and YMM0 when available. It recognizes
only the twelve mapped instruction addresses for the paired calls,
transition stores and continuations, alternate completion, and the
registered clock. A clock without AVX state provides no day. A fixed
season can still use the field after ordinary completion.

Only the nominated frame thread can read native ranges or advance the
stream. A foreign lifecycle write latches capture loss. The next owner
boundary retires the field and pending work and disables that capture
lifetime. The adapter checks loss again after copying the owner return
and before handing the result to planning. The caller must check this
gate before consuming a previously returned frame. This conservative
rule holds when ordering with a foreign write cannot be established.

The copied context does not change registers, flags, the stack or the
game image. The callback transport still must deliver actual thread IDs
and preserved machine contexts at the verified sites, report gaps, and
stop all callbacks before the adapter is destroyed. The fixture does
not qualify a native callback backend or publication.

## Windows context and relay windows

The Windows producer accepts a copied x64 CONTEXT with control and
integer state. The provider supplies a bounded AVX feature region and
mask from the same capture. With floating-point and extended state
available, the producer joins XMM0 to the first 16 bytes of that AVX
region. Otherwise the copied context has no YMM0. The CPU fixture
feeds these Windows copies into the field stream and checks that the
input registers and flags are unchanged.

A near branch at each observation site is an offline transport
candidate. The twelve spans cover 85 bytes of complete instructions
without overlap. No direct branch or call into a span's interior was
seen in the disassembled containing function. That scan does not
establish the absence of indirect or external entry points.

The two call sites require a call relay followed by a tail jump to
the original callee. The relay must report pre-call RSP even though
the original return address is already on the stack. The return
observer at 0xbdffef must relocate its RIP-relative byte comparison
against RVA 0x7111428. Other copied instruction spans contain no
PC-relative operand. The registered store span includes its following
register move to cover a five-byte branch.

The producer only copies state it is given. The relay still needs
proof of branch reach, original-instruction replay, machine-state
restoration, stack and unwind behavior, and callback lifetime in a
synthetic host. No native relay has been installed.

## Offline relay byte plan

The planner takes the twelve gateway placements in the audited order.
It verifies the fixed base and all 85 source bytes, rejects overlapping
gateway allocations or allocations that intersect the native image,
and checks reach and capacity for each branch and replay. The result
contains the original bytes, site redirection, and replay tail. It
never installs them.

All redirects use a near call and record the eight-byte adjustment
from relay-entry RSP to the original site RSP. For the two original
call sites, the relay tail jumps to the native callee and retains
the native return address. Other sites replay their original spans
with the temporary call return on the stack and then return through
the site padding. None of the ten displaced inline spans use RSP.
The owner-return comparison relocates its operand to the same byte.

The CPU fixture decodes the emitted relative instructions and checks
their destinations, stack adjustment, original bytes and padding. It
mutates each source byte independently and covers short reads, overlap,
arithmetic overflow and reach failures. It checks the generated plan
as data.

## Standalone Windows gateway execution

The independently authored MASM fixture uses a real call return for
both synthetic entries. The native call shape tail-jumps to its
synthetic callee. The inline shape returns through three padding
bytes after replay. A deliberately clobbering observer copies the
original RIP and RSP through the Windows context producer. After
replay the fixture verifies general registers, RFLAGS, MXCSR and both
lanes of all sixteen YMM registers.

The gateway saves flags before allocating its main frame. The flags
slot has a separate unwind range after that frame is released. The
replay has its own zero-allocation range. Windows virtual unwind
returns to the original call site from six sampled positions for
each shape, covering entry, the flags push, the frame body and
release, flags restoration and replay. A live stack walk in the
standalone callback also includes the original return address.

The test uses static MASM metadata and synthetic instructions. Native
relay placement, dynamic unwind registration, installation and
callback lifetime still need qualification. The AVX fixture does
not establish preservation of other extended state.

## Callback lifetime

One callback object owns its session and ingress. Closing latches
capture loss and permanently stops new admissions. An admitted
callback keeps the object in use until it returns. A frame carries
its callback lifetime, so a queued frame from an old object cannot
plan in a replacement session even if the native route and selection
match.

The detached replay closes while the owner thread is copying the
update return. It verifies that the active callback delays reclamation,
the result is discarded, and a late callback performs no native read.

Callback drain and native relay drain are separate. The owner keeps
the object and executable relay storage until admission has closed,
admitted callbacks have finished, and the transport has established
that no thread can enter or still execute an old relay. The standalone
test supplies that last condition as a fixture. The gate does not
establish it for the game. Native publication still needs its own
fresh lifetime check.

## Generated gateway image

The Windows generator copies the independent assembler template,
fills the site, callback and callback context slots, and appends the
caller-supplied replay. It checks the frame prologue, frame release,
flags restore and all three empty address slots before emitting an image.
The image contains unwind records for the frame body, the carried
flags slot and the zero-allocation replay.

The standalone fixture writes only its own allocation, changes that
allocation to executable read-only, and registers the three function
ranges. Synthetic call-tail and balanced-inline replay preserve the
tested registers and flags. All six unwind probes per generated shape
reach the original return. A real stack snapshot walked with Windows
function lookup and virtual unwind also reaches that return. The
fast backtrace helper omitted the generated return in both tests.
The fixture removes its function table and verifies lookup no longer
finds it before releasing the allocation.

This qualifies the generated image in the standalone process. Native
site placement, verified patch transactions, broader extended state,
and draining all relay execution before unregistration remain separate.

## Detached Windows relay registration

The Windows planner derives the replay offset from the generated template.
It validates the complete twelve-site plan against the audited instruction
fixture, including capacity for unwind data, before the backend can register
any gateways.

The standalone Windows backend copies and seals its own gateway pages and
registers three unwind ranges per page. Lookup finds each range. The registry
becomes unwind-ready once all twelve registrations succeed. A failed add
rolls back earlier registrations in reverse order. A failed removal retains
the remaining prefix for a later retry.

Retirement first closes callback admission. The fixture keeps all registrations
while an admitted callback is active, and again while relay-path drain is
unproven. After both conditions clear, it removes the registrations and checks
that Windows lookup can no longer find them.

The composed images are data in this test. The earlier synthetic gateways
cover execution of both replay shapes. The test backend does not redirect
sites or execute the audited game instructions. An in-game adapter still
needs a verified redirect transaction and proof that old relay paths have
drained.

## Bound Windows gateway observation

The generated frame passes its copied snapshot in RCX and the stable binding
address in RDX. The binding copies the original site, stack, required integer
registers and YMM0, and obtains the calling thread ID from Windows. It sends
that packet to the existing callback lifetime gate and delivers qualified
frames synchronously to the caller's sink. A sink that retains a frame must
plan through the same observer and revalidate before any publication.

Registration ties the byte plan to both the binding address and the
observer lifetime. The detached fixture refuses a different binding and
also refuses a replacement observer constructed at the same binding
address. The bound executable fixture sees the owner perform the exact
bounded synthetic read. A foreign call and a call after closure perform no
read. This fixture deliberately stops at that read. The field stream's
separate tests cover complete field and clock frames.

Synthetic call and inline replay preserve the tested machine state and
unwind to their original returns. All gateway registration and execution
in this round used standalone processes. Redirect installation, actual
game-site execution, broader machine-state qualification and native
publication remain gated.

## Detached redirect transaction

The byte transaction acquires exclusion before it reads all twelve source
spans. Every original must match before the first write. Installation writes
each redirect in order and checks the complete span. The backend releases
exclusion only after it has synchronized the final bytes.

A failed or uncertain write marks its span for restoration. The transaction
verifies originals in reverse order before it releases exclusion. If a read,
write or barrier completion fails, it retains its remaining work and the
barrier for a retry. A span with bytes outside the two known values is held
without another write.

Restoration after a completed installation reacquires exclusion and checks all
redirects before it writes. A change made outside the barrier is refused even
if it resembles a partial write. A failed barrier exit does not give that
transaction ownership of the changed span.

The standalone fixture exercised the transaction on owned byte arrays. It
did not patch an executable site. Pairing the transaction with the exact
gateway registrations and qualifying a native execution barrier remain
separate. Restored site bytes alone do not establish that old relay paths
have drained.

## Combined detached relay lifetime

A session uses one immutable plan for both Windows unwind registration and
site redirection. A registration claims its observer lifetime once. A
rejected second owner leaves the active observer open. All twelve unwind
registrations must succeed before any site write.

Retirement closes callback admission, restores and synchronizes the site
bytes, obtains separate proof that old relay paths are drained, and then
removes unwind registrations. It retains the backing objects while any of
these steps is incomplete. A failed installation never released execution
with partial redirects, so after byte rollback its unused registrations
can retire without an old execution path to drain.

The standalone Windows fixture registered real unwind tables for the
generated gateway pages. The site bytes and execution barrier were
simulated in owned arrays. It checked the order and retried failed site
restoration, an unconfirmed drain, failed unwind removal, partial
registration and partial installation. Native site execution, exclusion
and relay-path proof remain separate.

## Pinned native stack and branch audit

The audit read the exact pinned executable on disk. Each of the twelve
spans is covered by one PE exception-table entry. Six enclosing functions
have version-one unwind records with no chaining or declared frame register.
The native prologues agree with the records for stack allocation, pushed
registers and register saves.

| Observation group | Function RVA | Stack bytes below entry |
| --- | --- | ---: |
| Transition and owner update calls and returns | 0xbdfbd0 | 280 |
| Selection store and next instruction | 0xaaace0 | 2312 |
| Clear store and next instruction | 0x98307c0 | 136 |
| Ordinary completion store and next instruction | 0x855c50 | 488 |
| Alternate completion store | 0x859730 | 88 |
| Registered clock store | 0x22a9bb0 | 104 |

The walk starts at each normal Windows x64 function entry, follows both
arms of direct conditional branches and models ordinary call returns. The
ordinary completion function has a bounded indirect switch. The audit
followed all 23 table entries after checking the index guard and instruction
boundaries. Every reachable visit to each observation site had RSP aligned
to 16 bytes. All displaced spans cover complete instructions. No branch
or call in these walks enters the interior of a span.

The call redirect adds an eight-byte return slot. The gateway's flags slot
and frame restore 16-byte alignment before the observer call. The generated
frame supplies Windows home space and recovers the original site RSP. The
clock span consumes both lanes of YMM0. The replay also depends on native
integer inputs, flags and the original RIP-relative comparison target.
The reachable bodies use XMM and YMM registers. This scope excludes
transitive callees and process-wide extended state.

Five functions declare unwind handlers. Exception entry and scope
behavior through relocated instructions still need qualification. The PE
mitigation declarations describe the file on disk. The loaded process's
mitigations, OS-enabled vector state, instruction visibility and thread
exclusion require separate evidence before a native redirect is eligible.

## Cooperative exclusion and standalone exception delivery

The counted gate admits an outer execution path before it can reach any
planned site. The path retains its permit through the gateway, original
instructions and native return. A publisher receives exclusive access only
when the count is zero. The site backend retains that permit through failed
instruction synchronization. Successful restoration under exclusive access
establishes that no old cooperative path survives. Later entries through
restored source bytes do not extend that old lifetime.

The standalone fixture exercised nested path permits across threads,
C++ exception cleanup and a failed synchronization. The Windows
gateway fixture reached its enclosing SEH handler both from a deliberately
raised observer exception and from an illegal instruction in synthetic
replay. This establishes those standalone stack paths. The game's native
handlers and a cooperative admission point for its callers remain open.

The standalone process reported enabled XState mask 0x8e7, dynamic code
permitted, CFG enabled and user shadow stack disabled. The fixture
confirmed a wider-vector preservation gap. With AVX-512 enabled it seeded
all 512 bits of ZMM0 before the existing gateway. The low 256 bits survived
and the high 256 bits were cleared. The existing AVX gateway is ineligible
for live attachment on an unqualified extended-state profile. A replacement
must preserve the required OS-enabled state and pass the wide-vector replay
before native publication is considered.

## Bounded extended-state preservation

The generated gateway now saves and restores the selected standard XSAVE
area in a fixed stack frame. Its existing copied snapshot still supplies
YMM0 to the field observer. The state area is 64-byte aligned, and the frame
plus the return and flags slots fits below one page. The assembler template
and Windows unwind records agree on the frame size.

The generator checks CPUID, the Windows enabled feature mask and XCR0.
It admits the basic AVX user-state profile and the complete AVX-512
profile. For either profile it checks the requested component sizes and
offsets within the bounded area. Unknown user-state bits, partial vector
profiles and oversized areas are refused. The same qualified mask is
written into the exact save and restore instructions.

The standalone AVX-512 fixture preserved ZMM0, ZMM31, K1 and x87 data
through an observer that clobbered them. It also confirmed that the
observer sees the direction flag clear and replay gets the incoming
flag back. The regular fixture continued to preserve the tested
general registers, YMM registers and MXCSR. Both standalone Windows
exceptions reached their enclosing handler through the new frame.
The exception test qualifies stack traversal. Full extended-state
restore is exercised on the normal return path.

The basic AVX-only profile passed compile-time qualification cases.
Executable replay ran on the local AVX-512 profile. Actual game admission,
loaded process mitigations and native exception scopes still need
qualification before publication.

## Pinned loader and startup ordering

The verified 9.7.4 loader has several deferred API wrappers. The
GetStartupInfoW wrapper forwards the invoking return address and its API
name to a shared dispatcher before calling the original import. The
dispatcher uses a one-time atomic claim to run the plugin loader. The
plugin path resolves the optional InitializeASI export and calls it.
This establishes a deferred initializer route and the scope of its
one-time guard.

The pinned game declares twelve TLS callbacks. The ordinary executable
entry RVA and several callbacks are outside the normal field functions
audited above. The installed DMM Runtime ASI has a process-attach path
that conditionally calls CreateThread. The exact winning loader wrapper,
thread order and ability of other callers to reach the field sites were
outside the static audit.

InitializeASI therefore supplies a place for bounded read-only startup
checks. It supplies no owned interval that excludes all native site
entries. The existing independent ASI keeps native observation detached.
A future native adapter needs three distinct proofs before publication.

- Match the loaded image profile and recheck the exact source spans under
  the same execution barrier that will protect the writes.
- Qualify the loaded process's dynamic-code and control-flow policies and
  its enabled state layout for the selected gateway.
- Hold a verified no-entry interval through synchronization. Keep the old
  gateways and unwind metadata until the real relay paths have drained.

The user-run control boot confirmed that the detached startup entry
works with the pinned loader and DMM control texture. Attachment
window evidence remains separate.

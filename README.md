# Pywel Climate

Independent Crimson Desert climate replacement, currently an offline prototype.
It reads the local base-game archive and produces a climate candidate for a
selected rectangle. Source and generated game data are kept separate.

## Try the offline tool

Use Python 3.10 or newer with `lz4` (verified with 4.4.5). Choose a new output
on a filesystem that supports hard links. The input archive is opened read-only.

```powershell
python -B pywel_climate.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' .\winter.dds --rect 96 208 160 264 --cooling 22
python -B -m unittest discover -v
```

Rectangle coordinates are zero-based DDS texels, with right and bottom
exclusive. The example is a fixture rectangle. Cooling subtracts from the
native high-temperature signal, preserving authored variation down to the
lower bound. The texture header, other channels and texels outside the
rectangle are preserved. Use cooling 0 for an exact decoded control.

The first supported asset identity comes from game version 2.04.08, Steam
build 26480954. The archive index, stored entry and decoded texture must
match the recorded SHA-256 values before editing. Requalify the asset
identity after a game update. The target DDS header describes byte 0 as red.
Earlier sampler research called that byte B. Offline verification proves
the byte transformation. Weather, ground snow, ice and in-game response
still need integration and player testing.

## Provenance

The replacement source was written in this repository. Khione95's Seasons of
Pywel research documented the original connection between the native climate
map and snow. The predecessor's extractor served as a byte comparison during
verification. It is outside this repository and is unnecessary to run this
tool. The texture is generated from the local game and is excluded from Git.
The installed compatibility build and personal assets have their own verified
recovery set.

- [Earlier Crimson Desert climate research](https://github.com/Khione95/Seasons-of-Pywel)
- [DDS header reference](https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dds-header)
- [Python LZ4 dependency](https://github.com/python-lz4/python-lz4)

The [native CPU climate layout](docs/native-climate.md) has a verified C++20
decoder. Next, qualify the separate graphics route before wiring the CPU
and rendered changes into a runtime.

## Calendar

The independent [calendar model](docs/calendar.md) handles day-driven and
fixed seasons, including changeovers. The offline profile checker reads its
own settings file and shows the selected season and temperature shift. The
current game clock and runtime integration remain open.

## Local startup probes

A single local texture package can test whether the existing mod manager
serves the climate asset to both native startup readers. This comparison
belongs in the player handoff for the integrated candidate. The package
contains the base group-qualified path `0002/texture/climate_texture_1.dds`.
A same-basename terrain asset in group 0015 is a separate target.

Generate outside the game and the mod manager's watched folders.

```powershell
python -B pywel_climate.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' '.\Pywel Climate Winter - startup probe.zip' --dmm-probe --rect 96 208 160 264 --cooling 22
```

For the control use cooling 0 and a separate ZIP filename. The control
contains the exact decoded native bytes. Both ZIPs preserve the one-level
RGBA texture shape and the native reserved field at byte 124. The ZIPs are
local test products generated from the installed game.

Before launching, inspect the manager's staged resource manifest and
served bytes for the exact virtual path, dimensions, layout, and content.
DMM 4.7.4 contains code paths for DDS repacking and mip processing. A
verified ZIP alone cannot establish what its mounted runtime will serve.
The sample rectangle is an offline fixture and needs a verified in-world
test location. A successful control/winter startup would qualify the
startup path. Resident live switching remains separate.

### Matched calendar comparison

Use the same compiled calendar checker to prepare a local comparison with
the exact native control and one seasonal DDS for the chosen rectangle.
Supply the confirmed day for a calendar profile. A fixed-season profile
resolves without a day.

```powershell
python -B pywel_climate.py 'H:/SteamLibrary/steamapps/common/Crimson Desert' './Nas River comparison.zip' --startup-comparison --world-xz -10141 -4437 --calendar-profile './profile' --calendar-tool './pywel-calendar.exe' --game-day 61
```

Extract `control.zip` and `seasonal.zip` from the comparison. Each is a
separate single-DDS DMM import. Keep the outer bundle for verification.
When the selected phase is mounted, pass that bundle and its phase to the
read-only check.

```powershell
python -B check_dmm_probe.py 'H:/SteamLibrary/steamapps/common/Crimson Desert' './Nas River comparison.zip' --comparison-phase seasonal
```

The check recomputes the candidate against the admitted native texture
and requires both nested packages to match the recorded rectangle, shift,
and hashes. It then compares the served bytes for the chosen phase.
The recorded day is the input supplied to the offline checker. Gameplay
and startup delivery to both native readers still need user validation.

- [Definitive Mod Manager changelog](https://www.nexusmods.com/crimsondesert/mods/633?tab=logs)

### Read-only check after mounting

Once the selected probe has been mounted and DMM is idle, with the game
closed, run:

```powershell
python -B check_dmm_probe.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' '.\Pywel Climate Winter - startup probe.zip'
```

DmmRuntime 1.1.0 reads `bin64/dmm/manifest.tsv`. Its v1 records identify the
game by the hex contents of `meta/0.paver` and the executable size, then map
each virtual asset to an absolute staged path. The verifier pins the game and
runtime hashes, requires a unique `texture/climate_texture_1.dds` record,
and compares the staged DDS with the ZIP payload. If DMM serves the
imported folder directly, pass that exact folder with `--source-root`.

If DMM repacks the DDS as inner LZ4 with matching decoded pixels, the verifier
reports that case separately. The game has conditional compression handling
for both readers. The preflight still requires exact raw bytes until the
mounted runtime delivery is qualified. The manifest check establishes staged
file identity. Runtime selection and rendering are separate observations.

### Nas River test site

The recorded riverbank mark at world X/Z `(-10141, -4437)` projects to DDS
texel `(129, 311)` using the current native sampler and its default 80-unit
scale. The generated trial cools the 9 × 9 area around that texel by 40
degrees, leaving the native header and the other three channels intact.
The encoded daily high in the patch is about -17 to -14 °C. This crosses
the native default snow-cover start (-5 °C) while staying above its
deep-snow threshold (-20 °C). Visible cover and in-game temperature remain
player observations.

```powershell
python -B pywel_climate.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' '.\Pywel Climate Nas River Winter.zip' --dmm-probe --world-xz -10141 -4437 --cooling 40
```

Use the control and winter packages one at a time with the legacy Seasons
ASI disabled for the trial. Verify the exact staged DDS after each mount,
before launching. For gameplay comparison use the same save and bank, and
compare the scene at the same in-game time. Record ambient cold or any
available temperature reading separately from the ground appearance.

## Field Almanac menu prototype

Open [Field Almanac](menu/field-almanac.html) locally to try the independent
calendar menu. The illustrated plate follows the draft season and the export
uses the same profile format as the calendar checker. The editor runs from
the local file and exports a draft for review. In-game drawing, input and
settings application still need a verified adapter.

## Built-in Field Almanac

The planned in-game menu runs from the Pywel ASI. It uses the independent
Almanac artwork, controls and profile format, with drawing and input owned
by the game adapter. The shared view is in `menu/field_almanac_view.hpp`.
The native frame and input adapter still needs implementation and gameplay
validation. The ReShade add-on is an optional visual preview.

For the pinned game build, the direct DXGI route creates an HWND swap
chain at RVA 0x40f62fc. The game stores an IDXGISwapChain4 at wrapper
+0xa8, calls Present on it at 0x40f6b0b and releases it after buffer
teardown. The creation call receives the HWND from wrapper +0x08 and
the presentation argument from the queue owner at wrapper +0x38.
The offline frame matcher binds that window to the captured direct queue
and chain from the same D3D12 device. It checks the Present receiver and
retires the binding at teardown, even if the queue has since changed.
The teardown ResizeBuffers call is separate from the same-chain
replacement in the wrapper's mode-one branch at RVA 0x40f5ad0.
That branch releases the original buffers, calls ResizeBuffers at
0x40f5bb0 and reacquires buffers on the retained chain. The wrapper
returns its own success flag, so the replay requires the actual DXGI
HRESULT at 0x40f5bb3, the matching wrapper return and a new generation.
It refuses to resume if the old resources were still live at the call.
The copied request matcher also identifies the preceding mode-one dispatch
at 0x3bd52f2: manager +0x578 selects the creation-bound graphics owner,
whose +0x338 array selects the same first swap-chain wrapper. It rejects
initialization mode, replaced owners and stale generations. This proves
receiver identity only. The earlier drain helper waits on CPU tasks and
a pending counter, then dispatches graphics-owner table 0x6122fa8 slot
+0x108 to 0x4100760. That method waits on engine progress from global
0x71a13d0 and can return true after a failed event wait. It does not
establish that our separate GPU fence retired or exclude future draws.
No callback has been attached at this dispatch.
The base wrapper dispatch at 0x3bac830 calls Present and increments its
CPU frame counter. The direct Present tail signals through the typed
queue and updates the back-buffer index. Those observations identify
the candidate callback, while the exclusive maintenance interval and
native input ownership still need evidence. The separate Almanac
image verifier checks the pinned wrapper, queue, creation, Present and
resize byte windows before any future attachment.

The Windows message source uses SetWindowSubclass on the supplied HWND's
owning thread, after checking its process and thread identity. It retains
the sink until callback removal is confirmed, and routes retirement back
to the window thread. Its native backend pins callback code until process
exit. Failed posting or removal keeps retirement pending. The CPU replay
uses an API double, with no real window registered. Connecting this
source to the admitted swap-chain HWND is still pending. Its typed sink
now routes keyboard navigation into the synchronized input owner. F8
toggles on release. After focus changes, keyboard capture arms only
after the source observes every keyboard key up on the window thread.
Controller focus uses the last copied pad snapshot. The source-to-ImGui
CPU replay checks this path, including retirement through a captured
release. Character messages keep their existing route while their
origin remains unqualified.

The pinned executable has a Windows callback that forwards HWND,
message, WPARAM and LPARAM to a shared handler. Its dispatch tables
separate focus, key down, key up and character messages. This route
still needs to be tied to the swap-chain HWND and the menu's serialized
owner before it can carry live input.

The offline resource lifecycle prepares the overlay outside Present,
skips busy back buffers and tracks submissions on its own completion
fence. Retirement stops new draws immediately. It keeps references
until completion or confirmed device loss, including when a submitted
frame needs a recovery fence. This is tested with a CPU backend. The
game adapter still needs a qualified retirement interval.

The Windows backend prepares private render-target views, per-buffer
allocators, a command list and a fence from the bound game device. It
records the transition into render-target state and back to present,
then submits on the same direct queue. The CPU COM fixture exercises
this path without creating a graphics device. A private ImGui context
runs the original Almanac view and passes its geometry and font texture
requests to a synchronous renderer. It uses the upstream Dear ImGui
core at commit 3912b3d9a9c1b3f17431aebafd86d2f40ee6e59c. Include
its MIT license with any distribution containing that core.

The CPU draw sink verifies the frame output without a graphics device.
Texture requests are handed to a nonblocking observer. Draws that reference
pending textures skip submission and retry on a later frame. The draw sink
receives only ready texture references and cannot see the original request
list. The Windows font uploader owns one RGBA8 atlas, a shader-visible
descriptor and a private upload fence on the qualified direct queue.
Maintenance stages and submits the copy outside Present. Draw code can
borrow the descriptor only after the fence completes, and the owner
keeps it until every draw using it retires. The mock COM fixture checks
the copy and retention rules. The atlas bridge copies ImGui's pending
RGBA8 pixels, verifies they still match after completion, and retires
superseded descriptors behind a second marker on the direct queue.
The owner must run bridge maintenance between frame submissions.

The geometry sink prepares a pipeline and mapped vertex and index storage
per back buffer. It resolves atlas descriptors, clips draw commands and
records them only against the supplied command list. The frame owner
must confirm the matching allocator fence before writing into a buffer.
The HLSL in menu/almanac_geometry.hlsl is compiled offline as root
signature 1.0, vertex shader 5.0 and pixel shader 5.0. The CPU fixture
checks the recording ABI. NativeAlmanac composes the frame, atlas and
geometry behind one serialized owner. It retains the direct queue
through atlas retirement and waits for frame completion before
releasing geometry. The same-chain resize replay retires the buffers
and geometry while keeping the menu draft and atlas on that queue. The combined CPU replay drives the original
Almanac view through this owner. The input router delivers normalized
keyboard and controller events only while the menu is open in the
focused game window. It keeps repeats and releases with the owner of
the press. On focus gain or controller connection it reconciles a
complete held-key snapshot from the event source. The Windows keyboard
decoder keeps scan and extended-key identity in copied key messages so
the keyboard adapter can pair a release with its original press.
Physical aliases keep a normalized key held until the last alias is
released. The focus snapshot preserves retained presses and treats a
replacement physical key as gameplay input. System messages take their
existing route. Numeric text must carry its
originating menu-owned key. The pinned controller matcher qualifies the
native XInput poll against one selected producer lifetime and user index.
Its synchronized route returns a copied packet with only menu-owned
button bits removed. Packet number, triggers and sticks are preserved.
Binding that producer to the player's current controller still needs
native observation. The Windows gamepad adapter uses
a copied button mask from the selected controller. It masks only
Almanac-owned presses, preserves unhandled controls, and reseeds held
buttons when the selected controller changes. The CPU replay checks
that a captured press activates an ImGui control exactly once. The
composed Almanac owns both copied-input adapters for its window. A
private mutex protects input state and its transfer into ImGui. Drawing,
native calls and profile access happen after that lock is released.
The composed renderer has its own mutex. A busy Present callback skips
the overlay instead of waiting on maintenance. A resize callback waits until
an in-flight overlay draw has finished submitting and signaling, then
stops later drawing and maintenance. The CPU concurrency replay verifies
this ordering, while separately refusing buffer release until the
overlay's own fence completes. The source must still arrange that
completion and release before forwarding the actual ResizeBuffers call.
The engine's wait return cannot replace that requirement.
The bounded resize wait now uses the overlay's private fence and a retained
Windows event, with a maximum of one second per call. A timeout or API
failure keeps resources alive. Retries reuse the pending registration.
An event wake is followed by a fresh completion query; a wake alone never
releases a buffer. An unfenced submission first needs a successful recovery
marker on the same queue. The composed owner releases geometry after the
frame resources retire. Wiring the native source to hold and retry the
actual resize call remains pending; this path is not installed.
The owned resize source now connects that wait to an original wrapper call
and its nested DXGI bridge. It holds the wrapper until retirement completes,
then forwards each actual DXGI call with its original arguments and result.
Only one same-thread matching call can qualify the refreshed generation.
Nested admission, another call site and duplicate calls cannot resume the
renderer. A true wrapper return cannot promote a failed DXGI HRESULT. The
host still has to qualify and install the ABI bridges and protect teardown
through the source lifetime; this coordinator is tested with CPU doubles.
A fence that never completes keeps the owned native call held. Pending
reporting does not cancel it, release its resources or invent success.
Typed Windows bridges now forward the wrapper receiver/mode and every SDK
ResizeBuffers argument, including the exact HRESULT. Teardown shares source
serialization and waits for frame and atlas retirement before calling its
original. Admission covers pending waits, refresh and teardown, so callbacks
cannot deadlock by reentering the same source during those phases. CPU replay
covers both success and failed HRESULTs through these typed bridges. They
do not install hooks or prove the lifetime of an arbitrary native address.
The direct entry installer uses the licensed MinHook snapshot in
\`third_party/minhook\`. It verifies the mapped creation, Present, resize
and teardown routes before staging those four wrappers together. The
Present wrapper forwards its borrowed fence packet along with the wrapper
receiver. The teardown hook covers the destructor's direct call. The
installer pins its callback module and retains all originals before
publication. Partial publication leaves every redirected wrapper able
to call its original through process exit.

SDK hooks derive their targets from read-only COM vtables on borrowed
receivers. Each method admits one implementation from an executable
image range in the vtable's module. The installer pins that image and
retains the original before enabling its detour. The typed callbacks
can qualify a direct HWND creation and submit to its current back
buffer before Present. Startup still needs to supply the protected
receivers, return-site checks, retirement and input delivery. Linked
distribution includes \`third_party/minhook/LICENSE.txt\`.
Controller changes preserve held keyboard modifiers. Native input capture, the ordinary resize interval, and pixel output still
need verification.

## Optional ReShade Field Almanac preview

The independent in-game preview builds as a separate x64 ReShade add-on.
It shows the original illustrated Almanac and edits an in-memory draft.
Place the optional add-on beside the ASI to share its calendar profile.
Load saved profile reads `PywelClimate.calendar` from that folder and
replaces the draft only if the profile is valid. Copy profile puts
validated calendar text on the clipboard. Enter a day in Calendar preview
to see the draft's season, changeover, and seasonal temperature shift.
The preview day is separate from the saved profile. The Water draft
offers Auto, Off, Thin, Thick and Solid inland ice, plus authored water
height or a fixed offset in world units. The preview keeps a fixed
offset when you switch back to authored height. Reset draft clears
both sections. **Copy water profile** copies the draft for saving as
`PywelClimate.water` beside the add-on. **Load water profile** reads
that file back into the draft. It is separate from the calendar profile.
A water profile can contain the following settings.

```ini
[pywel-water-v1]
ice=thick
height=-1.25
```

Use `ice=auto` for climate-driven ice and `height=authored` for the
native level. Omitted keys use those defaults. Height offsets range
from -3 to 3 world units. Live water changes require a qualified game
callback and native publication.

Build `menu/field_almanac_reshade.cpp`, `runtime/calendar_profile.cpp`,
`runtime/calendar.cpp`, and `runtime/water_profile.cpp` as a DLL with the
pinned ReShade and Dear ImGui include paths. The SDK headers are build inputs. Include their license
notices with the optional preview binary. ReShade remains optional for
the independent core.

- [ReShade 6.8.0 SDK](https://github.com/crosire/reshade/tree/18deaa52de0c425a78b329e9cb3c497281cd00ec/include)
- [ReShade license](https://github.com/crosire/reshade/blob/18deaa52de0c425a78b329e9cb3c497281cd00ec/LICENSE.md)
- [Pinned Dear ImGui headers and license](https://github.com/ocornut/imgui/tree/3912b3d9a9c1b3f17431aebafd86d2f40ee6e59c)

## Windows ASI bootstrap

The independent x64 ASI uses the deferred `InitializeASI` entry point of
Ultimate ASI Loader. The installed 9.7.4 loader resolves and calls this
export. Use the loader's normal deferred setting for this candidate.

`DllMain` stores the module handle. At initialization the ASI checks the
executable filename and length, then hashes 6,576 on-disk bytes from the pinned PE,
climate loader, texture and field windows for game build 2.04.08. The field
windows include the ordinary and alternate completion stores. On a matching
base profile, the bootstrap separately checks 5,113 bytes across 93
D3D12 climate capture windows, including queue and fence startup and
retirement. The calendar remains available if those windows differ. If both disk profiles match, the ASI logs a separate result
from the copied PE header and mapped climate windows in its own main image.
The pinned profile requires the executable at its preferred base.

On a matching host, the bootstrap reads the optional local
`PywelClimate.calendar` profile using the same parser as the offline checker.
A missing profile selects the default calendar. Calendar mode waits for a
confirmed field day. A fixed profile records the requested season. An
unreadable or malformed profile leaves the request unset. The same
startup pass independently reads `PywelClimate.water`. A missing water
file selects Auto at authored height. An unreadable or malformed file
leaves the water preference unset. The bounded
`PywelClimate.bootstrap.log` beside the plugin records UTC time, process ID,
and the startup result. The detached-observer status distinguishes a
matching image profile from active game observation. On the qualified host the
bootstrap also samples its current return stack. It reports a named deferred
wrapper when the exact loader return chain and mapped proxy windows match.
The fingerprint excludes the eight-byte PE ImageBase field that Windows can
rewrite on mapping. The other header, code, and name bytes are checked.
When available, it includes the triggering game's return RVA or classifies
the caller as another image. A refusal names its stage and records up to six
module-relative returns from the initiating thread. The log records raw dynamic-code, control-flow
guard and user shadow-stack flags, or the Windows error for an unavailable
query. These observations leave native attachment gated on a separately
verified execution interval.
The Windows replay uses these same startup results with the copied-field
session. The session retires pending work when the current owner route is
lost. ASI startup has no native event subscription or publisher.

From an existing x64 MSVC developer prompt, with the output directory outside
the game, set the source path and build:

```bat
set "PYWEL_SRC=X:\Codex\PywelIndependent\runtime"
set "PYWEL_CALENDAR=%PYWEL_SRC%\calendar.cpp"
set "PYWEL_PROFILE=%PYWEL_SRC%\calendar_profile.cpp"
set "PYWEL_WATER_PROFILE=%PYWEL_SRC%\water_profile.cpp"
cl /nologo /std:c++20 /permissive- /W4 /WX /EHsc /MT /O2 /guard:cf /LD /Fe:PywelClimate.asi "%PYWEL_SRC%\bootstrap_windows.cpp" "%PYWEL_SRC%\asi_entry.cpp" "%PYWEL_CALENDAR%" "%PYWEL_PROFILE%" "%PYWEL_WATER_PROFILE%" bcrypt.lib /link /guard:cf /DYNAMICBASE /NXCOMPAT
cl /nologo /std:c++20 /permissive- /W4 /WX /EHsc /MT /O2 /Fe:test-bootstrap.exe "%PYWEL_SRC%\bootstrap_windows.cpp" "%PYWEL_SRC%\test_bootstrap_windows.cpp" "%PYWEL_CALENDAR%" "%PYWEL_PROFILE%" "%PYWEL_WATER_PROFILE%" bcrypt.lib
```

The standalone fixture reads the game executable as a file. Its other inputs
are scratch paths named `CrimsonDesert.exe` in separate directories for
the short, same-size wrong-content, and missing-image cases. With calendar
fixtures and an image altered only in a D3D12 capture window, the test also
checks that capture is refused while calendar startup succeeds. The
fixture's `--water-profiles` mode checks water file admission and calendar
independence. The `--mapped` mode checks copied header and RVA windows using the
local PE-derived test data, without loading the game.

- [Ultimate ASI Loader entry point and loading configuration](https://github.com/ThirteenAG/Ultimate-ASI-Loader/blob/master/readme.md?plain=1)
- [Microsoft DLL entry point guidance](https://learn.microsoft.com/en-us/windows/win32/Dlls/dynamic-link-library-best-practices)

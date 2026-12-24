# Changelog

All notable changes to **Skyrim Androidborn** are recorded here. Each bullet
starts with the technical change and its positive impact in the form
`[Technical change — Positive impact]` (Portuguese:
`[Mudança técnica — Impacto positivo]`). The version shown by the app is the
`versionName`; the Android `versionCode` only grows so updates install over
older builds.

Skyrim Androidborn is a fork of
[ttom795/Skyrim_Android](https://github.com/ttom795/Skyrim_Android), developed
independently.

## 1.2.2 — 2026-12-24

The OpenGL ES 3 renderer now completes real game frames.

### Fixes
- [GLES rendering completes real game frames on multi-threaded devices — the Direct3D 9 stream, loaded textures and touch overlay appear together with automatic DXVK fallback kept] Shared EGL contexts, sampler texture lookup, render-target switching and per-context overlay state keep translated draws in sync while the active route stays opt-in.

## 1.2.1 — 2026-12-24

Rare game actions that reached a missing native routine no longer stop the game.

### Fixes
- [Six game routines missing from the native build are now compiled in — rare actions and scenes no longer close the game with a missing-code error] Every direct call is checked against the native function table so a missing routine is caught before release.
- [All uncovered ranges of the game code are audited and classified — future builds catch missing code before players hit it] The report separates real code from data tables, strings and padding.

## 1.2.0 — 2026-12-19

More controls on the touch overlay, steadier controller input, a clearer
launcher, safer plugin/mod loading and experimental performance options.

### New
- [Sneak and Toggle POV buttons on the touch overlay — play without a controller] L3 sits beside the left stick and R3 beside the camera, so crouching and changing view are one tap away.
- [Dragging from a touch button also turns the camera — look around without lifting your finger first] In Touch drag mode, sliding away from a held button moves the view while the button releases when the finger leaves it.
- [Android gamepads without a controller mapping use a standard fallback — more controllers work without setup] Sticks, triggers, D-pad and buttons are read through the standard Android layout when SDL does not recognise the pad.
- [Touch layout editor drags and saves every control — place buttons where your thumbs reach] The layout lives in port/save/touch_layout.cfg; Reset returns to the built-in layout.
- [Optional hotkey buttons 1-8 on the touch overlay — trigger favourite keys without a keyboard] Enable them in Input/Output and drag them in the layout editor.
- [Custom PNG icons in port/icons — replace any touch button picture] Drop A.png, B.png or another button-name PNG and restart; delete it to return to the drawn symbol.
- [Contextual touch visibility hides A when nothing is usable and RB without a shout — fewer dead buttons on screen] The HUD movie's ActivateButton and CompassShoutMeter state are polled each frame; off by default in Input/Output.
- [Checkerboard render path halves viewport height and rebuilds full lines at Present — fewer pixels shaded in the main scene] The bridge scales backbuffer viewports/scissors to half height and reconstructs the missing lines vertically at Present; off by default in Advanced.
- [Renderer choice in Advanced probes OpenGL ES 3 before startup and falls back to DXVK/Vulkan automatically — the game always starts even when GLES is unavailable] The GLES probe compiles a real shader, uploads a texture, draws into an FBO and checks the pixel before deciding, logs its GL version, and keeps DXVK as the working backend.
- [D3D9 to GLES 3 translation layer handles format mapping, textures, shader program, VBOs, state, FBO render targets, clear, draw and readback — the probe now exercises the real layer instead of raw GL calls]
- [D3D9 shader bytecode translator handles vs_2_0/3_0 and ps_2_0/3_0 ALU, DP3/DP4, MAD, RCP/RSQ, FRC/ABS, LRP/POW and TEXLD — shaders outside the subset signal fallback] The translated GLSL ES 3.00 is compiled and linked through the active GLES 3 render layer during the self-test.
- [GLES 3 render layer accepts vertex/index buffers, D3D9 vertex declarations and indexed draws — the self-test now draws through the same resource and declaration path the game uses]
- [Vertex declaration usage to GLES attribute slot mapping — positions, texture coordinates, colours, normals, tangents and blend data get stable slots]
- [D3D9 render/sampler state translation to GLES state — depth test/write/function, blend factors, cull, scissor, filter, wrap and address modes are tracked from the real bridge stream]
- [GLES 3 layer accepts vertex/index buffers, D3D9 vertex declarations and indexed draws — the self-test draws through the same resource and declaration path as the game]
- [D3D9 shader translator covers CMP, CND, DP2ADD, DSX/DSY, TEXKILL, TEXCOORD, MOVA and wider input/temp/sampler declaration sets — more engine shaders translate before fallback]
- [SKSE loader runs SKSEPlugin_Query before Load when a plugin exports it — plugins that reject loading are skipped cleanly]
- [GLES renderer shadow-audits the real D3D9 game stream before switching — textures, vertex declarations, shader bytecode and draws are checked against the translation tables while DXVK stays active]
- [Vertex declaration type and usage translation for the GLES backend — positions, normals, colors, texture coordinates and packed formats map to GLES attributes]
- [Checkerboard render path also scales partial Clear rectangles — no stale strips when the engine clears a sub-rect]
- [D3D9 to GLES format mapping for color, depth and compressed textures — the GLES translation layer has tested format rules]
- [SKSE interpreter adds loop/loope/loopne, jecxz, packed SSE integer add/sub/and/or and scalar SSE float conversion/arithmetic — more compiled plugin code runs before a skip]
- [Launcher writes only the settings that changed — hand edits to SkyrimPrefs.ini and Skyrim.ini stay] The new Reapply preset button writes the whole preset again when you want a clean start.
- [Input/Output tab collects touch, camera, colour and audio choices — one place for controls] Button labels, colour tint, camera sensitivity and OpenSL ES / AAudio output are one row each.
- [Advanced tab groups CPU cores and experimental speed-ups — tune the game without editing files] CPU cores, disable grass, particle quality, shorter distances, bilinear filtering, frame generation and the Direct3D lock are optional and off unless chosen.
- [FPS counter has Off, Frame rate and Full modes — see CPU, GPU and memory only when you want] Full mode uses DXVK's frame time, memory and GPU load readouts.
- [Frame generation presents 2x or 3x frames — crossfade and motion-compensated modes for slow scenes] Off by default; motion compensation reads the frames back and estimates 16x16 block motion on the CPU, so it is intended for small test resolutions.
- [Plugin load order skips plugins with missing masters and marks Special Edition files — a broken master no longer crashes at launch] Mods with brackets in their names load normally too.
- [Special Edition BSA archives are converted to Legendary Edition archives in port/bsa_converted — textures, strings, scripts, interface files and sounds load without replacing your mod] The conversion is best-effort and leaves the original archive untouched.
- [SKSE plugins are scanned and classified in the log — a damaged or 64-bit plugin is named without stopping the game] Enable SKSE plugins in Advanced to try 32-bit plugins through the built-in interpreter; a plugin with missing imports or unsupported code is skipped safely.
- [The SKSE interpreter covers SSE moves/xor, byte/string copies, division, bswap, pushad/popad, bt/bsf, cmpxchg, xadd, rdtsc and cpuid — more compiled plugins get past startup] The loader exposes plugin handle, release index, query, plugin-info and the remaining interface pointer callbacks.
- [Play checks the game language files first — a missing translation is named before the game closes] Use English appears in the dialog when the English files are installed.
- [Android performance hint follows the frame cap — a capped frame rate uses less power and runs cooler]

- [GLES 3 render layer now compiles and links real D3D9 vertex/pixel shader pairs, uploads per-stage float/int constants and binds up to 16 texture samplers — active draws use the game's shader programs instead of a placeholder quad] Alpha-test state is applied in the translated fragment shader and unsupported implementations still trigger the automatic DXVK fallback.
- [Shader translator emits complete GLSL ES 3.00 programs with main(), DCL semantic inputs/outputs, ps_2_0 implicit r0 output, DEF/DEFI/DEFB constants, partial write masks, saturation, relative constant addressing, IF/ELSE/ENDIF, REP/ENDREP, LOOP/ENDLOOP, BREAK/BREAKC, SETP and predicated instructions — more Skyrim shaders translate without falling back] New ALU/TEX coverage includes EXP/LOG, LIT/DST, SINCOS, matrix ops, TEXLDL and cube/volume sampler declarations.
- [GLES active route now mirrors viewport and scissor coordinates, blend equations/factors, stencil state, color write masks, D3D9 alpha test, additional texture formats (L8/A8/A8L8/L16/R16F/R32F/16-bit RGBA), compressed texture creation and pressure-aware texture uploads — fewer stream calls stop at unknown states] The presentation path skips the separate checkerboard pass when a full GLES frame is shown so the two render paths cannot corrupt each other.
- [SKSE interpreter adds 16/8-bit division, IMUL immediates, SHLD/SHRD, CBW/CWDE, SSE sqrt/min/max/rcp/rsqrt, CMPS/CMPPS, MOVMSKPS, PSHUFD/LW/HW, MOVQ, ANDNPS/PANDN, integer SSE compares and string CMPS/SCAS — more compiled plugin startup code runs safely] The opt-in loader also exposes a minimal SKSE messaging interface (QueryInterface id 1, RegisterListener/Dispatch/GetEventName/GetVersion) for plugins that request it.
- [GLES 3 now presents the game frame directly with eglSwapBuffers on the Android game window instead of copying it into the DXVK backbuffer — the visible main-window frame is GLES-rendered without DXVK presenting on it] DXVK surface creation is deferred while GLES owns the window, and the EGL surface is released on failure so the automatic DXVK fallback can take over the same window.
- [Touch controls, custom PNG icons and the button-label atlas are mirrored into the direct GLES frame — the overlay stays on top of the GLES-rendered game without DXVK presenting the main window] The same XYZRHW textured quads are drawn by a small GLES overlay program and texture cache.
- [GLES active route adds non-texture render targets, StretchRect blits and ColorFill — auxiliary D3D9 surfaces render through the GLES target path] Viewport and scissor rects are converted from D3D9 top-left to GLES bottom-left coordinates.
- [Unsupported guest operations (UpdateTexture/UpdateSurface/GetRenderTargetData, cube/volume textures and patch draws) now disable the active GLES route instead of drawing a silently wrong frame — the DXVK fallback is chosen immediately]
- [UpdateTexture, UpdateSurface and GetRenderTargetData are translated in the active GLES route — dynamic texture/surface copies and render-target readbacks stay in sync without triggering the DXVK fallback] Surface locks and system-memory buffers upload into the matching GLES texture before copies.
- [Cube and volume textures are created, uploaded and sampled through matching GLES targets, including compressed cube faces — sky/reflection cube maps and volume textures can stay on the GLES route]
- [Checkerboard reconstruction runs inside the direct GLES presentation shader instead of only on the DXVK backbuffer — the half-height scene is rebuilt to the full game frame on the GLES swap path] Viewport, scissor and clear rectangles are scaled for the GLES checkerboard pass too.
- [Render-target textures use their own orientation and per-target clip-Y flip, viewport/scissor and blit rules — auxiliary render targets no longer appear vertically inverted when sampled by later draws]
- [Partial Clear rectangles, offscreen plain surfaces and locked surface uploads are mirrored to the GLES route — more of the engine surface-update stream avoids the fallback]
- [Frame generation now runs on the direct GLES presentation path: 2x/3x crossfade blends the current GLES frame with the previous one in a GLES shader and motion-compensated modes compute CPU blocks and upload the interpolated frames — both generate multiple eglSwapBuffers frames without the DXVK backbuffer]
- [The touch overlay is rendered once into a GLES texture and composited into every generated/presented frame, so generated frames stay sharp and keep the controls on top without re-running the overlay for each output]
- [GLES accepts all mip-level uploads (base level is sampled), ATI/BC DXT2/DXT4 variants, A8B8G8R8/X8B8G8R8 and G16R16 formats — texture streaming no longer trips the fallback on extra mip levels or these formats]
- [ProcessVertices now mirrors its transformed destination vertex buffer into the GLES VBO, and partial cube-face / volume box uploads use GLES sub-image updates — more of the D3D9 processing and dynamic texture stream stays on the GLES route]
- [MRT render-target slots 1-3 attach to the primary GLES FBO with matching color outputs, and N-patch DrawRectPatch/DrawTriPatch calls no longer disable the active route (the host DXVK stub returns invalidcall for patches as well)]

### Fixes
- [Touch buttons release when your finger slides off them — actions stop when you move away] The overlay no longer keeps the last button pressed.
- [The fixed look stick responds with less thumb travel — aiming feels quicker] Small movements start turning the camera instead of sitting inside the game's deadzone.
- [Controller vertical movement stays centred at rest — no small drift when a stick is released] Y-axis input is converted cleanly in both directions.
- [Controllers that report movement and buttons together keep working on Android — analog sticks and triggers stay responsive] Movement events are no longer dropped when a pad combines input sources.
- [Log opens before the native code loads — even an immediate start crash leaves its reason in log.txt] If the game folder cannot be written, the log goes to the app's external files folder.
- [Folder browser keeps Up a level at the top and sorts folders A to Z — finding the right folder takes fewer taps]

## 1.1.8 — 2026-12-11

A long session no longer ends with "out of COM objects".

### Fixes
- [Video objects are recycled when the game lets go of them — hours of play with many texture mods no longer stop at "out of COM objects"] Buffers and targets the GPU still holds no longer keep an object slot busy after the game released it.
- [The log records how many video objects are alive, by kind — a report shows which one grows] It writes a line when the count crosses a threshold and leaves `port/save/comdump.txt` behind if it ever runs out.
- [The run before the last one is kept as `port/log.prev.txt` — the last error survives a restart] Export logs packs it together with `comdump.txt`, so the reason is in the zip even after the app was opened again.

### Notes
Reported on a Retroid Pocket 5 (Snapdragon 865, Adreno 650): the game ran well
and then stopped with `out of COM objects` about every 90 minutes, with 4.4 GB
of RAM still free. The bridge gave a slot to every object it handed to the game
and only took it back when the GPU-side object disappeared, but the device keeps
its own reference to buffers and targets that are still bound, so those slots
were never returned. The wrapper now lives exactly as long as the game's own
reference, and the table is four times larger as a safety net.

## 1.1.7 — 2026-11-17

The race-menu rebuild is one shot, and the log says which save a load opened.

### Fixes
- [Repair character face opens the race menu once and switches itself off — the menu stops appearing on later loads] Confirm it with X without changing the race, then save; tap it again if the face comes back dark.
- [The log names the save file and its time — "Continue" picking a different save is visible] Every load records which `.ess` it opened and when that file was written.

### Notes
The reporter found that loading a save by hand fixed the face while "Continue"
did not. Continue loads the newest save on disk, so a stale autosave can win;
the log now names and dates the file so a report shows it. Tested on a Retroid
Pocket G2 (Android 13): menu opens once after a load, switch removed at the
same moment.

## 1.1.6 — 2026-11-17

The race-menu rebuild is back and stays on for every load.

### Fixes
- [Repair character face opens the race menu again — a save that is already dark gets its head rebuilt] Confirm it with X without changing the race; the button also writes the face-tint dump.
- [The rebuild now runs on every load while it is on — a save that only looks right until the game restarts stays fixed] The switch is no longer consumed after the first menu; remove `port/save/facerebuild.txt` or create `nofacerebuild.txt` to stop it.
- [The Support text says how to leave the menu — no stuck character] It names the X button and says to close the console first if the menu does not answer.

### Notes
Reported by the reporter who tested 1.1.3: the menu rebuild fixed the face (99%), X did not confirm the menu, and loading through "Continue" showed the dark face again because the switch had already been used. This build fixes both. Tested on a Retroid Pocket G2 (Android 13): the menu opens after a save load with the character's own race selected.

## 1.1.5 — 2026-11-17

The face repair only costs anything while it is in use.

### Fixes
- [The face repair is off until Repair character face is tapped — the device stays as cool as before] With it off, the game's texture upload path is untouched; the button turns it on for as long as a face needs fixing.
- [The debug console check reads the game folder every four seconds instead of every second — no storage stalls while playing] It only runs for the port's test builds.

### Notes
Tested on a Retroid Pocket G2 (Android 13): Support, save load at 30 fps and the
tint dump. The heat regression reported on 1.1.0-1.1.4 came from the tint watch
running on every texture upload; with the repair opt-in, the default path is the
same as 1.0.1.

## 1.1.4 — 2026-11-17

The face menu that opened by itself is gone.

### Fixes
- [Repair character face no longer opens the race menu — nothing pops up while you play] The button keeps the automatic repair and the texture dump only.
- [The console steps use player.setrace again — a save that is already dark is fixed in a few seconds] The README and the Support tab name the race to type and say to keep any Vampire in the name.

### Notes
Tested on a Retroid Pocket G2 (Android 13): Support, save load at 30 fps and the
tint dump. The 1.1.3 menu trigger is removed; the automatic tint repair and the
dump are unchanged.

## 1.1.3 — 2026-11-17

A save that is already dark gets its head rebuilt.

### Fixes
- [Repair character face rebuilds the head in the game's race menu — a save that is already dark is fixed without curing vampirism] The menu opens once about a minute after the save loads; confirm it unchanged and the colours come back.
- [The race menu is asked for once and then stops — nothing pops up on later loads] The switch file is removed as soon as the menu is requested.
- [The Support text names only what works — no console commands for a vampire] The steps point to the one-tap rebuild, an older save, or a cure.

### Notes
Tested on a Retroid Pocket G2 (Android 13): Repair character face arms the
rebuild, the save loads, and the race menu opens by itself with the character's
own race selected (the log shows the console command and the rebuilt face
tints); leaving it without changes keeps the character. A dark save from a
vampire was not available for this test, so the reporter was asked to try it.

## 1.1.2 — 2026-11-17

The face repair's steps only name what actually works.

### Fixes
- [Support no longer sends vampires to commands that do nothing — the save fix is the one that works] The steps say to load an older save or cure vampirism, and why `player.setrace` and the Face Sculptor cannot do it.

### Notes
Tested on a Retroid Pocket G2 (Android 13): the Support tab shows the new
steps. No game code changed in this build; 1.1.0 carries the face fix.

## 1.1.1 — 2026-11-17

The face repair's instructions name the character's own race.

### Fixes
- [Support asks for the character's own race before changing it — the console fix can no longer cure vampirism] The text says to run `player.getrace` first and to keep any `Vampire` in the name, and points to the Face Sculptor as the in-game way.

### Notes
Tested on a Retroid Pocket G2 (Android 13): the Support tab shows the new
steps. No game code changed in this build; 1.1.0 carries the face fix.

## 1.1.0 — 2026-11-17

The character's face keeps its colours when the game rebuilds it.

### Fixes
- [A rebuilt face keeps the colours it had — no dark or brown face after the character becomes a vampire] When the game rewrites the face tint empty, the port puts the last good colours back instead of showing a skinless face.
- [Repair character face in the Support tab — the fix is one tap away and the report carries the face itself] The button turns the repair on explicitly and writes a DDS dump of the tint the game built.
- [Face tint dumps travel in the log zip — a report shows what the game wrote instead of describing it] Export logs now includes `port/save/texdump`.
- [The console workaround is written down — a save that is already dark can be fixed without waiting for a patch] The README and the Support tab show `player.setrace` for the character's own race.

### Notes
Tested on a Retroid Pocket G2 (Android 13): install over 1.0.1, launcher,
Support → Repair character face (the switches land in the game folder on the
SD card), save load at 30 fps, and the tint dump (one sample per size in
`port/save/texdump`). A healthy save writes the tint with content, so the
repair stays out of the way. The vampirism case still needs a report from a
save that shows it: attach the log and the dumps with **Export logs**.

## 1.0.1 — 2026-11-16

Controllers connected next to the handheld's own controls.

### Fixes
- [Every connected controller now drives the game, not only the first one Android lists — a docked PS4 or 8BitDo pad works alongside the integrated controls] All pads are merged into the player-1 report the game actually reads.
- [The game notices stick and trigger movement as new input — the camera and movement respond on every supported pad] The XInput packet number changes for any part of the state, not only for buttons.
- [The log names every controller the game found — a controller report shows which pads were opened] The port lists each joystick and the slot it took at startup.

### Notes
Tested on a Retroid Pocket G2 (Android 15) with a USB hub and an external
controller next to the integrated controls: both drive the game.

## 1.0.0 — 2026-11-14

The first release made to be updated: verified downloads, one-tap reports and
a launcher that says why a device cannot run the game.

### New
- [Export logs in the Support tab — one tap gives the file a bug report needs]
  The zip holds the game log, the last exit report, the graphics settings and
  the device summary, and lands in the game's port folder.
- [Device check before Play — a sentence instead of the game closing at the logo]
  Vulkan 1.1 and the memory the game needs are checked, and a Mali or
  Immortalis phone is asked to install the custom Vulkan driver first.
- [Resumed Steam download — an interrupted 8.4 GB download continues where it stopped]
  The parts already written are kept and skipped on the next attempt.

### Fixes
- [Java crashes are recorded next to the game log — the reason for a close survives the restart]
  The launcher, the game activity and the download service all add their trace
  to last_exit.txt.
- [Updates are checked against the release checksum — the launcher refuses a file it cannot verify]
  The APK is signed and published with its SHA-256, and a download without
  either one is not handed to the installer.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): install over 0.2.5,
launcher, main menu at 30 fps, audio, fullscreen and coming back from the
background. The Android package of every release now carries the release key
and a SHA256SUMS asset next to the APK.

## 0.2.5 — 2026-11-14

Coming back to the game after minimising it.

### Fixes
- [The swap chain is rebuilt on the new surface when Android replaces the game window — the picture comes back after you minimise and reopen the game]
  The game no longer keeps running behind a black screen until it is closed.
- [A failed swap chain rebuild is retried on the next frame — no black screen or crash while the app is in the background]
  Frames are skipped while there is no window to draw to.

### Notes
Tested on a Retroid Pocket 5 (Adreno 650, Android 13) and a Retroid Pocket G2
(Adreno A22, Android 15): main menu, minimised with Home and reopened, three
times in a row, at 30 fps.

## 0.2.4 — 2026-11-09

Shadow stability.

### Fixes
- [Shadow distance now follows the shadow detail — ground shadows stop sliding and changing shape when the camera turns]
  The shadow map reaches past the visible ground instead of ending a few metres ahead of the player.
- [Shadow bias and blur now follow the shadow detail — shadows stay attached to their casters with fewer stripes]
  Each level uses its own distance, bias and blur instead of the engine's defaults.
- [Sun shadows update immediately — no slow drift from the update timer]
  The delay is zero and the interval is short, so the sun shadow no longer lags behind the camera.
- [Shadow and main Z pre-passes stay off — no flashing shadow mask or objects]
  The launcher keeps the game's defaults instead of forcing the pre-passes on.
- [Deferred land and grass shadows are off — the ground keeps the stable shadow map and the GPU does less work]
  Character and object shadows still render; the screen-space land/grass pass is skipped.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): Riverwood street,
Ultra shadow detail, 30 fps. A new effect can still show a brief hitch while
its shader compiles; after that the ground shadow stays put.

## 0.2.3 — 2026-11-08

Performance pass for heavy world scenes.

### Performance
- [x87 top of stack kept in a local register — about 20% less CPU time per frame in CPU-limited scenes]
  The common fld/fstp/fmul/fadd path no longer reloads the FPU stack pointer for every instruction.
- [Internal symbols hidden and PLT calls removed — less overhead on every recompiled call and a faster start]
  Generated functions no longer go through the dynamic linker.
- [Interlocked operations without redundant fences — fewer stalls in busy scenes]
  The atomic read-modify-write already provides the ordering x86 needs.
- [Watchdog diagnostics kept out of the hot path — lower CPU use while playing]
  The per-import record only keeps the cheap last-call fields during normal play.
- [Guest memory asks for huge pages — fewer TLB misses where the kernel supports them]
  The 4 GiB guest window uses 2 MiB pages when the kernel allows them.
- [ARMv8.2/LSE build — faster locks and reference counts on modern phones]
  Interlocked operations compile to single instructions instead of outline helper calls.

### Notes
This build targets ARMv8.2/LSE (Cortex-A75/A55 and newer). The Retroid Pocket
G2 and Xiaomi 15T are supported; older ARMv8.0 devices should stay on 0.2.2.

At 1280x720 low in Whiterun, where the CPU limits the frame rate, 0.2.2 ran
at 39.6 fps and 0.2.3 at 49.6 fps; CPU time per frame fell about 20%. At
1920x1080 with 2x MSAA and 4x anisotropic filtering the GPU is the limit:
both versions stay around 38 fps at the same GPU clock and similar
temperatures. The gain is CPU headroom for lower resolutions and settings,
not extra frames when the GPU is already saturated.

## 0.2.2 — 2026-11-08

Test suites and the release gate.

### Tests
- [Automated tests for launcher settings and Steam downloads — broken settings and corrupted downloads are caught before a release]
  The launcher and Steam client suites run on the JVM, and the release script
  refuses to publish when one of them fails.
- [Native tests for touch controls, textures and INI settings — control and graphics regressions are caught before a release]
  Stick clamping, DXT decoding, the second-screen layout and the x87 helpers
  are checked on the host, without a phone or the game files.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): launcher, touch
overlay, A button, drag camera, save load, 30 fps and audio.

## 0.2.1 — 2026-11-07

Blue weapon glitch and new-object flicker.

### Fixes
- [Pipeline cache save is now synchronized with pipeline creation — no more flat blue weapon or wrong draws]
  The save thread takes an exclusive lock while pipeline creation holds a
  shared lock, so the driver never reads the cache in the middle of a write.
- [Old pipeline cache is discarded and new saves are checksummed — a corrupted cache can no longer come back]
  The cache moved to a versioned file that is validated on load; the pre-fix
  file is deleted on first launch and rebuilt cleanly.
- [Turning off "Asynchronous rendering" stops new-object flicker — play without flashing at the cost of a hitch on first sight]
  With async on, first-time objects can skip a frame while they compile; with
  it off, loading a new effect can pause the frame instead.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): launcher, save load
and 30 fps with the fix installed; flicker gone with async off. The flat blue
weapon was reproduced on both Adreno and Mali-G720 (Xiaomi 15T, PanVK).

## 0.2.0 — 2026-11-07

Steam install, a simpler launcher and smaller game folders.

### Steam
- [Steam sign-in with a QR code — download the game data without a PC]
  Scan the code with the Steam app; the session stays encrypted on the device
  so the next launch only asks for Continue.
- [Steam download of the 2011 game and DLCs — the downloaded folder is selected automatically]
  The optional 4.7 GB high-resolution pack and the PC executable/DLLs are
  skipped.
- [Foreground download service — the transfer survives the screen turning off]
  A notification shows the progress and has a Cancel button.
- [Remove Steam download or Remove this game folder — reclaim storage without losing saves]
  Both ask for a second tap; only Data and appinfo.bin are deleted, and
  port/save stays.

### Launcher
- [Game folder only needs Data — no PC executable or DLLs to copy]
  The executable images are built into the app and mapped at launch.
- [Game Files is one screen; Settings holds Graphics, GPU Driver and Plugins — fewer clicks]
  The menu is Play, Game Files and Settings, and the load order moved into
  Settings.
- [Built-in folder browser with Internal storage and SD card shortcuts — pick folders the system picker refuses]
  Useful for SD-card roots and Download.
- [Launcher checks GitHub for updates and installs them — no sideloading for each new version]
  A New update board shows the patch notes and the download/install buttons.

### Fixes
- [Load order follows Plugins.txt and loadorder.txt — DLCs and mods load in the intended order]
  The five official masters stay at the top in their required order, and the
  launcher imports the files the game already uses.
- [Enabled plugins now reach the game — changes in the launcher actually load in Skyrim]
  Plugins.txt and loadorder.txt are written to port/save/Documents/Skyrim,
  where the game reads them, and mirrored to Documents/My Games/Skyrim.
- [The non-working "Draw UI at native resolution" option is gone — no misleading setting]
  Choose the screen's own resolution when you want the sharpest UI.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): QR and saved-session
login, 8.4 GB Steam verification, menu, save list and 30 fps. The Retroid's
background cleaner (`com.rp.settings`) force-stops apps when the screen turns
off; exempt Skyrim Androidborn if a download stops.

## 0.1.6 — 2026-11-06

### Launcher
- [Launcher checks GitHub for new releases — you are told when an update is available and can install it from the launcher]
  A New update board appears on the right with the patch notes and the
  download/install buttons. The APK downloads in the background and Android's
  installer opens.

## 0.1.5 — 2026-11-06

Touch controls.

### Touch
- [Buttons are labelled on screen — you always know which button you are pressing]
  A/B/X/Y, LB/RB/LT/RT and the Xbox View/Menu symbols are drawn inside each
  button, and the keyboard button shows a clear key layout.
- [Drag camera — look around by sliding your finger anywhere on the screen]
  The camera follows the swipe and stops shortly after you lift the finger.
- [Camera control can be changed in the launcher — the old fixed joystick is still available]
  A "Camera control" row chooses between Joystick and Touch drag.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15): launcher, touch
labels, drag camera, joystick camera, save load and 30 fps.

## 0.1.4 — 2026-11-06

Audio fix.

### Audio
- [Slow audio start no longer mutes the session — music and effects work on Mali with PanVK]
  The mixer waits for the audio device and recovers instead of staying silent
  until the next launch.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15). A Mali-G720 (Xiaomi 15T,
Android 15) needs the PanVK driver; see the README.

## 0.1.3 — 2026-11-06

Launcher icon.

### Launcher
- [Skyrim dragon icon — the app is easy to recognize on the home screen] The
  app now uses the Skyrim dragon emblem instead of the plain diamond icon.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15).

## 0.1.2 — 2026-11-06

Touch controls.

### Touch
- [Right-side look stick — camera control works like a controller analog
  stick] The right half of the screen has a fixed base with a knob that stays
  inside it; drag in any direction to look on touch-only devices.
- [LT/RT buttons — left and right hand attacks work on touch-only devices]
  The triggers are now passed to the game instead of staying at zero.
- [Overlay stays visible — the first touch acts immediately] The old 2-second
  auto-hide consumed the first touch and disabled the controls; it is gone.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15).

## 0.1.1 — 2026-11-06

Performance and heat pass.

### Performance
- [Sampling profiler is now opt-in — lower CPU use and less heat while playing]
  It only runs when you create `port/save/prof.txt`, instead of on every
  launch.
- [New "Disable post-processing (TEOFIS)" option — more GPU headroom, a cooler device and no solid-blue underwater view]
  It skips tonemapping, bloom, colour grading and depth of field, and also
  fixes the black world map and the solid-blue underwater screen.
- [New "Disable tree animations" option — less CPU work in forests] It stops
  the per-frame tree animation.
- ["Extra low" preset now applies the full low-end set — one-click maximum performance]
  Grass, shadows, decals, anti-aliasing, anisotropic filtering, depth of
  field and skinned trees are off; LOD and terrain distances are shorter,
  particles are capped at 100 and water is cheap.
- ["Disable shadows" now turns the shadow passes off — the option finally saves GPU and CPU work]
  It no longer only shrinks the shadow map, so it is not slower than shadows
  on.
- [Float emulation is enabled — fewer black dots and HDR/blur glitches]
  Invalid values no longer reach the HDR and blur passes.
- [New "Asynchronous rendering" and "Sustained performance mode" toggles — control smoothness and heat]
  Async is on by default; sustained mode asks Android for a steadier clock.
- [Package id unchanged — saves, settings and drivers survive the update]
  The release installs over 0.1.0.

### Notes
Tested on a Retroid Pocket G2 (Adreno A22, Android 15).

## 0.1.0 — 2026-11-06

First release under the Androidborn name.

### Launcher
- [Custom launcher — set up the game folder, graphics, GPU driver, plugins and controls without editing files]
  Everything is in one place before Play.
- [Custom Vulkan driver install and selection — use a Turnip/Mr. Purple driver per game]
  The selected driver is loaded only for the game.
- [Graphics presets and per-option controls — tune the game for your device]
  Presets from Extra low to Ultra, resolution, anti-aliasing, anisotropic
  filtering, textures, shadows, decals, blur, object fade and vertical sync.
- [Gamepad navigation and touch overlay — play with or without a controller]
  The touch overlay includes a Nintendo button layout option.

### Graphics
- [30 fps frame cap with a persistent pipeline cache, async shaders and a non-spinning limiter — stable frame rate and low CPU/heat]
  The cap uses MAILBOX presentation and does not busy-wait.
- [Persistent pipeline cache — no shader rebuilds every launch] Compiled
  pipelines are saved and reused.
- [Edge-to-edge immersive mode — full-screen on Android 15 with no black strips]
  The status and navigation bars no longer inset the game.

### Audio
- [xWMA decoding off the mixing thread and a deeper audio queue — music and voices without crackle]
  Buffers are fully decoded before the mixer sees them, and the queue stays
  above one device buffer.

### Update
- [Package id unchanged — saves kept] Saves live outside the app folder.

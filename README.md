# Skyrim Androidborn

An unofficial native Android port of the 2011 PC version of *The Elder Scrolls
V: Skyrim* (not Special Edition). It runs on arm64 Android devices with
Vulkan 1.1.

Tested on a **Retroid Pocket G2** (Adreno A22, Android 15). Also tested on a
**Xiaomi 15T** (Mali-G720, Android 15) with the PanVK driver. Mali and
Immortalis devices need that driver; see the first section.

Current version: **1.2.1** — see [CHANGELOG.md](CHANGELOG.md).

## Mali and Immortalis GPUs: install the PanVK driver first

Mali and Immortalis GPUs (for example Mali-G57, G68, G7xx, G6xx,
Immortalis-G720 and G925) need a custom Vulkan driver. The stock Mali driver
crashes inside its shader compiler while Skyrim builds its shaders, so the game
closes shortly after the Bethesda logo. This is a driver bug, not a game
setting.

1. On the device, download the newest `mali-panvk-*.zip` from
   [JimVulkan/mali-panvk releases](https://github.com/JimVulkan/mali-panvk/releases).
   Tested with `mali-panvk-27.0.0-devel-r10.zip`; Android 12 or newer, 64-bit.
2. Open Skyrim Androidborn and tap **Settings**.
3. Open the **GPU Driver** tab.
4. Tap **Choose driver zip** and pick the zip you downloaded.
5. The launcher installs it and selects it. If an older PanVK entry is already
   in the list, select it and tap **Remove selected driver** first.
6. Go back and tap **Play**. The driver applies on the next launch.

The first launch compiles shaders and can take a little longer. If the game
still closes after the Bethesda logo, open an issue and attach `port/log.txt`
and `port/last_exit.txt`.

Adreno GPUs (Snapdragon) use the system driver; this step is not needed.

## Screenshots

![Skyrim Androidborn launcher](images/androidborn-launcher.jpg)

![Graphics settings](images/androidborn-settings.jpg)

![Gameplay](images/androidborn-gameplay.jpg)

## What you need

- arm64 Android 9 or newer with Vulkan 1.1. Version 0.2.4 is built for
  ARMv8.2/LSE (Cortex-A75/A55 and newer); older ARMv8.0 devices should stay
  on 0.2.2.
- On a Mali or Immortalis GPU, the PanVK driver zip from the first section.
- Around 3 GB of RAM and 10 GB of free storage.
- A Steam account that owns the 2011 game, or a `Data` folder from your own
  PC copy. The 2011 original only; Special Edition does not work.
- A controller is recommended; the touch overlay works without one.

## Install

1. **Install the APK.** Open it on the device (allow "Install unknown apps"
   for your file manager or browser) or run `adb install -r
   Skyrim-Androidborn-<version>.apk`. Newer versions install over older ones.
2. **Open the app**, choose **Game Files** and scroll down to **Steam**.
3. **Sign in with Steam.** Scan the QR code with the Steam app on your phone
   and confirm.
4. **Download the game data.** Pick a folder; the launcher downloads the 2011
   game data and its DLCs and selects that folder automatically.
5. **Tap Play.**

No PC or manual extraction is needed: the launcher gets the game data
directly from Steam (about 8.4 GB). The optional 4.7 GB high-resolution pack
and the PC executable/DLLs are skipped.

### If you already have a Data folder

1. Copy the `Data` folder from your PC install into a folder outside
   `Android/data`, for example `Internal storage/Skyrim/Data`.
2. In **Game Files**, choose **Choose Skyrim folder** and pick
   `Internal storage/Skyrim`.
3. Tap Play.

## Your saves and files

Everything the port writes goes into a `port` folder inside the game folder.
Saves live under `port/save/Documents/My Games/Skyrim`; the log is
`port/log.txt` and the run before it is kept as `port/log.prev.txt`.
The log is opened by the launcher before the native code loads, so an
immediate startup crash still leaves its reason there. If the game folder
cannot be written, the log goes to the app's external files folder instead.
Uninstalling the app does not delete saves.

### Removing a copy

**Game Files** has **Remove Steam download** and **Remove this game folder**.
Both ask for a second tap, delete only `Data` and `appinfo.bin`, and keep
`port/save` so your saves stay. Removing the folder that is currently selected
also clears it, so choose another copy before pressing Play.

## Controls

- [Controllers use the Xbox layout by default — Nintendo layouts can be swapped in the launcher] Bluetooth, USB and integrated pads work in game; Android pads without an SDL mapping use a standard raw controller fallback.
- [Touch overlay has every control labelled — play without a controller] Left stick, A/B/X/Y, LT/RT, shoulders, Start and Back, plus a keyboard button, Xbox View/Menu symbols, Sneak (L3) by the left stick and Toggle POV (R3) by the camera. LT/RT are the left/right hand attacks.
- [Touch layout editor moves every button — arrange the overlay for your grip] **Input/Output → Edit touch layout** drags any control; Save writes `port/save/touch_layout.cfg` and Reset returns to the built-in layout. **Hotkey buttons (1-8)** adds favourite-key taps at the top, also draggable.
- [Custom touch icons are PNG files in `port/icons` — match your own artwork] Name a file after the button (`A.png`, `Start.png`, `Sneak.png`, `H1.png`…) and restart; delete the file to return to the drawn symbol.
- [Camera control in the launcher — pick the feel that suits your thumb] **Touch drag** (default) lets you slide a finger anywhere outside the controls, including while holding a button, and the camera follows the swipe and stops when you lift; **Joystick** keeps the fixed-base analog stick on the right half of the screen.

## Settings

**Game Files** holds the folder chooser, the Steam sign-in/download and the
removal buttons. **Settings** opens six tabs: **Graphics**, **Input/Output**,
**Advanced**, **GPU Driver**, **Plugins** and **Support**.

The launcher writes only the game settings that changed, so hand edits to
`SkyrimPrefs.ini` and `Skyrim.ini` survive. **Reapply preset** writes the
whole preset again when you want a clean start. **Play** checks the loose
language files for the selected game language first and lists any missing
files; when the English files are present it offers **Use English**.

**Input/Output** collects the touch overlay controls (labels, colour tint,
camera sensitivity, hotkey buttons, contextual A/RB visibility), the camera
mode, Nintendo layout, the layout editor and the audio driver (Default,
OpenSL ES or AAudio). Contextual visibility reads the HUD's ActivateButton and
CompassShoutMeter state and hides A when nothing can be used and RB when no
shout is available. **Advanced** holds CPU cores (Automatic, All cores, Fast
cores only, One fast core) and optional speed-ups: disable grass, particle
quality, shorter terrain/tree and light/shine distances, bilinear texture
filtering, frame generation and the Direct3D thread lock. All of them are off
unless chosen.

**Plugins** marks Special Edition plugins with `(SE)` and disables any plugin
whose master files are missing, naming the missing master. **Play** skips
damaged or 64-bit SKSE plugin DLLs and records them in `port/log.txt`; a bad
plugin cannot stop the game from starting. **Enable SKSE plugins (experimental)**
in Advanced runs 32-bit plugins whose imports are available through the port's
x86 interpreter; anything unsupported is skipped and named in the log.

### Special Edition mod archives

When you press **Play**, `.bsa` archives in `Data` that use the Special Edition
v105 LZ4 format are converted once into `port/bsa_converted` as uncompressed
Legendary Edition v104 archives (names, folder structure and file hashes kept).
The original archive is never changed or deleted. The cache is reused until
the source archive changes; damaged or big-endian Xbox archives are skipped so
they cannot stop the game.

| Setting | What it does | Why it helps |
|---|---|---|
| **Detail** | Extra low, Low, Medium, High or Ultra. Low is the default. | One click for the right balance; Extra low is the maximum-savings preset. |
| **Resolution** | The screen's own resolution or a lower one, stretched to fill the screen. | Lower resolutions are the biggest GPU saving; the screen's own is the sharpest UI. |
| **Antialiasing / Anisotropic filtering** | MSAA and anisotropic filtering levels. | Lower values reduce GPU work. |
| **Texture quality / Shadow detail / Decals / Radial blur / Object fade** | The same options as the PC launcher; Shadow detail also sets the shadow distance, bias and blur. | Tune visuals against performance. |
| **Vertical sync** | Locks presentation to the display refresh. | Smooth motion when the frame rate is uncapped. |
| **Disable shadows** | Turns the shadow passes off. | Less GPU and CPU work, and it no longer runs slower than shadows on. |
| **Disable tree animations** | Stops per-frame tree animation. | Less CPU work in forests. |
| **Disable post-processing (TEOFIS)** | Skips tonemapping, bloom, colour grading and depth of field. | Large GPU saving, cooler device, and it fixes the black world map and the solid-blue underwater screen. |
| **Asynchronous rendering** | Compiles shaders on background threads (on by default). | Avoids freezes when new effects appear; turn it off if objects pop in or flash. |
| **Sustained performance mode** | Asks Android for a steady clock instead of short boosts. | Can keep the device cooler and the fan quieter. |
| **Touch controls / Nintendo layout** | Shows the touch overlay; swaps A/B and X/Y on controllers. | Play without a controller, or match Nintendo buttons. |
| **Camera control** | Picks the drag-anywhere camera or the fixed-base look stick. | Use the camera that feels right on your phone. |
| **FPS counter** | Off, Frame rate, or Full (frame times, memory and GPU load). | See only the diagnostics you need. |
| **Reapply preset** | Writes the whole chosen preset to the INIs again on the next Play. | Keeps hand edits until you ask for a clean preset. |
| **CPU cores** (Advanced) | Automatic, All cores, Fast cores only or One fast core. | Tunes which cores the game's threads use on your phone. |
| **Speed-ups** (Advanced) | Disable grass, particle quality, shorter distances, bilinear filtering. | Optional savings for a GPU-bound phone; off by default. |
| **Audio driver** (Input/Output) | Default, OpenSL ES or AAudio. | Pick the output path that avoids delay on your device. |
| **Edit touch layout** (Input/Output) | Drag any touch button; Save or Reset. | Put controls where your thumbs reach. |
| **Frame generation** (Advanced) | Off, 2x/3x crossfade or 2x/3x motion-compensated. | Experimental smoother motion; off by default. Motion compensation is CPU-heavy. |
| **Contextual visibility** (Input/Output) | Hides A without an activation target and RB without a shout. | Less clutter; uses the HUD menu's own visibility flags. |
| **Checkerboard pass** (Advanced) | Halves the main-scene viewport height and reconstructs full lines at Present. | Experimental render-path saving; off by default. |
| **Renderer** (Advanced) | DXVK (Vulkan) or OpenGL ES 3 probe with automatic DXVK fallback. | Lets the port probe GLES 3 without risking startup. |

**Plugins** (in Settings) sets the load order and which plugins are active.
The five official masters keep their required order at the top; only mods can
be moved.

## Updates

The launcher checks GitHub for a newer release when it opens. When one is
available, a **New update** board appears on the right side of the launcher
with the patch notes, the download and an **Install update** button. Android
asks you to allow installs from the app the first time; after that, the new
version installs over the old one and your saves stay where they are.

## Troubleshooting

If the game does not start, check that the `Data` folder (with
`Data/Skyrim.esm`) is in the folder you selected. `port/log.txt` is rewritten
on every launch and the previous run stays in `port/log.prev.txt`; attach both
when reporting a problem.

### Downloads stop when the screen turns off

Skyrim Androidborn downloads in a foreground service, so Android keeps the
transfer alive in the background. Some handhelds ship a background cleaner
that force-stops apps anyway; on the Retroid Pocket G2 it is
`com.rp.settings`. Exempt Skyrim Androidborn from that cleaner, or keep the
launcher open while the data downloads.

### The character's face turns dark or brown

Skyrim rebuilds a character's face when their race changes, and after becoming
a vampire the rebuild can come out without the face colours — the character
keeps a dark or brown face while the body looks normal. The game does this on
its own, not because of a mod, and it is the same "dark face" reported for
modded NPCs.

1. **Settings → Support → Repair character face** keeps the last good face
   colours when the game rebuilds the tint empty, and writes a dump of what the
   game built; **Export logs** includes that dump. Leave it on while the face
   is still misbehaving; the repair costs a little work on every texture the
   game uploads, so it is off until you ask for it.
2. If the face in a save is already dark, **Repair character face** also opens
   the game's race menu once, after the next load. Confirm it with X **without
   changing the race** and then **save**: the head is rebuilt from the
   character's own data and the button switches itself off. Tap it again if the
   face comes back dark. **Continue** loads the newest save in the folder, so
   save before using it. If the menu does not answer, the console may still be
   open: close it with the keyboard button first. Loading a save from before the
   change also works.

### Mali GPUs

See [Mali and Immortalis GPUs: install the PanVK driver first](#mali-and-immortalis-gpus-install-the-panvk-driver-first).
The stock Mali driver crashes in its shader compiler; PanVK avoids it. The
launcher installs the same driver zips the emulators use.

## Technical details

### Renderer

The port uses DXVK 1.10.3 (D3D9 to Vulkan 1.1) with Android presentation and
the custom-driver loader. **Advanced → Renderer** can select
**OpenGL ES 3 (probe, DXVK fallback)**: before the game window opens the port
creates a hidden SDL GLES 3 context, checks `GL_VERSION` starts with
`OpenGL ES 3`, logs the result, and automatically falls back to DXVK/Vulkan if
the probe fails or the GLES path is unavailable. The probe also runs a real
GLES 3 self-test through the active `gles_render` layer (shader program,
D3D9 format texture upload with BGRA swizzle, sampler/state translation, VBO,
FBO render target, clear, draw and readback). The D3D9-to-GLES format mapping
and translation layer are in place as tested foundations (color, depth and
compressed formats, plus a D3D9 shader bytecode translator for vs/ps 2.0/3.0
ALU/TEXLD subsets whose GLSL ES 3.00 output is compiled and linked in the
GLES self-test; the layer also accepts vertex/index buffers, D3D9 vertex
declarations and indexed draws). With **Renderer → OpenGL ES 3** selected, the
D3D9 bridge also runs a shadow audit over the real game command stream
(textures, vertex declarations, shader bytecode, render/sampler states and
draws), mirrors supported resources/data/shaders and executes supported
indexed draws into a hidden GLES render target, logs what the translator still
lacks, and keeps DXVK/Vulkan active for presentation until the entire stream
is covered. On Android the game frame is presented directly by `eglSwapBuffers` on the game
window once the complete frame is supported: the port attaches an EGL ES3
surface to the game's native window, defers DXVK swap-chain creation while GLES
owns the window, and mirrors the touch overlay (disc/font/icon textures and
textured quads) into the same GLES frame, and composites it over every
presented frame. When direct EGL is unavailable (for example in a desktop test
build), the frame is copied into the D3D9 backbuffer for DXVK to present
instead. On the first capability/upload/shader/draw failure the EGL surface is
released, the active GLES route disables itself automatically and the DXVK
fallback takes over the window. The active route covers FVF vertex layouts,
transforms, DrawPrimitive/UP, indexed UP draws, render targets backed by
textures or standalone surfaces, StretchRect/ColorFill, UpdateTexture,
UpdateSurface, GetRenderTargetData, ProcessVertices, cube and volume textures
(including partial face/box uploads), MRT slots 1-3, multiple vertex streams,
partial 32-bit texture rectangle uploads, compressed/expanded texture uploads,
locked surface/system-memory uploads, partial Clear rectangles, viewport/scissor,
blend equations/factors, stencil, color-write and alpha-test state, and real
linked D3D9 vertex/pixel shader programs with uploaded constants and up to 16
samplers. Render-target textures use their own orientation and
per-target clip-Y/viewport/scissor handling so auxiliary targets sample upright.
The checkerboard pass is reconstructed by a GLES shader during direct
presentation instead of only on the DXVK backbuffer. Frame generation also runs
on the direct GLES path: 2x/3x crossfade blends current and previous GLES frames
in a shader, motion-compensated modes compute CPU blocks and upload the
interpolated frames, and the touch overlay is composited from a GLES texture
into every output frame. HDR/cube/volume uploads accept base-level sampling for
all mip levels and extra DXT2/DXT4 and A8B8G8R8/G16R16 formats. The shader
translator emits complete GLSL ES 3.00 programs with semantic interfaces,
constants, structured control flow, relative addressing, predicates and wider
ALU/TEX coverage; the SKSE interpreter also covers wider x86/SSE and string
instructions plus a minimal messaging interface. Direct presentation, the
touch overlay, checkerboard reconstruction, frame generation and the automatic
DXVK fallback were validated on a Retroid Pocket G2 (Android 15, Adreno);
OpenGL ES 3 remains opt-in in Advanced, and unsupported guest operations
trigger the automatic DXVK fallback instead of drawing a wrong frame.

### Game files

The game folder only needs the data from the 2011 game:

| Item | Notes |
|---|---|
| `Data/` | The game data folder, with `Skyrim.esm` inside. |

The executable and the three DLLs are not read from the folder: the build
maps their data sections from `gen/image_*.c` and supplies the code from the
recompiled `gen/`. They are still needed when building the port from source.

Other releases (retail disc, older patches, Special Edition) are untested.
Special Edition is 64-bit DirectX 11 and does not work.

The plugin files are written to `port/save/Documents/Skyrim` (the game's
`%LOCALAPPDATA%\Skyrim`) and mirrored to `Documents/My Games/Skyrim`. The
launcher imports the existing order and active set on first run.

Optional switches: create an empty file with one of these names in
`port/save/`:

| File | Effect |
|---|---|
| `singlecore.txt` | Runs all game threads on one core (slower, but rules out threading problems). |
| `allcores.txt` | Lets every thread use every core. |
| `fastcores.txt` | Keeps all game threads on the fast cores. |
| `prof.txt` | Turns the sampling profiler on (off by default). |
| `teofis.txt` | Same as the "Disable post-processing" option. |
| `noasync.txt` | Same as turning off "Asynchronous rendering". |
| `facefix.txt` | Same as **Support → Repair character face**: keeps the last good face tint when the game rebuilds it empty (off until then). |
| `nofacefix.txt` | Turns the face-tint repair off again. |
| `facerebuild.txt` | Written by **Repair character face**: asks the game for the race menu once, on the next save load, so a dark head is rebuilt. Removed after it is used; `nofacerebuild.txt` turns it off. |
| `facetrace.txt` | Logs every face tint the game builds and writes a DDS dump to `port/save/texdump` (also written by **Repair character face**). |
| `comlimit.txt` | Diagnostics: a number such as `2048` caps how many video objects may be alive at once. The log and `comdump.txt` name the kinds that fill the table. |
| `skse.txt` | Same as **Advanced → Enable SKSE plugins (experimental)**. |
| `noskse.txt` | Disables the SKSE plugin scan for a test run. |
| `bilinear.txt` | Same as **Advanced → Bilinear texture filtering**. |
| `framegen.txt` | `2`/`3` crossfade, `4`/`5` motion-compensated frame generation (off by default). |
| `touch_layout.cfg` | Saved touch button positions (written by the layout editor). |

### Building from source

The build has two stages:

1. Generate `gen/` from your game files. This is slow and only needs to be
   redone when the lifter changes. It also writes the PE images
   (`gen/image_*.c`) the runtime maps; both must come from the same files.
2. Build the APK with Gradle, the Android NDK and CMake.

Linux or WSL is the easiest host for stage 1. Stage 2 works on Windows, Linux
and macOS.

#### 1. Generate the recompiled code

Requirements: Python 3.10+ and:

```sh
pip install capstone==5.0.9 pefile==2024.8.26
```

`GAME` must contain `TESV_unpacked.exe` (the final 1.9.32.0.8 `TESV.exe`
after removing SteamStub with
[Steamless](https://github.com/atom0s/Steamless)), `d3dx9_42.dll`,
`binkw32.dll` and `X3DAudio1_7.dll`. Run from the repository root:

```sh
tools/regen_gen.sh GAME
```

Discovery takes several hours; lifting takes about 15 minutes. The generated
C is around 340 MB, plus about 95 MB of image source (about 18 MB in the
APK). `tools/regen_gen.sh` also validates that the images keep every table
the loader reads (a DLL whose import/export tables live in `.text` keeps it).

The image keeps the game's `.text`: MSVC leaves jump tables inside the code
section and the recompiled code reads them as data (the `memcpy` at
`0xF52E30` jumps through a table at `0xF52F38`). Dropping it makes the game
fault on that table, so `--text drop` is only for experiments, together with
`LB_IMAGE_GUARD=1` (which turns the omitted range into `PROT_NONE`).

If `gen/` already exists and the game files did not change, the four
`tools/embed_image.py` calls at the end of `tools/regen_gen.sh` are enough;
there is no need to rediscover and lift again.

`tools/find_refs.py GAME/TESV_unpacked.exe FaceTint` prints the address of a
string in the image and every generated function that loads it (for example
`f_5606F0`, which builds the face-tint path), so `gen/` stays readable after a
regeneration.

#### 2. Build the APK

Requirements:

- JDK 17 or newer.
- Android SDK Platform 34, Build-Tools 34, CMake 3.22.1.
- NDK r27 or newer (built with 29.0.14206865).

```sh
sdkmanager "platforms;android-34" "build-tools;34.0.0" "cmake;3.22.1" "ndk;29.0.14206865"
```

Then, from the repository root:

```sh
tools/build_custom.sh Skyrim-Androidborn-debug.apk    # debug/test build
tools/build_release.sh Skyrim-Androidborn-release.apk # release build
```

The first build takes 15 to 60 minutes. Recompiled files use 1 to 2 GB of RAM
each, so parallel compiles are capped with `LB_GEN_JOBS` (default 3). Raise it
in `android/app/build.gradle` with `"-DLB_GEN_JOBS=6"` if you have the RAM.

For a desktop test build (Linux), install `libsdl2-dev libvulkan-dev
libavcodec-dev libavutil-dev`, run `desktop/build.sh` and then
`build/lb GAME_DIR SAVE_DIR`. The Makefile takes `FFMPEG` and `FFMPEG_LIB`
when the FFmpeg 6 prefix is not `/usr`.

#### 3. Tests

```sh
tools/test.sh
```

Runs the launcher unit tests (`:app`) and the Steam client tests (`:steam`) on
the JVM; no device is needed. It also builds the native C/C++ tests in
`tests/native` (touch math, DXT decoding, INI parsing and the x87 helpers) with
`zig`; install it with `mise install zig`. The lifter tests in `tests/python`
run when `capstone` and `pefile` are available (`python3 -m pip install -r
tests/python/requirements.txt`, preferably in a venv); without them the suite
prints a skip message. `tools/release.sh` runs the same suites before it builds
an APK. The tests that touch the network or a real appinfo dump are opt-in:
`STEAM_SMOKE=1` for `QrSmokeTest`, `APPINFO_BIN=/path/appinfo.bin` for
`VdfTest`.

#### 4. Release

```sh
tools/release.sh 0.2.0
```

The release script checks that `CHANGELOG.md` has a section for the version,
that every bullet follows the `[Technical change — Positive impact]` format,
builds the release APK and creates the GitHub Release with the APK attached.
It also publishes `SHA256SUMS` next to the APK: the launcher checks that
digest (or the one GitHub reports for the asset) and refuses an update it
cannot verify. See [RULES.md](RULES.md).

The release APK is signed with a key kept outside the repository:

- key: `~/.local/share/skyrim-androidborn/release.jks`
- passwords and alias: `~/.local/share/skyrim-androidborn/keystore.properties`,
  linked from `android/keystore.properties` (git-ignored)
- certificate SHA-256:
  `D8:74:78:20:39:78:A6:D9:E8:F6:1D:DF:E5:F2:9C:FA:2D:30:68:A1:F1:3E:00:0A:63:63:15:72:30:77:EE:53`

Keep that key: a different one cannot update an installed copy. Without
`android/keystore.properties` the release build refuses to run.
`tools/build_release.sh` prints the certificate it finds and writes
`SHA256SUMS` before anything is published.

### Steam client and licenses

The `steam/` module is a Java port of SteamKit2 and keeps LGPL-2.1
(`steam/LICENSE-LGPL-2.1.txt`); its protobuf definitions are public domain
(`steam/LICENSE-PROTOBUFS`). Steam and the Steam service belong to Valve
Corporation; this project is not affiliated with or endorsed by Valve.

Skyrim Androidborn is a fork of
[ttom795/Skyrim_Android](https://github.com/ttom795/Skyrim_Android).
Third-party code keeps its own licenses: SDL2 (zlib) in
`android/app/jni/SDL2`, dxvk-native (zlib) in `android/app/jni/dxvk`. The
project's own additions are MIT-licensed; see [LICENSE](LICENSE).

### Credits and legal

The Elder Scrolls, Skyrim, Bethesda and all related names and assets belong to
their respective owners. This project is not affiliated with or endorsed by
them. Do not redistribute anything produced from the game or game files.

The released APK embeds the PE image generated from the maintainer's own copy
of the game, including the code section, whose jump tables the port reads as
data. It is meant to run a copy you own, not to replace one.

The original port and third-party code keep their own terms.

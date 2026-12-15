# DamnationX launcher

The standalone egui launcher sets up local assets and starts a separately built
DamnationX game executable. Building this crate does not build the C++ game or
the Toxoid host. Launcher distributions contain no owned game art or game archives.

## Native setup

Extract the launcher archive into a writable folder. Keep its `resources` folder
beside the executable when importer recipes are included.

1. Select the game executable under Launch options using Browse when needed. Discovery
   tries a neighboring `damnationx_host` (`damnationx_host.exe` on Windows), then
   legacy `devilutionx`. The chosen path is remembered, except that a launcher started
   from a different release folder (a new release, or a new Unrest launcher install) uses
   the game and importer beside it instead of ones remembered from the old folder.
   `--join GAME_ID` (64 lowercase hex digits, a public lobby game) opens the launcher
   ready to join that game: the next Play passes `damnationx://join/GAME_ID` to the game.
   Resume Save is off while a join is pending, and a start that fails keeps the join.
   The Unrest launcher uses it for its DamnationX lobby and for join links
   (`unrest://join/damnationx/GAME_ID`). `--play` starts the game at once with the
   saved options and opens no launcher window; the launcher stays in the
   background while the game runs (it also runs the Awaken companion) and quits
   with it. The window opens instead when setup needs attention, the asset check
   takes over 10 seconds, or the game does not start or exits with an error.
   Unrest passes it to a launcher that prints `unrest-contract direct-play-v1`,
   and opens this window for settings with `--page options`. Neither the launcher nor the game registers a
   URL scheme with the system; Unrest owns join links. The native host's renderer
   choices include 3D game (Toxoid) and Classic game; the legacy executable uses its own
   argument adapter.
   The 3D renderer is labeled **3D Resurrect Update**. Optional raytracing remains
   off by default and offers quality presets through Ultra on supported GPUs.
2. Select the folder containing your own `DIABDAT.MPQ` or `SPAWN.MPQ`. Base game
   readiness is separate from optional HD and D2R art readiness.
3. Choose the art setup you need below, then use Play. Readiness and worker errors
   are shown in the launcher so a missing conversion can be repaired there.

With the matching Toxoid host, **Resume Save** goes straight to the last
single-player character's saved game. If that slot has no saved game, it opens
the character list. **Play** opens the usual main menu.

### Companions

In a single-player campaign game, talk to Ogden at the tavern and choose **Hire a
companion**: a Warrior, a Rogue or a Sorcerer, at most two, at your level, for gold
that rises with your level. They level with you, keep their gear and come along
between levels and saves; one that falls waits for you in town. For Survivors,
select **3D game (Toxoid)** in **Launch options** and turn on **Bring companions to
Survivors**: a Rogue and a Sorcerer join every single-player hunt.

Hold Ctrl and click a monster to attack it, click the ground to move there and
hold that spot, or click your hero to have them guard you. Ctrl+right-click calls
them back to follow you. Orders go to the first companion until you Ctrl+click
the other, and back again. A ring marks each order where it was given, and the
top-left panel shows each companion's current order. Without Ctrl, clicks work
as usual.

**Companion AI** sets who plays them. **Awaken**, the default, lets Awaken decide
how they carry out your orders once it connects. Until then, whenever it stops, and
when Awaken is not installed, the built-in AI plays them. **Built-in** is the game's
own AI alone. The panel's **AI:**
line shows which one is playing.

Awaken installed through the Unrest launcher includes the companion programs. When
the Unrest launcher starts DamnationX, it passes the installed pilot's path in
`DX_AWAKEN_PILOT`, and with Companion AI set to Awaken this launcher runs
`awaken-dx-hireling --game` beside the game (with no console window on Windows).
The pilot's output goes to `awaken-pilot.log`, beside `game.log` in the launcher's
per-user folder. If the pilot exits while the game runs, it is started again a few
seconds later; it stops when the game exits or this launcher quits. Without `DX_AWAKEN_PILOT`, the game still
opens its companion bridge, and a pilot started by hand can attach (see
`awaken/docs/damnationx-companion.md` in the monorepo).

### Companion voice

With a voice-enabled `damnationx_host`, open **Launch options**, select **3D game
(Toxoid)**, and turn on **Enable companion voice (F4)**. Choose a recording device
from **Microphone**, then press Play. The launcher saves the choice. **System
default** follows the operating system's default recording device.

Use **Refresh microphones** after reconnecting a device. The game requires the
saved microphone name to identify exactly one connected input. If a saved
device disappears or the name becomes ambiguous, voice capture stops at an
error and you can choose another microphone.

In **Single Player**, hold F4 to speak. For “Rogue, attack here,” release the key
while pointing at the intended spot in the dungeon. The game uses the Toxoid
world pick from that input frame. Whisper runs locally with the packaged English
model.

### HD packs

In Asset library, choose an existing HD folder with Use folder…, or install a
local pack with Import ZIP… or Import folder….
The setup accepts the `hd` folder itself, a pack root containing `hd`, or one
archive wrapper directory. A base pack needs usable indexes and the image files
those indexes reference. Import a full base pack first; later Import ZIP or
Import folder actions merge additions into that managed pack. A 3D-only add-on
requires a usable base pack. Use folder selects an external pack; when you then
import an add-on, the launcher first copies that selected base into the managed
library and queues the addition. Your external source remains in place.

Existing HD libraries may contain local links in their root, indexes,
directories or images. Use folder reads and validates those references without
changing their sources. When a validated existing reference becomes the base for
an overlay, the launcher copies the resolved files into regular staging files
before merging the addition. New folder and ZIP imports reject links and unsafe
paths; reference compatibility does not relax those import checks.

Installation uses a managed per-user copy and validates the staged result before
publishing it. Selecting a folder does not grant permission to redistribute its art.
The Use HD art checkbox explicitly disables the pack when off, including an
installed pack that the game would otherwise discover automatically. D2R
Characters and World have separate controls.

### D2R assets

An **owned D2R installation** and a **converted D2R cache** are different inputs:

- The install is the local game directory. A Battle.net install contains
  `.build.info` and `Data/`; a Steam install (patch 3.2.0.1 and later) has no
  `.build.info` and keeps a static CASC store in `Data/`, described by
  `Data/.build.config`. Select it for Import from D2R; picking its `Data`
  folder also works. The launcher finds Steam installs through each library in
  Steam's `libraryfolders.vdf`. CrossOver/Wine installs can be used as local
  sources on macOS/Linux.
- The converted cache contains `glb/mapping.resolved.json`, `glb/env/`,
  `glb/ui/` and `glb/vfx/town_portal/`. Select either that cache parent or its
  `glb` directory to reuse a completed conversion.

The importer runs setup, model mapping, mapping resolution, environment
conversion, UI conversion and Town Portal resource conversion on a background
worker. The launcher checks these components separately and publishes the staged
`cache/glb` tree after its required manifests and referenced files are ready. Its
progress/log view and cancellation action are available during setup.

Conversion work, raw extracts and helper binaries are retained under
`d2r-models/.import-work` after an error or cancellation. Retry the import to
resume: completed models, environments, interface and portal phases are checked
against their manifests, file contents and relevant importer recipes, then reused.
A portal-only recipe fix does not reconvert models or environments. Interrupted
model files without complete sidecars are rebuilt individually.

Only a fully validated `glb` tree replaces the previous playable installation.
Selecting another owned installation or D2R build discards incompatible work;
recipe changes rebuild their affected phases. Clear D2R import also removes this
retained work. A working packaged or cached helper is reused.

Import from an owned installation uses the packaged Rust converter, its mapping recipes, and the native `d2rtool` archive helper. Releases include both executables, so no interpreter, package installation, compiler, or network download is required for conversion.

Asset paths and converted bytes stay in local user storage. A D2R import reads
the installation you select; no D2R account sign-in or game-data download occurs.

The converted resources are used by DamnationX's renderer. This does not run the
D2R renderer or its original particle simulation.

### D2R sound packs

Open **Sounds** and select **Import D2R sounds…** to read your owned D2R
installation. This separate action imports both the Classic and Remastered sound
packs through the game's native C++ importer. It does not need a D2R
graphics conversion. Both packs show their imported sample count and readiness.

Choose **Diablo (original)**, **Diablo II**, **D2R Classic**, or **D2R Remastered**
in the sound pack selector. A successful import selects Remastered; returning to
original audio disables the imported packs. The launcher keeps the native sound
option and enabled sound mods in sync for both the Toxoid and classic runtimes.

**Use folder…** picks a folder that already holds imported packs (`d2sounds`,
`d2r-sounds-classic` or `d2r-sounds-advanced`) and reads it in place: nothing is
copied into the sound library. While a folder is chosen, the launcher's own
imports are off and go to the sound library. The game's Options > Audio import
still writes into the chosen folder, replacing files of the same name; a cancelled
or failed import removes that pack's `manifest.ini`, so the pack reads as not
imported until it is imported again. **Use sound library** returns to the default.
The Diablo II pack is not a D2R asset, so the D2R switch in Library does not turn
it off.

The sound worker stages both packs outside the owned installation, validates
their completed manifests and audio containers, and holds the destination's
installation lock while publishing. A failure or cancellation preserves the
previous packs. Unrelated mods, saves, graphics caches and other launcher
settings remain in place. Imported bytes stay in the native game's existing
per-user `diasurgical/devilution/mods` directory.

For an unattended import without opening a window:

```sh
launcher --game /path/to/damnationx_host \
  --import-d2r-sounds "/path/to/Diablo II Resurrected" \
  --settings "/path/to/launcher/settings.json"
```

The command selects Remastered in the chosen settings file only after both packs
validate and publish. It preserves every other saved JSON value. While a sound folder
is chosen in that file, the command refuses to import (imports go to the sound library):
choose **Use sound library** in Sounds first. Use a current
game build with D2R sound import enabled; a missing archive or unsupported game
executable reports an error instead of marking the sound pack ready.

### Settings and managed storage

The launcher saves its native configuration as per-user JSON and migrates an old
adjacent `launcher-settings.txt` when present. `--settings PATH` selects a separate
configuration for a portable setup or test profile. `--game PATH` overrides the
game executable; `launcher [path/to/game]` is also accepted. `--help` prints usage.
`--page library`, `--page options`, and `--page sounds` select the initial native
page, including for recording the actual launcher without UI automation.

The game inherits this launcher's environment; only the `DX_*` companion
variables are set or removed. When the Unrest launcher starts DamnationX after the
player accepted its Terms of Service, `UNREST_TERMS_ACCEPTED` and
`UNREST_USAGE_INSTALL_ID` reach the game unchanged, and the game sends usage
statistics under those terms (`docs/privacy.md`).

Managed HD and D2R output locations follow the platform:

| Platform | HD pack | D2R cache parent |
| --- | --- | --- |
| Windows | `%LOCALAPPDATA%/damnationx/hd-combined/hd` | `%LOCALAPPDATA%/damnationx/d2r-models` |
| macOS | `~/Library/Application Support/damnationx/hd-combined/hd` | `~/Library/Application Support/damnationx/d2r-models` |
| Linux | `$XDG_DATA_HOME/damnationx/hd-combined/hd` | `$XDG_CACHE_HOME/damnationx/d2r-models` |

Linux defaults are `~/.local/share` and `~/.cache` when those XDG variables are
unset. Existing external packs/caches can be selected without moving them.
The importer recognizes `D2R_GAME_DIR`, `D2R_IMPORT_CACHE` and `D2RTOOL`; the
launcher passes the selected install, private work cache and optional helper to its
worker environment.

### Starting from the Unrest launcher

Players start DamnationX from the Unrest launcher, so that Unrest counts them. Two build
switches, off by default, turn this on together:

- the launcher's Cargo feature `require-unrest`
  (`cargo build --release --features require-unrest`);
- the game's CMake option `-DDAMNATION_REQUIRE_UNREST=ON` (the core that
  `damnationx_host` links, or the classic `devilutionx`).

The release scripts (`tools/release-tools/build-host-macos.sh`, `build-host-windows.ps1`
and `build-host-linux.sh`) turn both on; local builds leave them off. Turn them on or off
together: a launcher alone leaves the game startable directly, and a game alone refuses
every Play from a launcher without the feature, which passes no token. Each release
script sets both from one variable at its top, `require_unrest=ON` (`$RequireUnrest = "ON"`
on Windows), and passes the CMake option explicitly every time, because CI restores
CMake build folders and CMake remembers the option. **To roll back, set that variable to
`OFF` in all three scripts.** A Linux package-only run refuses binaries built with the
other setting. In a local build folder, switching back needs `-DDAMNATION_REQUIRE_UNREST=OFF`.

Unrest starts the launcher with `--unrest-launch=FILE`. The file holds
`{"v":1,"productId":"damnationx","nonce":"<32 lowercase hex>","createdAtMs":<unix ms>}`
and counts only if it exists, is at most 64 KiB of UTF-8, parses, `v` is 1, `productId`
is `damnationx`, `nonce` is 32 lowercase hex digits and it is 0 to 120 seconds old (5 seconds of clock skew allowed). The launcher then deletes it.
Play writes a fresh token in the same format to the temporary folder and passes it to
the game as `--unrest-launch=FILE`; the game checks it by the same rule before it opens
a window, and deletes it. Players can stay in the launcher as long as they like before
pressing Play. The token expires so that a desktop shortcut cannot skip Unrest; it keeps
player counts honest and is not copy protection.

Without a valid token, a build that requires Unrest says that DamnationX now starts
from the Unrest launcher and asks the player to install or update Unrest, offers a **Download Unrest** button
(`https://www.unrest.ai/download`) and quits. Debug builds, the browser and Android
builds, `--help`, headless and `--bot-*` runs, the launcher's unattended
`--import-d2r-sounds` and the game's tool commands never require it. Builds without the
switches accept `--unrest-launch` and delete a valid token, but require nothing and pass
no token on. `--help` prints `unrest-contract launch-token-v1` in every launcher that
takes the argument; older launchers exit on it as an unknown option.

## Build the launcher

Install Rust with Cargo and the platform's native build tools. The launcher is its
own Cargo workspace and has its own lockfile. The pinned egui/eframe dependencies
currently require Rust 1.95 or newer; repository commands also respect the root
`rust-toolchain.toml` when run from this checkout.

- Windows: the MSVC Rust toolchain and Visual Studio C++ Build Tools/Windows SDK.
- macOS: Xcode Command Line Tools.
- Linux: a C toolchain, `pkg-config`, and X11/Wayland/OpenGL development libraries.
  Native file dialogs use XDG Desktop Portal, so the running desktop session also
  needs an appropriate `xdg-desktop-portal` backend.

For Debian/Ubuntu, the CI dependency set is:

```sh
sudo apt-get install -y build-essential pkg-config libwayland-dev libxkbcommon-dev \
  libx11-dev libxi-dev libxcursor-dev libxrandr-dev libxinerama-dev \
  libxcb-render0-dev libxcb-shape0-dev libxcb-xfixes0-dev \
  libegl1-mesa-dev libgl1-mesa-dev libssl-dev
```

From the repository root:

```sh
cargo test --manifest-path tools/launcher/Cargo.toml --locked --all-targets
cargo build --manifest-path tools/launcher/Cargo.toml --locked --release
cargo run --manifest-path tools/launcher/Cargo.toml --locked --release
```

An explicit game and separate configuration can be supplied after Cargo's `--`:

```sh
cargo run --manifest-path tools/launcher/Cargo.toml --locked --release -- \
  --game /absolute/path/to/damnationx_host --settings /absolute/path/to/launcher.json
```

The native binary is `tools/launcher/target/release/launcher` (`launcher.exe` on
Windows), unless `CARGO_TARGET_DIR` or Cargo configuration selects another target
directory. Game builds are separate. The existing `tools/launcher/Makefile` also
builds the legacy macOS game and is not the cross-platform launcher build path.

## Browser frontend

The browser frontend retains display/settings controls and starts the browser
game through the embedding page's `launch.start(args)` integration. Its file
manager handles browser uploads. Native filesystem discovery, native process launch and desktop ZIP installation are unavailable in WebAssembly. Browser D2R conversion uses the Rust WebAssembly converter.

```sh
rustup target add wasm32-unknown-unknown
cargo check --manifest-path tools/launcher/Cargo.toml --locked --target wasm32-unknown-unknown
```

With Trunk installed, run `trunk build --release` from `tools/launcher`.
`Trunk.toml` writes the frontend to `build-webgpu/launcher` for the game page;
the launcher page alone does not provide the game-side `launch.start` function.

## Distribution archives

Release archives include the native converter, mapping recipes and archive helper. The Rust package tool updates `PACKAGE.json`, archive checksums and executable permissions when adding the converter.

The helper package requires its sibling `licenses` directory, carrying the exact
CascLib, bundled zlib and BitKnit2 notices included by the helper build. The
archive includes the project license. These are unsigned archives, without a
game executable or owned art. The private `trainer` feature is excluded from the
default build and CI artifacts.

## Verification boundaries

`.github/workflows/launcher.yml` defines independent native test/build/archive jobs
on Windows x64, macOS ARM64 and Linux x64, plus a wasm32 frontend check. Native
tests use synthetic archives and a real process/grandchild fixture for worker
cancellation. A four-phase Rust importer transaction test covers successful publication and failed conversion rollback. Owned-data qualification additionally checks the mapping, environment, interface and portal output against launcher readiness checks.
Set the manual workflow's `upload_artifacts` input to false for a validation-only
run: tests, builds, helper checks and packaging still run, without uploading the
archives to GitHub storage. Normal push/PR runs upload the resulting packages.

Local macOS checks have exercised library readiness, the native file picker,
game launch, live conversion progress and cancellation that retains the old cache.
Owned-archive conversion checks are separate from Windows/Linux CI.
The workflow definitions are not evidence that remote CI jobs have already run.

These jobs establish compilation and the covered automated setup behavior when
they pass.
They do not exercise a real desktop's file picker, an owned D2R archive, a GPU
driver or a game launch on every OS.

Packaging checks can be run without game data:

```sh
cargo test --manifest-path tools/d2r-packager/Cargo.toml --locked
```

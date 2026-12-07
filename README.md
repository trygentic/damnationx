# DamnationX

DamnationX is a build of [DevilutionX](https://github.com/diasurgical/devilutionX) with optional HD art, a native 3D runtime, an online lobby and sound packs imported from your own copy of Diablo II or Diablo II: Resurrected.

Install the desktop game with the [Unrest launcher](https://www.unrest.ai/download), or play the browser build at [damnationx.net](https://damnationx.net). You must supply your own Diablo game data.

## Beta 13

[Beta 13](https://github.com/trygentic/damnationx/releases/tag/v1.6.0-beta.13) lets you hire companions. Talk to Ogden in the tavern to hire a Warrior, Rogue or Sorcerer, up to two at a time. They follow you into the dungeon, fight, drink potions when hurt, and take orders with Ctrl+click. In multiplayer the host runs everyone's companions. Companion AI is set to Awaken by default: with the Awaken app installed from Unrest (a separate beta, under its own license, see [trygentic/awaken](https://github.com/trygentic/awaken)), Awaken drives the companions. Without it, or with the setting on Built-in, the game's built-in behaviour does.

From this release the desktop game starts from the Unrest launcher. The DamnationX launcher and the game check for a short-lived file that Unrest writes when you press Play there. Started any other way, they show a message with a link to the Unrest download and quit. The browser build is not affected.

The desktop HD view now draws the 3D hero, and Survivors Mode has fixes from playtests. The release notes list the rest.

The native game supports 3D, Classic and HD 2D rendering. Its Toxoid engine ships as compiled code with a license notice. This repository contains the game core and launcher; it does not contain the proprietary engine implementation.

The browser download uses a separate C++ WASM/WebGPU renderer. It supports local HD packs and D2R sound imports, but it does not run the native engine. The hosted site also offers a 3D mode, a browser build of the native engine that can convert D2R art from a locally selected install. Android remains on beta 7.

## Install the desktop game

1. Download Unrest from [unrest.ai/download](https://www.unrest.ai/download) and install it. You need Unrest 0.1.5 or later.
2. Open Unrest, accept its terms, and install DamnationX from the list of games.
3. Press Play in Unrest. The DamnationX launcher opens. Select your Diablo data folder, import any optional art or sound packs, then press Play.

Unrest keeps the game up to date. An update downloads only the parts of the files that changed.

| Platform | Requirements |
| --- | --- |
| Windows | 64-bit Windows 10 or later; Direct3D 12 or Vulkan GPU and driver |
| Linux x64 | Ubuntu 24.04 or compatible; glibc 2.39 or later; X11 or Wayland; Vulkan driver |
| Linux ARM64 | The same Linux requirements on 64-bit ARM hardware |
| macOS | Apple Silicon; macOS 26.2 or later |

The archives attached to a GitHub release are the files Unrest installs. Extracted by hand they will not start without Unrest.

The game sends usage statistics under the Unrest terms you accepted in the launcher. [docs/privacy.md](docs/privacy.md) lists what is sent.

Native ray tracing starts disabled. You can enable it on supported GPUs, select a hero model, or switch to Classic or HD 2D. Singleplayer pauses while the pause menu is open; multiplayer continues running.

## Supply your Diablo data

The downloads do not include Diablo's art, music or sounds. Choose the folder containing `DIABDAT.MPQ` from a copy you own:

- [GOG.com](https://www.gog.com/game/diablo) or Battle.net: find it in the installed game folder. The DevilutionX wiki also explains how to [extract the GOG installer](https://github.com/diasurgical/devilutionX/wiki/Extracting-MPQs-from-the-GoG-installer).
- Original CD: copy the file from the disc.
- Shareware: `SPAWN.MPQ` lets you play the shareware part of Diablo.

Your saves and settings are kept outside the installed game, so updates leave them alone.

## Optional art pack

HD art is optional. The HD art pack is a benefit for Patreon members; it is distributed separately and is not attached to GitHub releases or installed by Unrest. A compatible combined pack contains HD art, 3D props and character models. If you already have it, import the single archive; the game selects the installed models automatically. You can play with classic art without an HD pack.

In the desktop launcher, open Asset library, choose Import ZIP under HD art pack, and select the archive. Existing packs can be selected with Use folder. If installing by hand, preserve the archive's `hd/` folder structure.

The pack uses the existing WebP export, with PNG files where that export retains them. The archive includes the notices for its 3D content. It contains no D2R assets.

## Import Diablo II: Resurrected art

Use Import installed D2R in the desktop launcher and select your owned D2R installation from Battle.net or Steam. Converted models, environments, interface art and portal fields remain on your computer.

The desktop packages include the native importer and converter, so imports need no Python, CMake or compiler. The launcher finds Steam installs through Steam's library folders, and a Battle.net install can be selected directly. A failed or cancelled import keeps the previous playable assets and the completed conversion work for a retry.

D2R art is optional and independent of the HD pack. In a browser, only the 3D mode on damnationx.net can run this conversion.

## Play in a browser

At [damnationx.net](https://damnationx.net), choose your game files and press Play. Use Chrome or Edge with WebGPU enabled.

To host the browser download yourself:

1. Extract `DamnationX-1.6.0-beta.9-web.zip`.
2. Serve its folder over HTTP on localhost, or HTTPS on another host. Opening `index.html` directly from disk does not work.
3. Open the page in Chrome or Edge and select your own game data.

For a local server:

```sh
cd DamnationX-1.6.0-beta.9-web
python3 -m http.server 8000
```

Open `http://localhost:8000`. A web server must serve `.wasm` files as `application/wasm`. A copy you host yourself supports singleplayer; use the hosted site or desktop game for the configured online lobby.

## Diablo II sound packs

The desktop launcher imports both Classic and Remastered sound packs from an owned D2R installation. Select the imported pack under Sounds. The browser can import sounds from a locally selected game folder; use Chrome or Edge for D2R imports. Conversion runs locally and does not upload game files.

## Build the public game core

See [docs/building.md](docs/building.md). Native C++ WebGPU builds use `-DUSE_SDL3=ON -DDEVILUTIONX_WEBGPU=ON`; their first configure downloads and builds Dawn. The browser build has its own instructions. Building this repository produces the public C++ client and launcher, not the proprietary native runtime.

## Report a problem

Open an issue with your operating system, the Unrest and DamnationX versions, selected art and sound options, steps to reproduce, and the error text or launcher activity log. For targeting problems, include the rendering mode and whether D2R or HD art is enabled.

## License

DamnationX is based on DevilutionX and is distributed free for non-commercial use under the [Sustainable Use License](LICENSE.md). Individual art files and bundled libraries retain their own notices. Diablo and Diablo II: Resurrected are Blizzard Entertainment trademarks. This project is not affiliated with or endorsed by Blizzard Entertainment.

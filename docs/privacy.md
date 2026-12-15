# DamnationX privacy

Single-player saves and settings stay on your device or in your browser's local
storage. The public lobby needs some information to list games and connect
players. This page describes the DamnationX lobby; other DevilutionX network
providers have their own behavior.

## Public lobby

When you create or join a lobby game, the service receives your network address.
It stores the host's address (IPv6 is grouped by /64), lobby name, host hero
name, game version, mod identity, transport choice, and game status. It stores
join addresses and times with short-lived room tokens. These records support
game discovery, admission limits, and bans. Ended game records and join records
are deleted after 24 hours. Active bans remain until they expire or an operator
removes them.

Public games appear in the in-game list. Lobby Bot also posts their lobby name,
host hero name, player count, and join link to the configured Discord channel.
It edits the post when the game fills or ends and attempts to delete it about
five minutes after the game ends. Private games are not listed or posted.

## How players connect

Browser games use WebRTC by default. The lobby forwards connection setup
messages and uses a STUN server to find a direct path. Other players may learn
your public network address through that process, and the STUN provider receives
the address used to contact it. Game traffic then travels directly between
players. The lobby does not record gameplay, chat, or a player action log.

Hosts can choose the WebSocket relay instead. In that mode, game traffic passes
through the lobby service, which forwards packets without storing their
contents. Peers do not receive one another's network addresses from the relay.
The service does not currently offer a TURN fallback for WebRTC connections
that cannot connect directly.

## Usage statistics

When you start DamnationX from the Unrest launcher, usage statistics are covered
by the Unrest Terms of Service (https://www.unrest.ai/terms), which you accept
in Unrest before it starts the game, and cannot be switched off. The game does
not ask about them, and Settings > Network > Share Usage Statistics shows them
on and locked. The game uses the install ID that Unrest gives it, and does not
save that ID or your acceptance in its settings file.

Started any other way, including in the browser, statistics stay optional. The
first time you start the game, it asks whether to share anonymous usage
statistics. They stay off unless you say yes, and you can switch them on or off
at any time in Settings > Network > Share Usage Statistics. While they are off,
the game records nothing for them and makes no statistics requests. Starting the
game from Unrest does not change your choice for launches outside it.

While they are on, the game sends small batches to the lobby service, about
once a minute during play and once at start and exit. A batch contains:

- an install ID: when started from Unrest, the one Unrest gives the game;
  otherwise a random ID made on your device, not linked to an account, hero or
  hardware;
- the game version, the code base it is built on, and the platform (Windows,
  macOS, Linux, browser and so on);
- whether the batch is sent under the Unrest Terms of Service or because you
  said yes (`consent`);
- when the game starts, when each play session starts and ends, and a
  once-a-minute heartbeat during play;
- the game mode (campaign or Survivors) and whether the game is cooperative;
- whether the Awaken AI companion is on, and when it is switched on or off;
- your graphics, when each play session starts and again when any of it
  changes during play (a change is sent once it has held for 5 seconds). Field
  names are in brackets:
  - whether the game runs as the classic game or in the 3D host (`runtime`),
    and the renderer: classic 2D, HD 2D or 3D (`renderer`);
  - whether HD graphics are on (`hdGraphics`), and whether the 3D Warrior,
    Rogue and Sorcerer models are in use (`warrior3d`, `rogue3d`,
    `sorcerer3d`);
  - whether an HD pack is in use (`hdPack`) and the version its 3D manifest
    names, if any (`hdPackVersion`);
  - which art imported from your own Diablo II: Resurrected is in use:
    environment, interface, town portal and character models
    (`d2rEnvironment`, `d2rUi`, `d2rPortal`, `d2rModels`), and its sound pack:
    off, classic or remastered (`d2rSounds`);
  - the window size (`windowWidth`, `windowHeight`), the size it is drawn at in
    pixels (`drawableWidth`, `drawableHeight`), the display's resolution and
    refresh rate (`displayWidth`, `displayHeight`, `refreshHz`), and whether
    the game is fullscreen (`fullscreen`);
  - the frame limit (`frameLimit`), upscaling (`upscale`), 3D render scale
    (`renderScale`), integer scaling (`integerScaling`), fit to screen
    (`fitToScreen`) and ray tracing (`rayTracing`) settings, each one of a
    fixed set of values;
  - the graphics API (`gpuApi`), the GPU's maker (`gpuVendor`), and the GPU's
    name and driver version as the driver reports them (`gpuName`,
    `gpuDriver`), at most 64 letters, digits, spaces and `._()+/-` each.

Statistics contain no hero or player names, chat, text you type or gameplay
recordings. The lobby uses your network address in memory to limit request
rates and does not store it with statistics. We use statistics to find and fix
bugs. They are deleted after 400 days.

Outside Unrest, switching statistics off stops further sending. To delete what
was already sent, email privacy@trygentic.ai with the install ID. We delete
every statistic with that ID. For a game started from Unrest, that is the
install ID Unrest gave the game, which is not in `diablo.ini`. For a game
started any other way, it is the `Usage Install Id` from the Network section of
your settings file (`diablo.ini`); deleting that file, or your browser's site
data, makes a new ID. If you play through a lobby server someone else runs, ask
its operator instead.

For deletion requests about lobby records, email privacy@trygentic.ai. For
questions, email that address or ask in the Discord at
https://discord.gg/trygentic. Removing local saves and settings is done
through your device or browser storage controls.

## Crash reports

Release builds of the game and of its own launcher send crash and error reports
to Sentry, a crash reporting service in the United States, so we can find and
fix bugs. They send them only when the Unrest launcher started them after you
accepted the Unrest Terms of Service, which list crash reports (version 2 and
later). Started any other way, including in the browser, they never send one.
`DAMNATIONX_CRASH_REPORTS=0` in the game's environment turns them off.

A report contains:

- the error, or the crash with the code that was running (a stack trace);
- the release, the operating system, the processor type and the device model;
- from the game, the graphics card's model, its driver version and the
  graphics API the game draws with;
- on macOS and Windows, when the game itself crashes, a minidump: a copy of part
  of the game's memory at that moment. It can hold file paths on your computer,
  which may contain your user name, and other data the game had in memory;
- the time of the crash.

A report contains no install ID, account, computer name or network address, and
your home folder reads `~` wherever it appears in the report's text (not inside
a minidump). Sentry sees your network address when a report arrives and does
not store it. Sentry deletes reports after at most 90 days. Linux builds send
errors and panics only, never a minidump.

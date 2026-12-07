/**
 * @file awaken_bridge.hpp
 *
 * The companions' bridge to Awaken, in release builds. It exists so Awaken can decide how the single-player
 * companions carry out their orders. It never touches the player's own hero, inventory, shops, stats, saves or menus.
 *
 * It opens only when the player picks Awaken for companion AI in the launcher (DX_COMPANION_AI=awaken). The companions
 * are the ones hired at the tavern in the campaign, or Survivors' pair when its launcher toggle brings them
 * (DX_AWAKEN_SOLO_PARTY=1); with no companion in the game every request answers that the party is inactive.
 * It listens on 127.0.0.1 only, port DX_AWAKEN_BRIDGE_PORT or 8794, and serves one client; a new connection replaces
 * the old one.
 *
 * One request per line, one JSON reply per line. The lines are the debug bridge's party commands, nothing else:
 *   party state                                   -> `protocol` (AwakenPartyProtocol), the companions (order, serial,
 *                                                    who decides, step menu, why the last step ended), the player's
 *                                                    position and health, and the monsters near the party
 *   party order SLOT attack ID|move X Y|guard|follow|hold -> the same orders a Ctrl+click gives
 *   party SLOT SERIAL walk X Y|engage ID|stand    -> Awaken's step for that order's serial (a stale serial is refused)
 * Targets and tiles must be within 20 tiles of the player or a companion: the monsters `party state` lists and the
 * steps its menus offer. Anything else is refused. A menu offers only steps the companion can carry out (a tile it has
 * a path to, an enemy it has a clear shot at and the mana to fire at), and a step from the latest menu is accepted for
 * three seconds even if the world moved on; any other step must pass the same checks.
 *
 * The built-in rules keep driving the companions whenever Awaken is not connected, stops answering (a step lasts
 * three seconds unless renewed) or sends something invalid. Polling never blocks. It answers up to 16 lines a frame and
 * drops a client that sends a line over 4 KiB, leaves over 64 KiB of requests unanswered or 1 MiB of replies unread.
 */
#pragma once

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

// Desktop builds with networking. Elsewhere the companions always use the built-in rules.
#if !defined(NONET) && !defined(DISABLE_TCP) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) \
    && (defined(_WIN32) || (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__))
#define DAMNATION_AWAKEN_BRIDGE 1
#endif

namespace devilution::awaken_bridge {

#ifdef DAMNATION_AWAKEN_BRIDGE
/** @brief Accept a client and answer its requests. Call once per frame, in menus and in game. */
void Poll();
/** @brief The player picked Awaken for companion AI, so the bridge is open. */
bool Chosen();
/** @brief Awaken is connected and asked something in the last three seconds. */
bool Connected();
#else
inline void Poll() { }
inline bool Chosen() { return false; }
inline bool Connected() { return false; }
#endif

} // namespace devilution::awaken_bridge

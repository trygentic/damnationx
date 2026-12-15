#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "engine/point.hpp"
#include "tables/playerdat.hpp"

namespace devilution {
struct Player;
struct Surface;

// Focus is "attack this enemy". Move goes to a tile and holds it, still shooting what comes in range. Guard stays
// beside the hero, shoots threats to the hero and steps between the hero and an enemy it cannot shoot.
enum class PartyOrder { Follow, Aim, Hold, Fire, Focus, Move, Guard };

struct PartyCommand {
	PartyOrder order;
	std::string_view phrase;
	std::string_view label;
	std::string_view wire;
};

inline constexpr std::array SoloPartyCommands {
	PartyCommand { PartyOrder::Follow, "follow me", "Follow me", "follow" },
	PartyCommand { PartyOrder::Aim, "get a clear shot", "Get a clear shot", "aim" },
	PartyCommand { PartyOrder::Hold, "hold", "Hold", "hold" },
	PartyCommand { PartyOrder::Fire, "take the shot", "Take the shot", "fire" },
	PartyCommand { PartyOrder::Guard, "guard me", "Guard me", "guard" },
};

/**
 * The version of `party state` and the steps the bridges accept, reported as `protocol`. Awaken refuses a game whose
 * version differs from its own. 2: menus offer only steps the companion can carry out, a step from the latest menu is
 * accepted, and each step says why it ended (`step.ended`). 3: each companion reports its `name`, `class`, `maxhp` and
 * `reflex`; a survival reflex (drink, retreat, recover) preempts the order and any step (`decidedBy` "reflex", a step ends
 * "reflex", a step sent meanwhile is refused); menus add `retreat`, `strike` (melee `engage`) and a melee `approach`, and
 * offer `regroup` to a hurt companion under any order but move. 4: the order number is called `serial`. Protocol 5 (still reported as 4 until it is final): `tick`, `tps`, `level`, `setLevel` and `view`
 * ("team") at the top level; each companion's belt `potions` and `manaPotions`; each step's `startTick` and `endTick`
 * (game ticks; no `endTick` while it runs).
 */
inline constexpr int AwakenPartyProtocol = 4;

/** Places the companions beside the hero after a level load: hired ones in the campaign, the toggle's pair in Survivors. */
void SpawnAwakenSoloParty();
/**
 * Whether companions are in the game: in the campaign, while one is hired; in Survivors, when the launcher toggle
 * (DX_AWAKEN_SOLO_PARTY) brought them, decided once per game.
 */
bool AwakenSoloPartyAvailable();

/**
 * Hired companions (hirelings.inc). In a single-player campaign game the party slots, Players[1] and Players[2], are
 * always there and empty until the hero hires someone at Ogden's tavern. A hired companion is stored with the hero
 * (the hero's save archive, entry "hirelings"), keeps its level, stats and gear, levels with the hero, and when it falls
 * waits for the hero in town. Survivors keeps the launcher toggle and fresh companions instead.
 */
enum class HireResult : uint8_t {
	Hired,
	/** Hiring happens in town, in a single-player campaign game. */
	Unavailable,
	/** Two companions are hired already. */
	PartyFull,
	/** One of this class is hired already. */
	AlreadyHired,
	NotEnoughGold,
};
/** Whether the campaign's hirelings fill the party slots: a single-player campaign game. */
bool HirelingsEnabled();
/** The classes Ogden hires out. */
inline constexpr std::array<HeroClass, 3> HirelingClasses { HeroClass::Warrior, HeroClass::Rogue, HeroClass::Sorcerer };
/** Ogden's price for a companion today. Its level is the owner's. */
int HirelingPrice(const Player &owner);
/** The party slot (1 or 2) a hired companion of `heroClass` fills, or 0. */
int HiredSlot(HeroClass heroClass);
/** Whether a companion is hired in `slot` (1 or 2). */
bool IsHired(int slot);
/** Whether the companion hired in `slot` has fallen. It waits for the hero the next time the hero is in town. */
bool IsHirelingDown(int slot);
/**
 * The one way to hire: `owner` pays Ogden's price and a companion of `heroClass` joins at the owner's level, with gear
 * for its class and potions, beside the owner. Multiplayer can carry this as a host command.
 */
HireResult HireCompanion(Player &owner, HeroClass heroClass);
/** The one way to dismiss: the companion in `slot` leaves `owner`'s party. Nothing is refunded. */
bool DismissCompanion(Player &owner, int slot);
/** The owner gained a level: every companion hired by `owner` gains it too and spends its stat points by class. */
void HirelingsFollowOwnerLevel(const Player &owner);
/** A new game: nobody is hired until the hero's save says otherwise (RestoreHireling). */
void ClearHirelings();
/** Loading the hero: Players[slot] was unpacked from the save's hirelings entry. */
void RestoreHireling(int slot, bool down);
/** Hands the hiring and party code to multiplayer hirelings (async_hirelings.h). Called once the network is up. */
void RegisterHirelingNetHooks();
bool IsAwakenSoloCompanion(const Player &actor);
bool AwakenSoloListening();
void SetAwakenSoloNativeListening(bool listening);
void ResetAwakenSoloPartyAddressee();
bool OpenAwakenSoloPartyDialog(const Player *actor);
/** The companion whose dialog is open (OpenAwakenSoloPartyDialog): a party slot, or a multiplayer hireling's slot. */
int AwakenSoloPartyDialogSlot();
/**
 * The one order path. Click, voice, chat, the companion dialog and the bridge all end here. `focus` is the enemy to
 * attack (Focus, Aim), `tile` the place to hold (Move). Each order gets a serial. While that serial is current, Awaken may
 * choose how the companion carries it out (bridge `party SLOT SERIAL walk|engage|stand`); otherwise, and whenever
 * Awaken's choice finishes or goes stale, the authored rule drives the companion.
 * An order never changes which companion Ctrl+clicks go to; only Ctrl+clicking a companion does (AwakenSoloPartyClick).
 * `announce` posts the chat line that acknowledges the player's order. Orders a program sends (the bridges) do not.
 */
bool IssueAwakenSoloPartyOrder(int slot, PartyOrder order, int focus = -1, std::optional<Point> tile = std::nullopt, bool announce = true);
/**
 * Ctrl+left click: attack the enemy under the cursor, guard when on or next to the hero, give orders to the companion
 * under the cursor (the Rogue until then), otherwise move there and hold. Ctrl+right click: follow. False when it is not a
 * companion order.
 */
bool AwakenSoloPartyClick(bool rightButton);
/** Order acknowledgement marks in the world and each companion's current order, drawn into the UI layer. */
void DrawAwakenSoloParty(const Surface &out);
/** Every party command, for the debug bridge: also free-text orders, listening pulses and the smoke fixtures. */
std::string AwakenSoloPartyBridge(std::string_view command);
/**
 * The Awaken companion bridge's whole surface (awaken_bridge.hpp): `state`, `order SLOT ...` and the step
 * `SLOT SERIAL ...`, with targets and tiles near the party. Everything else is refused.
 */
std::string AwakenSoloPartyCompanionRequest(std::string_view command);
/** Awaken went away: every companion goes back to the built-in rules now rather than when its step runs out. */
void ReleaseAwakenSoloPartySteps();
#ifdef DAMNATION_DEBUG_BRIDGE
/**
 * Debug bridge only, for tests and measurements (`party debug-...`): make a companion a given class at a given character
 * level with plain gear and belt potions, level the hero the same way, warp to a dungeon level, open every door on it,
 * set a party member's life (`debug-life`), and read or reset what each party member did (`debug-tally`). Not on the
 * Awaken companion bridge.
 */
std::string AwakenSoloPartyDebug(std::string_view command);
/** Measurement: a party member hit a monster for `damage` (1/64 life), and whether that killed it. */
void TallyAwakenSoloPartyHit(const Player &member, int damage, bool killed);
/** Measurement: a companion drank a potion. */
void TallyAwakenSoloPartyDrink(const Player &member);
/**
 * Debug bridge only, on the host of a multiplayer room (`mphireling intents|life|tally`): each seated hireling's order,
 * action, reflex, life, belt healing potions and what it did; set a hireling's life; reset what they did.
 */
std::string AwakenNetHirelingsDebug(std::string_view command);
#endif
std::string AwakenSoloPartyVoiceCommand(std::string_view transcript, int cursorX, int cursorY);
void SendAwakenSoloPartyChat(std::string_view text);
}

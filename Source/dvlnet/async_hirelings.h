#pragma once

/**
 * @file async_hirelings.h
 *
 * Hirelings in asynchronous multiplayer rooms: Player records the authority simulates in free player slots, replicated
 * to clients in the world snapshot (see dvlnet/host_actors.hpp for the slot rules and docs/design/multiplayer-hirelings.md).
 *
 * The single-player hireling code fills in AsyncHirelingHooks; the tavern dialog calls AsyncNetRequestHire and the party
 * orders call AsyncNetRequestHirelingOrder. Everything else here is wiring for async_runtime.cpp and multi.cpp.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dvlnet/host_actors.hpp"
#include "engine/point.hpp"

namespace devilution {

struct Player;
enum class HeroClass : uint8_t;

/**
 * What the game supplies (hirelings.inc, RegisterHirelingNetHooks). Every hook runs on the authority only, inside the
 * simulation tick. Without `hire` and `hireCost` every hire is refused; without `order` every order is.
 */
struct AsyncHirelingHooks {
	/** Gold `owner` pays for a `heroClass` hireling. */
	int (*hireCost)(const Player &owner, HeroClass heroClass) = nullptr;
	/**
	 * Fill `actor`, an inactive record in the slot the hireling will take, as `owner`'s new hireling: class, name,
	 * level, stats and gear. Do not take gold, place it or set plractive; the netcode does that after this returns true.
	 * Return false to refuse.
	 */
	bool (*hire)(const Player &owner, Player &actor, HeroClass heroClass) = nullptr;
	/** `actor` is about to leave the party: dismissed, its owner left, or the room closed. */
	void (*dismiss)(const Player &owner, Player &actor) = nullptr;
	/** Apply an order its owner gave. `target` is a monster id or -1; `tile` matters for Move. Return false to refuse. */
	bool (*order)(const Player &owner, Player &actor, net::async::HirelingOrder order, int target, Point tile) = nullptr;
	/** Drive one seated hireling for this tick: DrivePartyActor's multiplayer counterpart. */
	void (*drive)(Player &actor, const net::async::HostActor &entry) = nullptr;
	/**
	 * Bring `actor` up to its owner: the owner's level, and when `inTown` back on its feet with its gear mended and
	 * its belt full. Called on every arrival in town, when the owner gains a level, and when it returns from the bench.
	 */
	void (*catchUp)(const Player &owner, Player &actor, bool inTown) = nullptr;
};
void SetAsyncHirelingHooks(const AsyncHirelingHooks &hooks);

enum class HirelingRoom : uint8_t {
	SinglePlayer,
	/** Host-authoritative campaign room (protocol 0xA7): hirelings work. */
	Asynchronous,
	/** An older lockstep room: every peer simulates every player, so a host-driven actor would diverge. */
	LegacyLockstep,
	/** Survivors keeps per-peer gear ledgers; hirelings are not supported there yet. */
	Survivors,
};
HirelingRoom AsyncNetHirelingRoom();
/** The line the game shows when hirelings are not available in this kind of room. */
std::string_view AsyncNetHirelingUnavailableText(HirelingRoom room);
/** In a multiplayer room without hirelings (legacy lockstep, Survivors): shows why and returns true. */
bool AsyncNetRefuseHirelingsHere();

/**
 * Ask the authority to hire, dismiss or order. Each is an ordered, exactly-once input that the authority validates (gold
 * and tavern for a hire, the owner for the rest) and answers on HirelingChannel. Returns the request id, 0 when it was
 * not sent; in a room without hirelings it shows AsyncNetHirelingUnavailableText and returns 0.
 */
uint32_t AsyncNetRequestHire(HeroClass heroClass);
uint32_t AsyncNetRequestDismiss(uint8_t slot);
uint32_t AsyncNetRequestHirelingOrder(uint8_t slot, net::async::HirelingOrder order, int target = -1, Point tile = {});

/** Every hireling in the room, seated and benched: the authority's table, or the replica a client received. */
std::span<const net::async::HostActor> AsyncNetHostActors();
/** Whether a host actor (rather than a human peer) holds `slot`. */
bool AsyncNetIsHostActorSlot(uint8_t slot);
bool AsyncNetIsHostActor(const Player &player);

/** Authority only: seat a plain host-driven actor for `owner` without the tavern or gold checks. QA fixtures and tests. */
uint32_t AsyncNetClaimHostActor(uint8_t owner, HeroClass heroClass);
/** Authority only: remove an actor by id. */
bool AsyncNetReleaseHostActor(uint32_t id);

/** Authority: `owner` gained a level, and so do its hirelings (HirelingsFollowOwnerLevel's multiplayer side). */
void AsyncNetHirelingOwnerLevelled(const Player &owner);
/** Authority: who earns a kill `hit` (a bit per player slot) tagged. A hireling's bit becomes its owner's. */
uint8_t AsyncNetHirelingCredit(uint8_t hit);

// Implemented in async_runtime.cpp: queue an encoded request as an ordered input.
bool AsyncNetQueueHirelingRequest(std::span<const std::byte> request);

// Wiring for async_runtime.cpp.
void AsyncHirelingsReset();
/** Authority: bump actors from slots humans took, return benched ones, drop orphans, drive seated ones. */
void AsyncHirelingsBeforeTick();
void AsyncHirelingsApplyRequest(Player &requester, std::span<const std::byte> payload);
/** Client: the replica from a snapshot. Returns, per slot, whether its Player record must be rebuilt from the snapshot. */
std::array<bool, net::async::MaxPeers> AsyncHirelingsInstall(std::span<const net::async::HostActor> actors);

// Wiring for multi.cpp.
/** A human's player info arrived for `slot`: whatever actor holds it gets out of the way first. */
void AsyncNetHostActorYieldSlot(uint8_t slot);
/** A human left: their hirelings leave too. */
void AsyncNetHostActorsOwnerLeft(uint8_t slot);

#ifdef DAMNATION_DEBUG_BRIDGE
/** Debug bridge `mphireling ...` commands. */
std::string AsyncHirelingsBridge(std::string_view command);
#endif

} // namespace devilution

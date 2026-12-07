#pragma once

/**
 * @file host_actors.hpp
 *
 * Host-simulated actors (hirelings) in asynchronous multiplayer rooms, free of game state so it can be unit tested.
 *
 * A host actor is a Player record that the authority (player 0) simulates in a player slot no network peer holds.
 * Every actor has an owner, the peer slot of the human who hired it. Only the owner may order or dismiss it.
 *
 * Slot rules:
 * - An actor takes the highest slot that holds neither a human nor another actor. The network layer gives a joining
 *   human the lowest slot without a connection (tcp_server::NextFree, base_protocol::handle_join_request), so humans
 *   and actors fill the slots from opposite ends and a join bumps an actor only when no lower slot is free.
 * - A human always wins a slot. The actor there moves to another free slot, or, when there is none, waits on the bench
 *   (back at the tavern, off the map) until a slot frees. Benched actors return oldest first.
 * - An actor leaves with its owner.
 *
 * Requests (hire, dismiss, order) travel as ordered, exactly-once inputs, like store purchases, and the authority
 * validates them. Replies and notices travel back on the reliable extension channel HirelingChannel.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "dvlnet/async_session.h"

namespace devilution::net::async {

/** Reliable extension channel for hireling replies and notices (5 is Survivors co-op, 255 the version hello). */
inline constexpr uint8_t HirelingChannel = 6;
/** First byte of an ordered input that carries a hireling request (0xF0 to 0xF5 are taken in async_runtime.cpp). */
inline constexpr uint8_t HirelingIntent = 0xF6;
inline constexpr uint8_t NoSlot = 0xFF;
inline constexpr size_t MaxHostActors = 8;
inline constexpr size_t MaxActorsPerOwner = 2;
/** Warrior, Rogue and Sorcerer: the HeroClass values 0 to 2. */
inline constexpr uint8_t HirelingClassCount = 3;

/** The orders a companion takes. Same values as PartyOrder in solo_party.h. */
enum class HirelingOrder : uint8_t {
	Follow,
	Aim,
	Hold,
	Fire,
	Focus,
	Move,
	Guard,
};
inline constexpr uint8_t HirelingOrderCount = 7;

enum class HirelingOp : uint8_t {
	Hire = 1,
	Dismiss = 2,
	Order = 3,
};

enum class HirelingResult : uint8_t {
	Accepted,
	Malformed,
	/** Not an asynchronous campaign room: legacy lockstep, Survivors, or single player. */
	Unavailable,
	NotOwner,
	NoSuchActor,
	NotEnoughGold,
	OwnerLimit,
	RoomFull,
	NoFreeSlot,
	NotAtTavern,
	BadClass,
	BadOrder,
	/** The hire or order hook refused it. */
	Refused,
	OwnerDead,
	/** The owner has a hireling of that class already: orders and the overlay address hirelings by class. */
	AlreadyHired,
};

/** Something that happened to an owner's hireling without a request of theirs. */
enum class HirelingNotice : uint8_t {
	/** A joining human took its slot and no other slot was free: it waits at the tavern. */
	Benched = 1,
	/** It came back from the tavern into a free slot. */
	Rejoined = 2,
	/** A joining human took its slot and it moved to another free slot. */
	Moved = 3,
};

struct HostActor {
	uint32_t id = 0;
	uint8_t owner = NoSlot;
	/** The Players[] slot it is simulated in, NoSlot while benched. */
	uint8_t slot = NoSlot;
	uint8_t heroClass = 0;
	uint8_t order = static_cast<uint8_t>(HirelingOrder::Follow);
	/** Changes every time it takes a slot, so a client knows to rebuild that slot's Player record. */
	uint32_t generation = 0;
	int32_t target = -1;
	uint8_t x = 0;
	uint8_t y = 0;

	[[nodiscard]] bool seated() const { return slot != NoSlot; }
	bool operator==(const HostActor &) const = default;
};

struct HirelingRequest {
	HirelingOp op = HirelingOp::Order;
	uint32_t requestId = 0;
	/** Hire: the HeroClass. */
	uint8_t heroClass = 0;
	/** Dismiss and Order: the actor's slot. */
	uint8_t slot = NoSlot;
	HirelingOrder order = HirelingOrder::Follow;
	int32_t target = -1;
	uint8_t x = 0;
	uint8_t y = 0;
	bool operator==(const HirelingRequest &) const = default;
};
/** HirelingIntent, then op, class, slot, order, x, y and 32-bit request id and target, little endian. */
inline constexpr size_t HirelingRequestBytes = 15;
std::array<std::byte, HirelingRequestBytes> EncodeHirelingRequest(const HirelingRequest &request);
std::optional<HirelingRequest> DecodeHirelingRequest(std::span<const std::byte> payload);

enum class HirelingEventKind : uint8_t {
	Reply = 1,
	Notice = 2,
};
struct HirelingEvent {
	/** The peer slot it is for: the requester for a reply, the owner for a notice. */
	uint8_t peer = NoSlot;
	HirelingEventKind kind = HirelingEventKind::Reply;
	/** Reply: the HirelingOp. Notice: the HirelingNotice. */
	uint8_t what = 0;
	HirelingResult result = HirelingResult::Accepted;
	uint32_t requestId = 0;
	uint32_t actorId = 0;
	uint8_t slot = NoSlot;
	uint8_t heroClass = 0;
	bool operator==(const HirelingEvent &) const = default;
};
inline constexpr size_t HirelingEventBytes = 15;
std::array<std::byte, HirelingEventBytes> EncodeHirelingEvent(const HirelingEvent &event);
std::optional<HirelingEvent> DecodeHirelingEvent(std::span<const std::byte> payload);

/** A bit per slot that a human holds, by connection or as an active player. Slot 0, the host, is always human. */
using SlotMask = uint8_t;

/** The authority's table of host actors, seated and benched. */
class HostActorTable {
public:
	struct Move {
		uint32_t id;
		uint8_t from;
		/** NoSlot: benched. */
		uint8_t to;
		bool operator==(const Move &) const = default;
	};

	void Clear();
	[[nodiscard]] std::span<const HostActor> Actors() const { return actors_; }
	[[nodiscard]] const HostActor *Seated(uint8_t slot) const;
	[[nodiscard]] const HostActor *Find(uint32_t id) const;
	[[nodiscard]] size_t CountOwnedBy(uint8_t owner) const;
	/** The highest slot above 0 that holds no human and no seated actor, NoSlot when there is none. */
	[[nodiscard]] uint8_t FreeSlot(SlotMask humans) const;

	/** Checks a hire before anything is spent. `cost` is the price; `atTavern` whether the owner stands at Ogden's. */
	[[nodiscard]] HirelingResult CheckHire(uint8_t owner, uint8_t heroClass, SlotMask humans, int gold, int cost, bool atTavern) const;
	/** Checks a dismiss or an order from `peer` for the actor in `slot`. */
	[[nodiscard]] HirelingResult CheckOwner(uint8_t peer, uint8_t slot) const;
	/** Kill credit: every seated actor's bit in `hit` becomes its owner's, so the owner gains what its hireling earned. */
	[[nodiscard]] SlotMask CreditMask(SlotMask hit) const;

	/** Seats a new actor in `slot` (from FreeSlot). Returns its id, 0 when the table is full or the slot is taken. */
	uint32_t Add(uint8_t owner, uint8_t heroClass, uint8_t slot);
	/** Removes an actor. Returns the slot it held (NoSlot when benched or unknown). */
	uint8_t Remove(uint32_t id);
	/** Removes every actor `owner` has. */
	std::vector<HostActor> RemoveOwnedBy(uint8_t owner);
	/** A human took `slot` (it must be in `humans`). The actor there moves to another free slot or to the bench. */
	std::optional<Move> Yield(uint8_t slot, SlotMask humans);
	/** Seats benched actors, oldest first, while slots are free. */
	std::vector<Move> Reseat(SlotMask humans);
	bool SetOrder(uint8_t slot, HirelingOrder order, int32_t target, uint8_t x, uint8_t y);

	/** Replaces the table with a replica from the authority; false (and unchanged) when it is malformed. */
	bool Assign(std::span<const HostActor> actors);
	/** Whether `actors` could have come from an authority table: bounded, unique ids and seats, valid fields. */
	static bool Valid(std::span<const HostActor> actors);

private:
	HostActor *FindMutable(uint32_t id);
	std::vector<HostActor> actors_;
	uint32_t nextId_ = 1;
	uint32_t nextGeneration_ = 1;
};

} // namespace devilution::net::async

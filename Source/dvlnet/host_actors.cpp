#include "dvlnet/host_actors.hpp"

#include <algorithm>

namespace devilution::net::async {
namespace {
void Put32(std::byte *out, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		out[i] = static_cast<std::byte>((value >> (8 * i)) & 255);
}

uint32_t Get32(std::span<const std::byte> in, size_t offset)
{
	uint32_t value = 0;
	for (unsigned i = 0; i < 4; ++i)
		value |= std::to_integer<uint32_t>(in[offset + i]) << (8 * i);
	return value;
}

uint8_t Get8(std::span<const std::byte> in, size_t offset) { return std::to_integer<uint8_t>(in[offset]); }

bool HumanIn(SlotMask humans, uint8_t slot) { return slot < MaxPeers && (humans & (1U << slot)) != 0; }
} // namespace

std::array<std::byte, HirelingRequestBytes> EncodeHirelingRequest(const HirelingRequest &request)
{
	std::array<std::byte, HirelingRequestBytes> out {};
	out[0] = static_cast<std::byte>(HirelingIntent);
	out[1] = static_cast<std::byte>(request.op);
	out[2] = static_cast<std::byte>(request.heroClass);
	out[3] = static_cast<std::byte>(request.slot);
	out[4] = static_cast<std::byte>(request.order);
	out[5] = static_cast<std::byte>(request.x);
	out[6] = static_cast<std::byte>(request.y);
	Put32(&out[7], request.requestId);
	Put32(&out[11], static_cast<uint32_t>(request.target));
	return out;
}

std::optional<HirelingRequest> DecodeHirelingRequest(std::span<const std::byte> payload)
{
	if (payload.size() != HirelingRequestBytes || Get8(payload, 0) != HirelingIntent)
		return std::nullopt;
	HirelingRequest request;
	const uint8_t op = Get8(payload, 1);
	if (op < static_cast<uint8_t>(HirelingOp::Hire) || op > static_cast<uint8_t>(HirelingOp::Order))
		return std::nullopt;
	request.op = static_cast<HirelingOp>(op);
	request.heroClass = Get8(payload, 2);
	request.slot = Get8(payload, 3);
	const uint8_t order = Get8(payload, 4);
	if (order >= HirelingOrderCount)
		return std::nullopt;
	request.order = static_cast<HirelingOrder>(order);
	request.x = Get8(payload, 5);
	request.y = Get8(payload, 6);
	request.requestId = Get32(payload, 7);
	request.target = static_cast<int32_t>(Get32(payload, 11));
	return request;
}

std::array<std::byte, HirelingEventBytes> EncodeHirelingEvent(const HirelingEvent &event)
{
	std::array<std::byte, HirelingEventBytes> out {};
	out[0] = static_cast<std::byte>(1); // format version
	out[1] = static_cast<std::byte>(event.peer);
	out[2] = static_cast<std::byte>(event.kind);
	out[3] = static_cast<std::byte>(event.what);
	out[4] = static_cast<std::byte>(event.result);
	Put32(&out[5], event.requestId);
	Put32(&out[9], event.actorId);
	out[13] = static_cast<std::byte>(event.slot);
	out[14] = static_cast<std::byte>(event.heroClass);
	return out;
}

std::optional<HirelingEvent> DecodeHirelingEvent(std::span<const std::byte> payload)
{
	if (payload.size() != HirelingEventBytes || Get8(payload, 0) != 1)
		return std::nullopt;
	HirelingEvent event;
	event.peer = Get8(payload, 1);
	const uint8_t kind = Get8(payload, 2);
	if (kind != static_cast<uint8_t>(HirelingEventKind::Reply) && kind != static_cast<uint8_t>(HirelingEventKind::Notice))
		return std::nullopt;
	event.kind = static_cast<HirelingEventKind>(kind);
	event.what = Get8(payload, 3);
	const uint8_t result = Get8(payload, 4);
	if (result > static_cast<uint8_t>(HirelingResult::AlreadyHired))
		return std::nullopt;
	event.result = static_cast<HirelingResult>(result);
	event.requestId = Get32(payload, 5);
	event.actorId = Get32(payload, 9);
	event.slot = Get8(payload, 13);
	event.heroClass = Get8(payload, 14);
	if (event.peer >= MaxPeers || (event.slot != NoSlot && event.slot >= MaxPeers))
		return std::nullopt;
	return event;
}

void HostActorTable::Clear()
{
	*this = {};
}

const HostActor *HostActorTable::Seated(uint8_t slot) const
{
	if (slot == NoSlot)
		return nullptr;
	const auto it = std::find_if(actors_.begin(), actors_.end(), [slot](const HostActor &actor) { return actor.slot == slot; });
	return it == actors_.end() ? nullptr : &*it;
}

const HostActor *HostActorTable::Find(uint32_t id) const
{
	const auto it = std::find_if(actors_.begin(), actors_.end(), [id](const HostActor &actor) { return actor.id == id; });
	return it == actors_.end() ? nullptr : &*it;
}

HostActor *HostActorTable::FindMutable(uint32_t id)
{
	return const_cast<HostActor *>(Find(id));
}

size_t HostActorTable::CountOwnedBy(uint8_t owner) const
{
	return static_cast<size_t>(std::count_if(actors_.begin(), actors_.end(), [owner](const HostActor &actor) { return actor.owner == owner; }));
}

uint8_t HostActorTable::FreeSlot(SlotMask humans) const
{
	for (uint8_t slot = MaxPeers - 1; slot > 0; --slot) {
		if (!HumanIn(humans, slot) && Seated(slot) == nullptr)
			return slot;
	}
	return NoSlot;
}

HirelingResult HostActorTable::CheckHire(uint8_t owner, uint8_t heroClass, SlotMask humans, int gold, int cost, bool atTavern) const
{
	if (owner >= MaxPeers || !HumanIn(humans | 1U, owner))
		return HirelingResult::Malformed;
	if (heroClass >= HirelingClassCount)
		return HirelingResult::BadClass;
	if (!atTavern)
		return HirelingResult::NotAtTavern;
	if (std::any_of(actors_.begin(), actors_.end(), [&](const HostActor &actor) { return actor.owner == owner && actor.heroClass == heroClass; }))
		return HirelingResult::AlreadyHired;
	if (CountOwnedBy(owner) >= MaxActorsPerOwner)
		return HirelingResult::OwnerLimit;
	if (actors_.size() >= MaxHostActors)
		return HirelingResult::RoomFull;
	if (FreeSlot(humans) == NoSlot)
		return HirelingResult::NoFreeSlot;
	if (cost < 0 || gold < cost)
		return HirelingResult::NotEnoughGold;
	return HirelingResult::Accepted;
}

HirelingResult HostActorTable::CheckOwner(uint8_t peer, uint8_t slot) const
{
	const HostActor *actor = Seated(slot);
	if (actor == nullptr)
		return HirelingResult::NoSuchActor;
	if (actor->owner != peer)
		return HirelingResult::NotOwner;
	return HirelingResult::Accepted;
}

SlotMask HostActorTable::CreditMask(SlotMask hit) const
{
	SlotMask credit = hit;
	for (const HostActor &actor : actors_) {
		if (!actor.seated() || (hit & (1U << actor.slot)) == 0)
			continue;
		credit &= static_cast<SlotMask>(~(1U << actor.slot));
		credit |= static_cast<SlotMask>(1U << actor.owner);
	}
	return credit;
}

uint32_t HostActorTable::Add(uint8_t owner, uint8_t heroClass, uint8_t slot)
{
	if (actors_.size() >= MaxHostActors || owner >= MaxPeers || heroClass >= HirelingClassCount || slot == 0 || slot >= MaxPeers || Seated(slot) != nullptr)
		return 0;
	HostActor actor;
	actor.id = nextId_++;
	actor.owner = owner;
	actor.slot = slot;
	actor.heroClass = heroClass;
	actor.generation = nextGeneration_++;
	actors_.push_back(actor);
	return actor.id;
}

uint8_t HostActorTable::Remove(uint32_t id)
{
	const auto it = std::find_if(actors_.begin(), actors_.end(), [id](const HostActor &actor) { return actor.id == id; });
	if (it == actors_.end())
		return NoSlot;
	const uint8_t slot = it->slot;
	actors_.erase(it);
	return slot;
}

std::vector<HostActor> HostActorTable::RemoveOwnedBy(uint8_t owner)
{
	std::vector<HostActor> removed;
	std::erase_if(actors_, [&](const HostActor &actor) {
		if (actor.owner != owner)
			return false;
		removed.push_back(actor);
		return true;
	});
	return removed;
}

std::optional<HostActorTable::Move> HostActorTable::Yield(uint8_t slot, SlotMask humans)
{
	const HostActor *seated = Seated(slot);
	if (seated == nullptr)
		return std::nullopt;
	HostActor &actor = *FindMutable(seated->id);
	actor.slot = NoSlot;
	const uint8_t to = FreeSlot(static_cast<SlotMask>(humans | (1U << slot)));
	if (to != NoSlot) {
		actor.slot = to;
		actor.generation = nextGeneration_++;
	}
	return Move { actor.id, slot, to };
}

std::vector<HostActorTable::Move> HostActorTable::Reseat(SlotMask humans)
{
	std::vector<Move> moves;
	// Ids grow with every hire, so the lowest benched id has waited longest.
	std::vector<HostActor *> benched;
	for (HostActor &actor : actors_)
		if (!actor.seated()) benched.push_back(&actor);
	std::sort(benched.begin(), benched.end(), [](const HostActor *a, const HostActor *b) { return a->id < b->id; });
	for (HostActor *actor : benched) {
		const uint8_t to = FreeSlot(humans);
		if (to == NoSlot)
			break;
		actor->slot = to;
		actor->generation = nextGeneration_++;
		moves.push_back({ actor->id, NoSlot, to });
	}
	return moves;
}

bool HostActorTable::SetOrder(uint8_t slot, HirelingOrder order, int32_t target, uint8_t x, uint8_t y)
{
	const HostActor *seated = Seated(slot);
	if (seated == nullptr || static_cast<uint8_t>(order) >= HirelingOrderCount)
		return false;
	HostActor &actor = *FindMutable(seated->id);
	actor.order = static_cast<uint8_t>(order);
	actor.target = target;
	actor.x = x;
	actor.y = y;
	return true;
}

bool HostActorTable::Valid(std::span<const HostActor> actors)
{
	if (actors.size() > MaxHostActors)
		return false;
	std::array<bool, MaxPeers> seats {};
	for (size_t i = 0; i < actors.size(); ++i) {
		const HostActor &actor = actors[i];
		if (actor.id == 0 || actor.owner >= MaxPeers || actor.heroClass >= HirelingClassCount || actor.order >= HirelingOrderCount)
			return false;
		if (actor.slot != NoSlot) {
			if (actor.slot == 0 || actor.slot >= MaxPeers || seats[actor.slot])
				return false;
			seats[actor.slot] = true;
		}
		for (size_t j = 0; j < i; ++j)
			if (actors[j].id == actor.id) return false;
	}
	return true;
}

bool HostActorTable::Assign(std::span<const HostActor> actors)
{
	if (!Valid(actors))
		return false;
	actors_.assign(actors.begin(), actors.end());
	return true;
}

} // namespace devilution::net::async

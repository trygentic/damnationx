#include "dvlnet/async_hirelings.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <map>
#include <string>

#include "cursor.h"
#include "dvlnet/async_runtime.h"
#include "engine/random.hpp"
#include "game_mode.hpp"
#include "inv.h"
#include "items.h"
#include "levels/dun_tile_data.hpp"
#include "monster.h"
#include "multi.h"
#include "pack.h"
#include "player.h"
#include "plrmsg.h"
#include "storm/storm_net.hpp"
#include "survivors.h"
#include "tables/playerdat.hpp"
#include "towners.h"
#include "utils/log.hpp"
#include "utils/str_cat.hpp"
#include "utils/utf8.hpp"

namespace devilution {
namespace {
using net::async::HirelingEvent;
using net::async::HirelingEventKind;
using net::async::HirelingNotice;
using net::async::HirelingOp;
using net::async::HirelingOrder;
using net::async::HirelingRequest;
using net::async::HirelingResult;
using net::async::HostActor;
using net::async::HostActorTable;
using net::async::NoSlot;
using net::async::SlotMask;

/** How close to Ogden a hire must be asked for, as for the store requests. */
constexpr int TavernReach = 3;
/** A Move order's tile must be this close to the owner, as on the Awaken companion bridge. */
constexpr int OrderReach = 20;

AsyncHirelingHooks Hooks;
// The authority's table; on a client, the replica from the latest installed snapshot.
HostActorTable Table;
// Client: the actor each slot's Player record was last rebuilt for (id 0: a human or nobody).
std::array<HostActor, MAX_PLRS> SlotMarkers;
// Authority: the Player records of benched actors, by id.
std::map<uint32_t, PlayerNetPack> Bench;
uint32_t NextRequest = 0;
// Replies and notices for this peer, newest last, for the debug bridge and tests.
std::deque<HirelingEvent> Inbox;
// Authority: whether the active level was town on the last tick, to catch the party's arrival there.
bool WasInTown = false;

std::string_view ClassName(uint8_t heroClass)
{
	switch (heroClass) {
	case 0: return "Warrior";
	case 1: return "Rogue";
	case 2: return "Sorcerer";
	default: return "Hireling";
	}
}

std::string_view ResultText(HirelingResult result)
{
	switch (result) {
	case HirelingResult::Accepted: return "accepted";
	case HirelingResult::Malformed: return "malformed";
	case HirelingResult::Unavailable: return "unavailable";
	case HirelingResult::NotOwner: return "not-owner";
	case HirelingResult::NoSuchActor: return "no-such-hireling";
	case HirelingResult::NotEnoughGold: return "not-enough-gold";
	case HirelingResult::OwnerLimit: return "owner-limit";
	case HirelingResult::RoomFull: return "room-full";
	case HirelingResult::NoFreeSlot: return "no-free-slot";
	case HirelingResult::NotAtTavern: return "not-at-tavern";
	case HirelingResult::BadClass: return "bad-class";
	case HirelingResult::BadOrder: return "bad-order";
	case HirelingResult::Refused: return "refused";
	case HirelingResult::OwnerDead: return "owner-dead";
	case HirelingResult::AlreadyHired: return "already-hired";
	}
	return "unknown";
}

std::string RefusalLine(HirelingResult result)
{
	switch (result) {
	case HirelingResult::NotOwner: return "That hireling answers only to the player who hired it.";
	case HirelingResult::NotEnoughGold: return "You cannot afford that hireling.";
	case HirelingResult::OwnerLimit: return "You already lead as many hirelings as you can.";
	case HirelingResult::RoomFull:
	case HirelingResult::NoFreeSlot: return "There is no room in the party for another hireling.";
	case HirelingResult::NotAtTavern: return "Hirelings are hired from Ogden at the tavern.";
	case HirelingResult::OwnerDead: return "The dead cannot hire anyone.";
	case HirelingResult::AlreadyHired: return "You already have a hireling of that class.";
	case HirelingResult::Unavailable: {
		const std::string_view text = AsyncNetHirelingUnavailableText(AsyncNetHirelingRoom());
		return text.empty() ? "Hirelings are not available here." : std::string(text);
	}
	default: return std::string("The hireling request was refused (").append(ResultText(result)).append(").");
	}
}

bool Authority() { return AsyncNetEnabled() && AsyncNetIsAuthority(); }

/** Slots a human holds: connected at the network layer, or active and not an actor. Slot 0 always. */
SlotMask Humans()
{
	SlotMask humans = 1;
	for (uint8_t slot = 1; slot < Players.size() && slot < MAX_PLRS; ++slot) {
		if ((player_state[slot] & PS_CONNECTED) != 0 || (Players[slot].plractive && Table.Seated(slot) == nullptr))
			humans |= static_cast<SlotMask>(1U << slot);
	}
	return humans;
}

void Deliver(const HirelingEvent &event)
{
	Inbox.push_back(event);
	while (Inbox.size() > 16)
		Inbox.pop_front();
	const std::string_view name = ClassName(event.heroClass);
	if (event.kind == HirelingEventKind::Notice) {
		switch (static_cast<HirelingNotice>(event.what)) {
		case HirelingNotice::Benched:
			EventPlrMsg(StrCat("A player joined in your ", name, "'s place. It waits at the tavern until a slot frees."));
			break;
		case HirelingNotice::Rejoined:
			EventPlrMsg(StrCat("Your ", name, " is back from the tavern."));
			break;
		case HirelingNotice::Moved:
			break;
		}
		return;
	}
	if (event.result != HirelingResult::Accepted) {
		EventPlrMsg(RefusalLine(event.result));
		return;
	}
	if (event.what == static_cast<uint8_t>(HirelingOp::Hire))
		EventPlrMsg(StrCat("The ", name, " joins your party."));
	else if (event.what == static_cast<uint8_t>(HirelingOp::Dismiss))
		EventPlrMsg(StrCat("The ", name, " goes back to the tavern."));
}

void Emit(const HirelingEvent &event)
{
	if (event.peer == MyPlayerId) {
		Deliver(event);
		return;
	}
	const auto bytes = net::async::EncodeHirelingEvent(event);
	if (!AsyncNetSendReliableExtension(net::async::HirelingChannel, bytes))
		LogInfo("Hireling event for player {} could not be queued", event.peer);
}

void Notify(const HostActor &actor, HirelingNotice notice)
{
	HirelingEvent event;
	event.peer = actor.owner;
	event.kind = HirelingEventKind::Notice;
	event.what = static_cast<uint8_t>(notice);
	event.actorId = actor.id;
	event.slot = actor.slot;
	event.heroClass = actor.heroClass;
	Emit(event);
}

/** Puts an actor's record onto the host's active level beside its owner (follow-the-host level rule). */
void Place(Player &actor, uint8_t owner)
{
	const Player &leader = owner < Players.size() && Players[owner].plractive && Players[owner].isOnActiveLevel() ? Players[owner] : *MyPlayer;
	actor.plractive = true;
	actor.friendlyMode = true;
	actor._pLvlChanging = false;
	if (setlevel) {
		actor.setLevel(setlvlnum);
		actor._pSLvlVisited[setlvlnum] = true;
	} else {
		actor.setLevel(currlevel);
		actor._pLvlVisited[currlevel] = true;
	}
	actor.position.tile = leader.position.tile;
	actor.position.future = actor.position.tile;
	ClrPlrPath(actor);
	actor.destAction = ACTION_NONE;
	ResetPlayerGFX(actor);
	// Graphics load lazily (NewPlrAnim); InitPlayer sets the animations and clears the light for a non-local player.
	InitPlayer(actor, true);
	SyncInitPlrPos(actor);
}

/** Takes an actor's record out of the world. The slot is free afterwards. */
void Vacate(uint8_t slot)
{
	Player &actor = Players[slot];
	if (!actor.plractive)
		return;
	if (actor.isOnActiveLevel())
		FixPlrWalkTags(actor);
	RemoveEnemyReferences(actor);
	RemovePlrMissiles(actor);
	actor.plractive = false;
	actor._pName[0] = '\0';
	ResetPlayerGFX(actor);
}

bool Seat(uint8_t slot, const PlayerNetPack &record, uint8_t owner)
{
	Player &actor = Players[slot];
	actor = {};
	if (!UnPackNetPlayer(record, actor)) {
		actor = {};
		return false;
	}
	// It may have missed its owner's level-ups on the bench.
	if (Hooks.catchUp != nullptr && owner < Players.size())
		Hooks.catchUp(Players[owner], actor, leveltype == DTYPE_TOWN);
	Place(actor, owner);
	return true;
}

void SpendGold(Player &player, int cost)
{
	for (int i = 0; i < player._pNumInv && cost > 0; ++i) {
		Item &item = player.InvList[i];
		if (item._itype != ItemType::Gold)
			continue;
		if (cost < item._ivalue) {
			item._ivalue -= cost;
			SetPlrHandGoldCurs(item);
			cost = 0;
			break;
		}
		cost -= item._ivalue;
		player.RemoveInvItem(i);
		i = -1;
	}
	player._pGold = CalculateGold(player);
}

bool AtTavern(const Player &player)
{
	if (!player.isOnLevel(0))
		return false;
	const Towner *ogden = GetTowner(TOWN_TAVERN);
	return ogden != nullptr && player.position.tile.WalkingDistance(ogden->position) <= TavernReach;
}

void Dismiss(uint32_t id)
{
	const HostActor *actor = Table.Find(id);
	if (actor == nullptr)
		return;
	if (actor->seated()) {
		Player &record = Players[actor->slot];
		if (Hooks.dismiss != nullptr && actor->owner < Players.size())
			Hooks.dismiss(Players[actor->owner], record);
		Vacate(actor->slot);
	}
	Bench.erase(id);
	Table.Remove(id);
}

HirelingResult Hire(Player &owner, uint8_t heroClass, HirelingEvent &reply)
{
	if (owner.hasNoLife())
		return HirelingResult::OwnerDead;
	if (Hooks.hire == nullptr || Hooks.hireCost == nullptr)
		return HirelingResult::Unavailable;
	const SlotMask humans = Humans();
	const int cost = heroClass < net::async::HirelingClassCount ? Hooks.hireCost(owner, static_cast<HeroClass>(heroClass)) : 0;
	const HirelingResult check = Table.CheckHire(owner.getId(), heroClass, humans, owner._pGold, cost, AtTavern(owner));
	if (check != HirelingResult::Accepted)
		return check;
	const uint8_t slot = Table.FreeSlot(humans);
	Player &actor = Players[slot];
	actor = {};
	const auto cls = static_cast<HeroClass>(heroClass);
	if (!Hooks.hire(owner, actor, cls)) {
		actor = {};
		return HirelingResult::Refused;
	}
	SpendGold(owner, cost);
	CalcPlrInv(owner, false);
	reply.actorId = Table.Add(owner.getId(), heroClass, slot);
	reply.slot = slot;
	Place(actor, owner.getId());
	return HirelingResult::Accepted;
}

HirelingResult Order(Player &owner, const HirelingRequest &request)
{
	const HirelingResult check = Table.CheckOwner(owner.getId(), request.slot);
	if (check != HirelingResult::Accepted)
		return check;
	const Point tile { request.x, request.y };
	if (request.order == HirelingOrder::Move && (!InDungeonBounds(tile) || owner.position.tile.WalkingDistance(tile) > OrderReach))
		return HirelingResult::BadOrder;
	if (request.order == HirelingOrder::Focus || request.order == HirelingOrder::Aim) {
		const int id = request.target;
		if (id < 0 || static_cast<size_t>(id) >= MaxMonsters || Monsters[id].isInvalid || Monsters[id].hasNoLife())
			return HirelingResult::BadOrder;
	}
	Player &actor = Players[request.slot];
	if (Hooks.order == nullptr || !Hooks.order(owner, actor, request.order, request.target, tile))
		return HirelingResult::Refused;
	Table.SetOrder(request.slot, request.order, request.target, request.x, request.y);
	return HirelingResult::Accepted;
}

void ReceiveEvent(uint8_t sender, std::span<const std::byte> bytes)
{
	if (sender != 0 || AsyncNetIsAuthority())
		return;
	const auto event = net::async::DecodeHirelingEvent(bytes);
	if (event && event->peer == MyPlayerId)
		Deliver(*event);
}

uint32_t SendRequest(HirelingRequest request)
{
	if (AsyncNetHirelingRoom() != HirelingRoom::Asynchronous) {
		AsyncNetRefuseHirelingsHere();
		return 0;
	}
	if (++NextRequest == 0)
		++NextRequest;
	request.requestId = NextRequest;
	const auto bytes = net::async::EncodeHirelingRequest(request);
	if (!AsyncNetQueueHirelingRequest(bytes)) {
		EventPlrMsg("Network input backlog is full; awaiting authority acknowledgement.");
		return 0;
	}
	return request.requestId;
}
} // namespace

void SetAsyncHirelingHooks(const AsyncHirelingHooks &hooks)
{
	Hooks = hooks;
}

HirelingRoom AsyncNetHirelingRoom()
{
	if (!gbIsMultiplayer)
		return HirelingRoom::SinglePlayer;
	if (IsSurvivorsMode())
		return HirelingRoom::Survivors;
	if (!AsyncNetEnabled())
		return HirelingRoom::LegacyLockstep;
	return HirelingRoom::Asynchronous;
}

std::string_view AsyncNetHirelingUnavailableText(HirelingRoom room)
{
	switch (room) {
	case HirelingRoom::LegacyLockstep:
		return "Hirelings need a host-authoritative room. This game uses the older lockstep protocol.";
	case HirelingRoom::Survivors:
		return "Hirelings are not available in Survivors co-op yet.";
	default:
		return {};
	}
}

uint32_t AsyncNetRequestHire(HeroClass heroClass)
{
	HirelingRequest request;
	request.op = HirelingOp::Hire;
	request.heroClass = static_cast<uint8_t>(heroClass);
	return SendRequest(request);
}

uint32_t AsyncNetRequestDismiss(uint8_t slot)
{
	HirelingRequest request;
	request.op = HirelingOp::Dismiss;
	request.slot = slot;
	return SendRequest(request);
}

uint32_t AsyncNetRequestHirelingOrder(uint8_t slot, HirelingOrder order, int target, Point tile)
{
	HirelingRequest request;
	request.op = HirelingOp::Order;
	request.slot = slot;
	request.order = order;
	request.target = target;
	request.x = static_cast<uint8_t>(std::clamp(tile.x, 0, 255));
	request.y = static_cast<uint8_t>(std::clamp(tile.y, 0, 255));
	return SendRequest(request);
}

std::span<const HostActor> AsyncNetHostActors()
{
	return Table.Actors();
}

bool AsyncNetIsHostActorSlot(uint8_t slot)
{
	return AsyncNetEnabled() && slot < MAX_PLRS && Table.Seated(slot) != nullptr;
}

bool AsyncNetIsHostActor(const Player &player)
{
	return !Players.empty() && &player >= &Players[0] && &player < &Players[0] + Players.size() && AsyncNetIsHostActorSlot(player.getId());
}

uint32_t AsyncNetClaimHostActor(uint8_t owner, HeroClass heroClass)
{
	if (!Authority() || AsyncNetHirelingRoom() != HirelingRoom::Asynchronous || owner >= Players.size() || !Players[owner].plractive || AsyncNetIsHostActorSlot(owner))
		return 0;
	const auto cls = static_cast<uint8_t>(heroClass);
	const SlotMask humans = Humans();
	if (cls >= net::async::HirelingClassCount || Table.Actors().size() >= net::async::MaxHostActors)
		return 0;
	const uint8_t slot = Table.FreeSlot(humans);
	if (slot == NoSlot)
		return 0;
	Player &actor = Players[slot];
	actor = {};
	if (Hooks.hire == nullptr || !Hooks.hire(Players[owner], actor, heroClass)) {
		actor = {};
		return 0;
	}
	const uint32_t id = Table.Add(owner, cls, slot);
	Place(actor, owner);
	return id;
}

bool AsyncNetReleaseHostActor(uint32_t id)
{
	if (!Authority() || Table.Find(id) == nullptr)
		return false;
	Dismiss(id);
	return true;
}

void AsyncHirelingsReset()
{
	Table.Clear();
	SlotMarkers = {};
	Bench.clear();
	WasInTown = false;
	Inbox.clear();
	NextRequest = 0;
	AsyncNetSetExtensionHandler(net::async::HirelingChannel, ReceiveEvent);
}

void AsyncHirelingsBeforeTick()
{
	if (!Authority() || MyPlayer == nullptr)
		return;
	// A human connected in an actor's slot: they take it before their player info arrives.
	for (uint8_t slot = 1; slot < Players.size() && slot < MAX_PLRS; ++slot) {
		if (Table.Seated(slot) != nullptr && (player_state[slot] & PS_CONNECTED) != 0)
			AsyncNetHostActorYieldSlot(slot);
	}
	// An actor whose owner is gone leaves too (a fallback for AsyncNetHostActorsOwnerLeft).
	for (uint8_t owner = 1; owner < MAX_PLRS; ++owner) {
		const bool present = owner < Players.size() && Players[owner].plractive && Table.Seated(owner) == nullptr;
		if (!present && Table.CountOwnedBy(owner) != 0)
			AsyncNetHostActorsOwnerLeft(owner);
	}
	for (const auto &move : Table.Reseat(Humans())) {
		const HostActor *actor = Table.Find(move.id);
		const auto record = Bench.find(move.id);
		if (actor == nullptr || record == Bench.end() || !Seat(move.to, record->second, actor->owner)) {
			LogInfo("Hireling {} could not return from the bench", move.id);
			Bench.erase(move.id);
			Table.Remove(move.id);
			continue;
		}
		Bench.erase(record);
		Notify(*actor, HirelingNotice::Rejoined);
	}
	// As in single player: a hireling that fell stays behind when the party leaves the level, and waits for its owner
	// in town. Every arrival in town mends and re-arms them all. The follow rule (AsyncNetBeforeTick) moves the rest.
	const bool inTown = leveltype == DTYPE_TOWN;
	const bool arrived = inTown && !WasInTown;
	WasInTown = inTown;
	for (const HostActor &entry : Table.Actors()) {
		if (!entry.seated())
			continue;
		Player &actor = Players[entry.slot];
		if (actor.plractive && actor.hasNoLife() && !actor.isOnActiveLevel()) {
			actor.plractive = false;
			continue;
		}
		if (inTown && (arrived || !actor.plractive)) {
			if (Hooks.catchUp != nullptr)
				Hooks.catchUp(Players[entry.owner], actor, true);
			Place(actor, entry.owner);
		}
		if (actor.plractive && actor.isOnActiveLevel() && Hooks.drive != nullptr)
			Hooks.drive(actor, entry);
	}
}

void AsyncNetHirelingOwnerLevelled(const Player &owner)
{
	if (!Authority() || Hooks.catchUp == nullptr)
		return;
	for (const HostActor &entry : Table.Actors())
		if (entry.seated() && entry.owner == owner.getId())
			Hooks.catchUp(owner, Players[entry.slot], false);
}

uint8_t AsyncNetHirelingCredit(uint8_t hit)
{
	return Authority() ? Table.CreditMask(hit) : hit;
}

bool AsyncNetRefuseHirelingsHere()
{
	const HirelingRoom room = AsyncNetHirelingRoom();
	if (room == HirelingRoom::Asynchronous || room == HirelingRoom::SinglePlayer)
		return false;
	HirelingEvent refusal;
	refusal.peer = MyPlayerId;
	refusal.what = static_cast<uint8_t>(HirelingOp::Hire);
	refusal.result = HirelingResult::Unavailable;
	Deliver(refusal);
	return true;
}

void AsyncHirelingsApplyRequest(Player &requester, std::span<const std::byte> payload)
{
	HirelingEvent reply;
	reply.peer = requester.getId();
	const auto request = net::async::DecodeHirelingRequest(payload);
	if (!request) {
		reply.result = HirelingResult::Malformed;
		Emit(reply);
		return;
	}
	reply.what = static_cast<uint8_t>(request->op);
	reply.requestId = request->requestId;
	reply.slot = request->slot;
	if (const HostActor *actor = Table.Seated(request->slot); actor != nullptr) {
		reply.actorId = actor->id;
		reply.heroClass = actor->heroClass;
	}
	if (AsyncNetHirelingRoom() != HirelingRoom::Asynchronous || !Authority()) {
		reply.result = HirelingResult::Unavailable;
	} else if (request->op == HirelingOp::Hire) {
		reply.heroClass = request->heroClass;
		reply.slot = NoSlot;
		reply.result = Hire(requester, request->heroClass, reply);
	} else if (request->op == HirelingOp::Dismiss) {
		reply.result = Table.CheckOwner(requester.getId(), request->slot);
		if (reply.result == HirelingResult::Accepted)
			Dismiss(reply.actorId);
	} else {
		reply.result = Order(requester, *request);
	}
	Emit(reply);
}

std::array<bool, net::async::MaxPeers> AsyncHirelingsInstall(std::span<const HostActor> actors)
{
	std::array<bool, net::async::MaxPeers> rebuild {};
	if (!Table.Assign(actors))
		return rebuild;
	for (uint8_t slot = 0; slot < MAX_PLRS && slot < Players.size(); ++slot) {
		const HostActor *seated = Table.Seated(slot);
		const HostActor now = seated != nullptr && slot != MyPlayerId ? *seated : HostActor {};
		const bool changed = now.id != SlotMarkers[slot].id || now.generation != SlotMarkers[slot].generation;
		// A native leave or join message for this slot may have cleared the record since it was built.
		rebuild[slot] = slot != MyPlayerId && (changed || (now.id != 0 && !Players[slot].plractive));
		SlotMarkers[slot] = now;
	}
	return rebuild;
}

void AsyncNetHostActorYieldSlot(uint8_t slot)
{
	if (!AsyncNetEnabled() || slot >= MAX_PLRS || slot >= Players.size() || Table.Seated(slot) == nullptr)
		return;
	if (!AsyncNetIsAuthority()) {
		// The human's player info beat the snapshot that moved the actor away. Clear the replica record so the
		// native join does not count it as a human leaving; the next snapshot rebuilds whatever slot it moved to.
		std::vector<HostActor> remaining(Table.Actors().begin(), Table.Actors().end());
		for (HostActor &actor : remaining)
			if (actor.slot == slot) actor.slot = NoSlot;
		Table.Assign(remaining);
		SlotMarkers[slot] = {};
		Players[slot].plractive = false;
		Players[slot]._pName[0] = '\0';
		ResetPlayerGFX(Players[slot]);
		return;
	}
	PlayerNetPack record;
	PackNetPlayer(record, Players[slot]);
	Vacate(slot);
	const auto move = Table.Yield(slot, static_cast<SlotMask>(Humans() | (1U << slot)));
	if (!move)
		return;
	const HostActor *actor = Table.Find(move->id);
	if (actor == nullptr)
		return;
	if (move->to != NoSlot && Seat(move->to, record, actor->owner)) {
		Notify(*actor, HirelingNotice::Moved);
		return;
	}
	if (move->to != NoSlot) {
		LogInfo("Hireling {} could not move to slot {}", move->id, move->to);
		Table.Remove(move->id);
		return;
	}
	Bench[move->id] = record;
	Notify(*actor, HirelingNotice::Benched);
}

void AsyncNetHostActorsOwnerLeft(uint8_t slot)
{
	if (!Authority() || slot == 0 || slot >= MAX_PLRS)
		return;
	std::vector<uint32_t> owned;
	for (const HostActor &actor : Table.Actors())
		if (actor.owner == slot) owned.push_back(actor.id);
	for (const uint32_t id : owned)
		Dismiss(id);
}

#ifdef DAMNATION_DEBUG_BRIDGE
namespace {
void AppendString(std::string &out, std::string_view text)
{
	out += '"';
	for (const char c : text) {
		if (c == '"' || c == '\\') {
			out += '\\';
			out += c;
		} else if (static_cast<unsigned char>(c) < 0x20) {
			out += ' ';
		} else {
			out += c;
		}
	}
	out += '"';
}

std::optional<HeroClass> ParseClass(std::string_view word)
{
	if (word == "warrior") return HeroClass::Warrior;
	if (word == "rogue") return HeroClass::Rogue;
	if (word == "sorcerer") return HeroClass::Sorcerer;
	return std::nullopt;
}

std::optional<HirelingOrder> ParseOrder(std::string_view word)
{
	static constexpr std::array<std::string_view, net::async::HirelingOrderCount> Names { "follow", "aim", "hold", "fire", "focus", "move", "guard" };
	for (size_t i = 0; i < Names.size(); ++i)
		if (Names[i] == word) return static_cast<HirelingOrder>(i);
	return std::nullopt;
}

std::string_view RoomName(HirelingRoom room)
{
	switch (room) {
	case HirelingRoom::SinglePlayer: return "single";
	case HirelingRoom::Asynchronous: return "async";
	case HirelingRoom::LegacyLockstep: return "legacy";
	case HirelingRoom::Survivors: return "survivors";
	}
	return "unknown";
}

std::string Requested(uint32_t request)
{
	if (request == 0)
		return R"({"ok":false,"error":"not sent"})";
	return R"({"ok":true,"request":)" + std::to_string(request) + "}";
}

std::string StateJson()
{
	const HirelingRoom room = AsyncNetHirelingRoom();
	std::string out = R"({"ok":true,"room":)";
	AppendString(out, RoomName(room));
	out += R"(,"authority":)" + std::string(AsyncNetIsAuthority() ? "true" : "false") + R"(,"self":)" + std::to_string(MyPlayerId)
	    + R"(,"lastRequest":)" + std::to_string(NextRequest) + R"(,"actors":[)";
	bool first = true;
	for (const HostActor &actor : Table.Actors()) {
		if (!first) out += ',';
		first = false;
		out += R"({"id":)" + std::to_string(actor.id) + R"(,"owner":)" + std::to_string(actor.owner)
		    + R"(,"slot":)" + (actor.seated() ? std::to_string(actor.slot) : std::string("-1"))
		    + R"(,"class":)" + std::to_string(actor.heroClass) + R"(,"order":)" + std::to_string(actor.order)
		    + R"(,"generation":)" + std::to_string(actor.generation);
		if (actor.seated() && actor.slot < Players.size()) {
			const Player &player = Players[actor.slot];
			out += R"(,"active":)" + std::string(player.plractive ? "true" : "false") + R"(,"name":)";
			AppendString(out, player._pName);
			out += R"(,"playerClass":)" + std::to_string(static_cast<int>(player._pClass)) + R"(,"x":)" + std::to_string(player.position.tile.x)
			    + R"(,"y":)" + std::to_string(player.position.tile.y) + R"(,"hp":)" + std::to_string(player._pHitPoints >> 6)
			    + R"(,"level":)" + std::to_string(player.plrlevel);
		}
		out += '}';
	}
	out += R"(],"events":[)";
	first = true;
	for (const HirelingEvent &event : Inbox) {
		if (!first) out += ',';
		first = false;
		out += R"({"kind":)";
		AppendString(out, event.kind == HirelingEventKind::Reply ? "reply" : "notice");
		out += R"(,"what":)" + std::to_string(event.what) + R"(,"result":)";
		AppendString(out, ResultText(event.result));
		out += R"(,"request":)" + std::to_string(event.requestId) + R"(,"actor":)" + std::to_string(event.actorId)
		    + R"(,"slot":)" + (event.slot == NoSlot ? std::string("-1") : std::to_string(event.slot))
		    + R"(,"class":)" + std::to_string(event.heroClass) + '}';
	}
	return out + "]}";
}
} // namespace

std::string AsyncHirelingsBridge(std::string_view command)
{
	std::vector<std::string_view> words;
	for (size_t start = 0; start < command.size();) {
		const size_t end = std::min(command.find(' ', start), command.size());
		if (end > start) words.push_back(command.substr(start, end - start));
		start = end + 1;
	}
	auto number = [&](size_t index, int &value) {
		if (index >= words.size()) return false;
		const std::string text(words[index]);
		char *end = nullptr;
		const long parsed = std::strtol(text.c_str(), &end, 10);
		if (end == text.c_str() || *end != '\0' || parsed < -1000000 || parsed > 1000000) return false;
		value = static_cast<int>(parsed);
		return true;
	};
	if (words.empty() || words[0] == "state")
		return StateJson();
	int a = 0, b = 0, c = 0;
	if (words[0] == "claim" && words.size() == 3 && number(1, a)) {
		const auto cls = ParseClass(words[2]);
		if (!cls || a < 0 || a >= MAX_PLRS) return R"({"ok":false,"error":"usage: claim OWNER warrior|rogue|sorcerer"})";
		const uint32_t id = AsyncNetClaimHostActor(static_cast<uint8_t>(a), *cls);
		if (id == 0) return R"({"ok":false,"error":"no slot, not the authority, or not an asynchronous room"})";
		const HostActor *actor = Table.Find(id);
		return R"({"ok":true,"id":)" + std::to_string(id) + R"(,"slot":)" + std::to_string(actor != nullptr ? actor->slot : NoSlot) + "}";
	}
	if (words[0] == "release" && words.size() == 2 && number(1, a))
		return AsyncNetReleaseHostActor(static_cast<uint32_t>(a)) ? R"({"ok":true})" : R"({"ok":false,"error":"unknown hireling"})";
	if (words[0] == "walk" && words.size() == 4 && number(1, a) && number(2, b) && number(3, c)) {
		if (!Authority() || a < 0 || a >= MAX_PLRS || Table.Seated(static_cast<uint8_t>(a)) == nullptr)
			return R"({"ok":false,"error":"authority and a seated hireling required"})";
		Player &actor = Players[a];
		const Point tile { b, c };
		if (!InDungeonBounds(tile) || !PosOkPlayer(actor, tile)) return R"({"ok":false,"error":"blocked tile"})";
		MakePlrPath(actor, tile, true);
		return R"({"ok":true})";
	}
	if (words[0] == "hire" && words.size() == 2) {
		const auto cls = ParseClass(words[1]);
		if (!cls) return R"({"ok":false,"error":"usage: hire warrior|rogue|sorcerer"})";
		return Requested(AsyncNetRequestHire(*cls));
	}
	if (words[0] == "dismiss" && words.size() == 2 && number(1, a) && a >= 0 && a < MAX_PLRS)
		return Requested(AsyncNetRequestDismiss(static_cast<uint8_t>(a)));
	if (words[0] == "order" && words.size() >= 3 && number(1, a) && a >= 0 && a < MAX_PLRS) {
		const auto order = ParseOrder(words[2]);
		if (!order) return R"({"ok":false,"error":"unknown order"})";
		if (*order == HirelingOrder::Move) {
			if (words.size() != 5 || !number(3, b) || !number(4, c)) return R"({"ok":false,"error":"usage: order SLOT move X Y"})";
			return Requested(AsyncNetRequestHirelingOrder(static_cast<uint8_t>(a), *order, -1, { b, c }));
		}
		int target = -1;
		if (words.size() == 4 && !number(3, target)) return R"({"ok":false,"error":"usage: order SLOT ORDER [TARGET]"})";
		return Requested(AsyncNetRequestHirelingOrder(static_cast<uint8_t>(a), *order, target));
	}
	return R"({"ok":false,"error":"usage: mphireling state|claim OWNER CLASS|release ID|walk SLOT X Y|hire CLASS|dismiss SLOT|order SLOT ORDER [X Y|TARGET]"})";
}
#endif

} // namespace devilution

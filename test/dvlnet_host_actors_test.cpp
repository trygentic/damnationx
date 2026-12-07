#include <gtest/gtest.h>

#include "dvlnet/host_actors.hpp"

namespace devilution::net::async {
namespace {
constexpr SlotMask Host = 1;
constexpr SlotMask Slot(uint8_t slot) { return static_cast<SlotMask>(1U << slot); }

TEST(HostActorTable, ActorsFillFromTheTopAndHumansKeepTheirSlots)
{
	HostActorTable table;
	EXPECT_EQ(table.FreeSlot(Host), 3);
	EXPECT_EQ(table.Add(0, 0, 3), 1U);
	EXPECT_EQ(table.FreeSlot(Host), 2);
	EXPECT_EQ(table.FreeSlot(Host | Slot(1) | Slot(2)), NoSlot);
	EXPECT_EQ(table.Add(0, 1, 3), 0U) << "a seated slot is taken";
	EXPECT_EQ(table.Add(0, 1, 0), 0U) << "slot 0 is always the host";
}

TEST(HostActorTable, JoiningHumanMovesTheActorToAnotherFreeSlot)
{
	HostActorTable table;
	const uint32_t id = table.Add(1, 2, 3);
	const uint32_t before = table.Find(id)->generation;
	// Slot 2 is free, so the actor in slot 3 moves there when a human takes 3.
	const auto move = table.Yield(3, Host | Slot(1) | Slot(3));
	ASSERT_TRUE(move);
	EXPECT_EQ(*move, (HostActorTable::Move { id, 3, 2 }));
	EXPECT_EQ(table.Find(id)->slot, 2);
	EXPECT_NE(table.Find(id)->generation, before) << "clients must rebuild the record in its new slot";
	EXPECT_EQ(table.Seated(3), nullptr);
}

TEST(HostActorTable, JoiningHumanBenchesTheActorWhenNoSlotIsFree)
{
	HostActorTable table;
	const uint32_t older = table.Add(0, 0, 3);
	const uint32_t newer = table.Add(1, 1, 2);
	const auto move = table.Yield(2, Host | Slot(1) | Slot(2));
	ASSERT_TRUE(move);
	EXPECT_EQ(move->to, NoSlot);
	EXPECT_FALSE(table.Find(newer)->seated());
	EXPECT_FALSE(table.Yield(1, Host | Slot(1))) << "no actor in that slot";

	// A second human bumps the other actor too; when both slots free, the one benched first returns first.
	table.Yield(3, Host | Slot(1) | Slot(2) | Slot(3));
	EXPECT_TRUE(table.Reseat(Host | Slot(1) | Slot(2) | Slot(3)).empty());
	const auto moves = table.Reseat(Host | Slot(1) | Slot(2));
	ASSERT_EQ(moves.size(), 1U);
	EXPECT_EQ(moves[0], (HostActorTable::Move { older, NoSlot, 3 }));
	const auto rest = table.Reseat(Host | Slot(1));
	ASSERT_EQ(rest.size(), 1U);
	EXPECT_EQ(rest[0], (HostActorTable::Move { newer, NoSlot, 2 }));
}

TEST(HostActorTable, ActorsLeaveWithTheirOwner)
{
	HostActorTable table;
	table.Add(0, 0, 3);
	table.Add(1, 1, 2);
	const auto removed = table.RemoveOwnedBy(1);
	ASSERT_EQ(removed.size(), 1U);
	EXPECT_EQ(removed[0].slot, 2);
	EXPECT_EQ(table.CountOwnedBy(1), 0U);
	EXPECT_EQ(table.CountOwnedBy(0), 1U);
	EXPECT_EQ(table.Remove(removed[0].id), NoSlot);
}

TEST(HostActorTable, HireChecksRunBeforeAnythingIsSpent)
{
	HostActorTable table;
	const SlotMask humans = Host | Slot(1);
	EXPECT_EQ(table.CheckHire(1, 0, humans, 100, 50, true), HirelingResult::Accepted);
	EXPECT_EQ(table.CheckHire(2, 0, humans, 100, 50, true), HirelingResult::Malformed) << "the owner must be a human";
	EXPECT_EQ(table.CheckHire(1, 3, humans, 100, 50, true), HirelingResult::BadClass);
	EXPECT_EQ(table.CheckHire(1, 0, humans, 100, 50, false), HirelingResult::NotAtTavern);
	EXPECT_EQ(table.CheckHire(1, 0, humans, 49, 50, true), HirelingResult::NotEnoughGold);
	EXPECT_EQ(table.CheckHire(1, 0, humans, 100, -1, true), HirelingResult::NotEnoughGold);
	table.Add(1, 0, 3);
	EXPECT_EQ(table.CheckHire(1, 0, humans, 100, 50, true), HirelingResult::AlreadyHired) << "one of each class per owner";
	EXPECT_EQ(table.CheckHire(0, 0, humans, 100, 50, true), HirelingResult::Accepted) << "another owner may have one";
	table.Add(1, 1, 2);
	EXPECT_EQ(table.CheckHire(1, 2, humans, 100, 50, true), HirelingResult::OwnerLimit);
	EXPECT_EQ(table.CheckHire(0, 0, humans, 100, 50, true), HirelingResult::NoFreeSlot);
}

TEST(HostActorTable, OnlyTheOwnerMayOrderOrDismiss)
{
	HostActorTable table;
	table.Add(1, 0, 3);
	EXPECT_EQ(table.CheckOwner(1, 3), HirelingResult::Accepted);
	EXPECT_EQ(table.CheckOwner(0, 3), HirelingResult::NotOwner);
	EXPECT_EQ(table.CheckOwner(1, 2), HirelingResult::NoSuchActor);
	EXPECT_EQ(table.CheckOwner(1, NoSlot), HirelingResult::NoSuchActor);
	EXPECT_TRUE(table.SetOrder(3, HirelingOrder::Move, -1, 40, 41));
	EXPECT_EQ(table.Seated(3)->order, static_cast<uint8_t>(HirelingOrder::Move));
	EXPECT_EQ(table.Seated(3)->x, 40);
}

TEST(HostActorTable, OwnersTakeTheirHirelingsKillCredit)
{
	HostActorTable table;
	table.Add(1, 0, 3);
	table.Add(0, 1, 2);
	// The host and the client's hireling hit it: the host and the client share, no third share for the hireling.
	EXPECT_EQ(table.CreditMask(Host | Slot(3)), Host | Slot(1));
	// Only the hirelings hit it: their owners gain it.
	EXPECT_EQ(table.CreditMask(Slot(2) | Slot(3)), Host | Slot(1));
	EXPECT_EQ(table.CreditMask(Slot(1)), Slot(1));
	table.Yield(3, Host | Slot(1) | Slot(3));
	EXPECT_EQ(table.CreditMask(Slot(3)), Slot(3)) << "a human now in slot 3 keeps its own credit";
}

TEST(HostActorTable, ReplicaRejectsTablesNoAuthorityCouldSend)
{
	HostActorTable table;
	table.Add(0, 0, 3);
	table.Add(1, 2, 2);
	HostActorTable replica;
	EXPECT_TRUE(replica.Assign(table.Actors()));
	EXPECT_TRUE(std::equal(replica.Actors().begin(), replica.Actors().end(), table.Actors().begin(), table.Actors().end()));

	std::vector<HostActor> bad(table.Actors().begin(), table.Actors().end());
	bad[1].slot = 3;
	EXPECT_FALSE(replica.Assign(bad)) << "two actors in one slot";
	bad[1].slot = 0;
	EXPECT_FALSE(HostActorTable::Valid(bad)) << "slot 0";
	bad[1] = bad[0];
	bad[1].slot = NoSlot;
	EXPECT_FALSE(HostActorTable::Valid(bad)) << "duplicate id";
	bad[1].id = 9;
	bad[1].heroClass = 3;
	EXPECT_FALSE(HostActorTable::Valid(bad)) << "class";
	EXPECT_EQ(replica.Actors().size(), 2U) << "a rejected replica leaves the table unchanged";
	EXPECT_FALSE(HostActorTable::Valid(std::vector<HostActor>(MaxHostActors + 1, HostActor { 1 })));
}

TEST(HirelingWire, RequestsRoundTripAndMalformedOnesAreRejected)
{
	HirelingRequest request;
	request.op = HirelingOp::Order;
	request.requestId = 0x01020304;
	request.slot = 2;
	request.order = HirelingOrder::Focus;
	request.target = 199;
	request.x = 12;
	request.y = 250;
	const auto bytes = EncodeHirelingRequest(request);
	EXPECT_EQ(std::to_integer<uint8_t>(bytes[0]), HirelingIntent);
	EXPECT_EQ(DecodeHirelingRequest(bytes), request);

	auto broken = bytes;
	broken[1] = std::byte { 9 };
	EXPECT_FALSE(DecodeHirelingRequest(broken)) << "op";
	broken = bytes;
	broken[4] = std::byte { HirelingOrderCount };
	EXPECT_FALSE(DecodeHirelingRequest(broken)) << "order";
	EXPECT_FALSE(DecodeHirelingRequest(std::span(bytes).first(HirelingRequestBytes - 1))) << "length";
}

TEST(HirelingWire, EventsRoundTripAndMalformedOnesAreRejected)
{
	HirelingEvent event;
	event.peer = 1;
	event.kind = HirelingEventKind::Notice;
	event.what = static_cast<uint8_t>(HirelingNotice::Benched);
	event.actorId = 7;
	event.slot = NoSlot;
	event.heroClass = 2;
	const auto bytes = EncodeHirelingEvent(event);
	EXPECT_EQ(DecodeHirelingEvent(bytes), event);

	auto broken = bytes;
	broken[1] = std::byte { 4 };
	EXPECT_FALSE(DecodeHirelingEvent(broken)) << "peer";
	broken = bytes;
	broken[4] = std::byte { 200 };
	EXPECT_FALSE(DecodeHirelingEvent(broken)) << "result";
	broken = bytes;
	broken[13] = std::byte { 5 };
	EXPECT_FALSE(DecodeHirelingEvent(broken)) << "slot";
}
} // namespace
} // namespace devilution::net::async

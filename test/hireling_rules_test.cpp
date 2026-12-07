#include "hireling_rules.hpp"

#include <array>
#include <numeric>

#include <gtest/gtest.h>

namespace devilution::hireling_rules {
namespace {

TEST(HirelingRules, ANewHeroCanAffordOneCompanion)
{
	// Every class starts with 100 gold.
	EXPECT_LE(HirePrice(1), 100);
	EXPECT_GT(HirePrice(1), 50);
	EXPECT_EQ(HirePrice(0), HirePrice(1));
}

TEST(HirelingRules, ThePriceRisesWithLevel)
{
	for (int level = 1; level < 50; ++level)
		EXPECT_LT(HirePrice(level), HirePrice(level + 1)) << level;
	EXPECT_EQ(HirePrice(10), 1520);
	EXPECT_EQ(HirePrice(20), 5020);
}

TEST(HirelingRules, PointsFollowTheClassShares)
{
	const Stats room { 200, 200, 200, 200 };
	// Ten levels of points: strength first for a Warrior, magic for a Sorcerer, dexterity for a Rogue.
	const Stats warrior = AllocateStatPoints(WarriorShares, {}, room, 50);
	EXPECT_EQ(warrior, (Stats { 25, 0, 10, 15 }));
	const Stats sorcerer = AllocateStatPoints(SorcererShares, {}, room, 50);
	EXPECT_EQ(sorcerer, (Stats { 5, 25, 5, 15 }));
	const Stats rogue = AllocateStatPoints(RogueShares, {}, room, 50);
	EXPECT_EQ(rogue, (Stats { 10, 0, 25, 15 }));
}

TEST(HirelingRules, PointsGivenALevelAtATimeEndWhereAllAtOnceDo)
{
	const Stats room { 200, 200, 200, 200 };
	Stats gained {};
	for (int level = 0; level < 12; ++level) {
		const Stats added = AllocateStatPoints(RogueShares, gained, { room[0] - gained[0], room[1] - gained[1], room[2] - gained[2], room[3] - gained[3] }, 5);
		for (int i = 0; i < 4; ++i)
			gained[i] += added[i];
	}
	EXPECT_EQ(gained, AllocateStatPoints(RogueShares, {}, room, 60));
}

TEST(HirelingRules, AFullStatPassesItsPointsOn)
{
	// Strength has room for 3 more: the Warrior's other shared stats take the rest.
	const Stats added = AllocateStatPoints(WarriorShares, {}, { 3, 100, 100, 100 }, 20);
	EXPECT_EQ(added[0], 3);
	EXPECT_EQ(added[1], 0);
	EXPECT_EQ(std::accumulate(added.begin(), added.end(), 0), 20);
	// Every shared stat full: magic, the one left, takes what remains; nothing is lost while there is room.
	const Stats last = AllocateStatPoints(WarriorShares, {}, { 1, 5, 1, 1 }, 6);
	EXPECT_EQ(last, (Stats { 1, 3, 1, 1 }));
	EXPECT_EQ(AllocateStatPoints(WarriorShares, {}, {}, 5), (Stats {}));
}

TEST(HirelingRules, GearIsTheBestTheCompanionCanUse)
{
	// Short Bow, Long Bow, Composite Bow, Long War Bow.
	const std::array<GearCandidate, 4> bows {
		GearCandidate { 1, 0, 0, 0, 5 },
		GearCandidate { 5, 25, 0, 30, 7 },
		GearCandidate { 7, 25, 0, 40, 9 },
		GearCandidate { 19, 45, 0, 80, 15 },
	};
	// A new Rogue: strength 20, dexterity 30.
	EXPECT_EQ(BestGear(bows, 1, { 20, 15, 30, 20 }), 0);
	// Strong and quick enough for the composite bow, but not yet the level for a war bow.
	EXPECT_EQ(BestGear(bows, 12, { 45, 15, 80, 40 }), 2);
	EXPECT_EQ(BestGear(bows, 20, { 45, 15, 80, 40 }), 3);
	// Nothing usable.
	EXPECT_EQ(BestGear(std::span(bows).subspan(1), 1, { 20, 15, 30, 20 }), -1);
}

TEST(HirelingRules, OnlyTheCasterCarriesManaPotions)
{
	EXPECT_EQ(BeltFor(false).mana, 0);
	EXPECT_GT(BeltFor(false).healing, 0);
	EXPECT_GT(BeltFor(true).mana, 0);
	EXPECT_GT(BeltFor(true).healing, 0);
	// The belt has eight slots.
	EXPECT_LE(BeltFor(true).healing + BeltFor(true).mana, 8);
	EXPECT_LE(BeltFor(false).healing + BeltFor(false).mana, 8);
}

} // namespace
} // namespace devilution::hireling_rules

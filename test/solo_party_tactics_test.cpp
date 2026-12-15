#include "solo_party_tactics.hpp"

#include <array>

#include <gtest/gtest.h>

namespace devilution::party_tactics {
namespace {

Vitals Hurt(int lifePercent)
{
	return { .life = lifePercent, .maxLife = 100, .healingPotion = true, .ranged = true };
}

TEST(SoloPartyTactics, DrinksWhenHurtOrSwarmedButOnePotionAtATime)
{
	ReflexMemory memory;
	EXPECT_EQ(ChooseReflex(Hurt(DrinkLifePercent), memory, 0), Reflex::None);
	EXPECT_EQ(ChooseReflex(Hurt(DrinkLifePercent - 1), memory, 0), Reflex::DrinkHealing);
	Vitals swarmed = Hurt(SwarmedDrinkLifePercent - 1);
	swarmed.ranged = false;
	swarmed.inReach = 1;
	EXPECT_EQ(ChooseReflex(swarmed, memory, 0), Reflex::None);
	swarmed.inReach = 2;
	EXPECT_EQ(ChooseReflex(swarmed, memory, 0), Reflex::DrinkHealing);
	memory.Drank(100);
	EXPECT_NE(ChooseReflex(Hurt(10), memory, 100 + DrinkGapTicks() - 1), Reflex::DrinkHealing);
	EXPECT_EQ(ChooseReflex(Hurt(10), memory, 100 + DrinkGapTicks()), Reflex::DrinkHealing);
	EXPECT_TRUE(memory.ShowsDrink(100 + DrinkShownTicks() - 1));
	EXPECT_FALSE(memory.ShowsDrink(100 + DrinkShownTicks()));
	// Scales with the game's tick rate, and falls back to DefaultTps when tps is 0.
	EXPECT_EQ(DrinkGapTicks(0), DrinkGapTicks(DefaultTps));
	EXPECT_EQ(DrinkShownTicks(0), DrinkShownTicks(DefaultTps));
	constexpr uint32_t FastTps = 30;
	EXPECT_EQ(DrinkGapTicks(FastTps), 45U);
	EXPECT_EQ(DrinkShownTicks(FastTps), 30U);
	EXPECT_NE(ChooseReflex(Hurt(10), memory, 100 + DrinkGapTicks(FastTps) - 1, FastTps), Reflex::DrinkHealing);
	EXPECT_EQ(ChooseReflex(Hurt(10), memory, 100 + DrinkGapTicks(FastTps), FastTps), Reflex::DrinkHealing);
	EXPECT_TRUE(memory.ShowsDrink(100 + DrinkShownTicks(FastTps) - 1, FastTps));
	EXPECT_FALSE(memory.ShowsDrink(100 + DrinkShownTicks(FastTps), FastTps));
	// A tick rollback (new game or reload) clears stale cooldown and drink indicator state.
	EXPECT_TRUE(memory.MayDrink(10, FastTps));
	EXPECT_FALSE(memory.ShowsDrink(10, FastTps));
}

TEST(SoloPartyTactics, CasterOutOfManaDrinksOnlyWithEnemiesAbout)
{
	ReflexMemory memory;
	Vitals caster { .life = 100, .maxLife = 100, .mana = 5, .spellCost = 6, .manaPotion = true, .ranged = true, .nearestEnemy = 8 };
	EXPECT_EQ(ChooseReflex(caster, memory, 0), Reflex::DrinkMana);
	caster.nearestEnemy = 11;
	EXPECT_EQ(ChooseReflex(caster, memory, 0), Reflex::None);
	caster.nearestEnemy = 8;
	caster.mana = 6;
	EXPECT_EQ(ChooseReflex(caster, memory, 0), Reflex::None);
}

TEST(SoloPartyTactics, RangedStepsBackOnceThenFightsBackUnlessBadlyHurt)
{
	ReflexMemory memory;
	Vitals bow { .life = 80, .maxLife = 100, .ranged = true, .inReach = 1, .nearestEnemy = 1 };
	EXPECT_EQ(ChooseReflex(bow, memory, 0), Reflex::Retreat);
	memory.retreated = true;
	EXPECT_EQ(ChooseReflex(bow, memory, 0), Reflex::None);
	bow.life = RetreatLifePercent - 1;
	EXPECT_EQ(ChooseReflex(bow, memory, 0), Reflex::Retreat);
	// Hurt, an enemy two tiles off is reason enough; three is not.
	memory.retreated = false;
	bow.inReach = 0;
	bow.nearestEnemy = 2;
	EXPECT_EQ(ChooseReflex(bow, memory, 0), Reflex::Retreat);
	bow.nearestEnemy = 3;
	EXPECT_EQ(ChooseReflex(bow, memory, 0), Reflex::None);
	// A melee companion stands its ground.
	Vitals warrior { .life = 80, .maxLife = 100, .inReach = 3, .nearestEnemy = 1 };
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::None);
}

TEST(SoloPartyTactics, BadlyHurtWithNothingToDrinkStaysOutUntilHealed)
{
	ReflexMemory memory;
	Vitals warrior { .life = RecoverLifePercent - 1, .maxLife = 100, .nearestEnemy = 6 };
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::Recover);
	EXPECT_TRUE(memory.recovering);
	warrior.nearestEnemy = 3;
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::Retreat);
	warrior.life = HealedLifePercent - 1;
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::Retreat);
	warrior.life = HealedLifePercent;
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::None);
	EXPECT_FALSE(memory.recovering);
	// With a potion it drinks instead.
	warrior.life = RecoverLifePercent - 1;
	warrior.healingPotion = true;
	EXPECT_EQ(ChooseReflex(warrior, memory, 0), Reflex::DrinkHealing);
	EXPECT_FALSE(memory.recovering);
}

TEST(SoloPartyTactics, RetreatGetsClearThenGoesTowardTheHero)
{
	const std::array<RetreatOption, 4> options { {
	    { .enemyDistance = 2, .heroDistance = 0, .steps = 1 }, // not clear of the enemy
	    { .enemyDistance = 6, .heroDistance = 5, .steps = 3 }, // safe but away from the hero
	    { .enemyDistance = 4, .heroDistance = 1, .steps = 3 }, // safe and by the hero
	    { .enemyDistance = 4, .heroDistance = 1, .steps = 2 }, // the same, a shorter walk
	} };
	EXPECT_EQ(PickRetreat(options, 1), 3);
	EXPECT_EQ(PickRetreat(std::span(options).first(2), 1), 1);
	// Needs two tiles more than it has now: from three away only the tile six away will do.
	EXPECT_EQ(PickRetreat(options, 3), 1);
	EXPECT_EQ(PickRetreat(std::span(options).first(1), 1), -1);
}

TEST(SoloPartyTactics, FightsWhatItCanHitHerosAttackersFirstAndSparesManaOnTheDying)
{
	const std::array<TargetOption, 4> options { {
	    { .id = 1, .threat = Threat::Other, .distance = 1, .attackable = true },
	    { .id = 2, .threat = Threat::Companion, .distance = 4, .attackable = true },
	    { .id = 3, .threat = Threat::Hero, .distance = 3, .attackable = false },
	    { .id = 4, .threat = Threat::Hero, .distance = 6, .attackable = true, .dying = true },
	} };
	// The hero's attacker it can hit, unless hits on their way already kill it; a companion's attacker before the nearest.
	EXPECT_EQ(PickTarget(options, false), 2);
	EXPECT_EQ(PickTarget(std::span(options).first(1), false), 1);
	const std::array<TargetOption, 2> heroFirst { {
	    { .id = 5, .threat = Threat::Other, .distance = 1, .attackable = true },
	    { .id = 6, .threat = Threat::Hero, .distance = 5, .attackable = true },
	} };
	EXPECT_EQ(PickTarget(heroFirst, false), 6);
	// With nothing in reach it goes for the hero's attacker.
	const std::array<TargetOption, 2> outOfReach { {
	    { .id = 7, .threat = Threat::Other, .distance = 2 },
	    { .id = 8, .threat = Threat::Hero, .distance = 7 },
	} };
	EXPECT_EQ(PickTarget(outOfReach, false), 8);
	// A bow still shoots a dying enemy when it is the only one; a caster waits.
	EXPECT_EQ(PickTarget(std::span(options).last(1), false), 4);
	EXPECT_EQ(PickTarget(std::span(options).last(1), true), -1);
	EXPECT_TRUE(AboutToDie(64, 64));
	EXPECT_FALSE(AboutToDie(65, 64));
	EXPECT_FALSE(AboutToDie(0, 0));
}

} // namespace
} // namespace devilution::party_tactics

/**
 * @file solo_party_tactics.hpp
 *
 * The companions' fighting judgement (solo_party.inc), free of game state so it can be unit tested: when a companion
 * drinks, steps back or stops engaging to stay alive, where it steps back to, and which enemy it fights.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string_view>
#include <tuple>

namespace devilution::party_tactics {

/** Life thresholds, in percent of the companion's maximum life. */
/** It drinks a healing potion below this... */
constexpr int DrinkLifePercent = 40;
/** ...or below this with two or more enemies in reach. */
constexpr int SwarmedDrinkLifePercent = 60;
/** A ranged companion this hurt also steps back from an enemy two tiles away, not only from one in reach. */
constexpr int RetreatLifePercent = 50;
/** With no healing potion left it stops engaging below this... */
constexpr int RecoverLifePercent = 30;
/** ...until it is back to this (a potion picked up, a level change, healing from the hero). */
constexpr int HealedLifePercent = 60;
/** Default game tick rate when none is supplied. */
constexpr uint32_t DefaultTps = 20;
/** One potion at a time: the next only this many ticks after the last (1.5 seconds of game time). */
constexpr uint32_t DrinkGapTicks(uint32_t tps = DefaultTps)
{
	return (tps != 0 ? tps : DefaultTps) * 3 / 2;
}
/** How many ticks `party state` keeps saying a companion drank (1 second of game time). */
constexpr uint32_t DrinkShownTicks(uint32_t tps = DefaultTps)
{
	return tps != 0 ? tps : DefaultTps;
}

/** What a companion knows about its own survival this frame. */
struct Vitals {
	/** Life and maximum life, in any one unit. */
	int life = 0;
	int maxLife = 1;
	int mana = 0;
	/** The mana its attack spell needs; 0 when its attacks cost nothing. */
	int spellCost = 0;
	bool healingPotion = false;
	bool manaPotion = false;
	/** It fights from a distance (bow, spells), so an enemy in reach is a reason to step back. */
	bool ranged = false;
	/** Enemies next to it. */
	int inReach = 0;
	/** Walking distance to the nearest enemy (large when there is none). */
	int nearestEnemy = 99;
};

enum class Reflex : uint8_t {
	None,
	DrinkHealing,
	DrinkMana,
	/** Step away from the enemies, toward the hero. */
	Retreat,
	/** Badly hurt with nothing to drink: stay by the hero and do not engage. */
	Recover,
};

constexpr std::string_view ReflexName(Reflex reflex)
{
	switch (reflex) {
	case Reflex::DrinkHealing: return "drink";
	case Reflex::DrinkMana: return "drink-mana";
	case Reflex::Retreat: return "retreat";
	case Reflex::Recover: return "recover";
	default: return "";
	}
}

/** What the reflexes remember between frames. */
struct ReflexMemory {
	/** Too hurt to engage, until HealedLifePercent. */
	bool recovering = false;
	bool drank = false;
	uint32_t drankAt = 0;
	/** It stepped back and has not attacked since: in reach again, it fights back once before stepping back again. */
	bool retreated = false;

	constexpr void Drank(uint32_t tick)
	{
		drank = true;
		drankAt = tick;
	}
	[[nodiscard]] constexpr bool MayDrink(uint32_t tick, uint32_t tps = DefaultTps) const { return !drank || tick - drankAt >= DrinkGapTicks(tps); }
	[[nodiscard]] constexpr bool ShowsDrink(uint32_t tick, uint32_t tps = DefaultTps) const { return drank && tick - drankAt < DrinkShownTicks(tps); }
};

constexpr int LifePercent(const Vitals &v)
{
	return v.maxLife > 0 ? v.life * 100 / v.maxLife : 100;
}

/**
 * The reflex a companion follows now, before any order or Awaken step: drink when hurt (mana when a caster is out of
 * it with enemies about), stop engaging when badly hurt with nothing to drink, and for a ranged companion step back out
 * of reach. Updates `memory.recovering`; the caller records drinks and retreats.
 */
constexpr Reflex ChooseReflex(const Vitals &v, ReflexMemory &memory, uint32_t tick, uint32_t tps = DefaultTps)
{
	const int life = LifePercent(v);
	if (memory.recovering && life >= HealedLifePercent)
		memory.recovering = false;
	const bool mayDrink = memory.MayDrink(tick, tps);
	if (v.healingPotion && mayDrink && (life < DrinkLifePercent || (v.inReach >= 2 && life < SwarmedDrinkLifePercent)))
		return Reflex::DrinkHealing;
	if (v.spellCost > 0 && v.mana < v.spellCost && v.manaPotion && mayDrink && v.nearestEnemy <= 10)
		return Reflex::DrinkMana;
	if (life < RecoverLifePercent && !v.healingPotion)
		memory.recovering = true;
	if (memory.recovering)
		return v.nearestEnemy <= 3 ? Reflex::Retreat : Reflex::Recover;
	if (v.ranged && (v.inReach > 0 || (life < RetreatLifePercent && v.nearestEnemy <= 2))
	    && (!memory.retreated || life < RetreatLifePercent))
		return Reflex::Retreat;
	return Reflex::None;
}

/** A tile a companion could step back to. */
struct RetreatOption {
	/** Walking distance from the tile to the nearest enemy. */
	int enemyDistance = 0;
	/** Walking distance from the tile to the hero. */
	int heroDistance = 0;
	/** Walking distance from the companion to the tile. */
	int steps = 0;
};

/** Enemies this far away are far enough: past it, a tile nearer the hero is better. */
constexpr int SafeDistance = 4;

/**
 * Which of `options` to step back to, or -1 when none gets it clear: at least two tiles farther from the enemies than
 * it is now, and out of reach. The safest first (up to SafeDistance), then the one nearest the hero, then the shortest
 * walk.
 */
constexpr int PickRetreat(std::span<const RetreatOption> options, int enemyDistanceNow)
{
	const int needed = std::max(enemyDistanceNow + 2, 3);
	int best = -1;
	const auto key = [](const RetreatOption &o) { return std::tuple { -std::min(o.enemyDistance, SafeDistance), o.heroDistance, o.steps }; };
	for (int i = 0; i < static_cast<int>(options.size()); ++i) {
		if (options[i].enemyDistance < needed)
			continue;
		if (best < 0 || key(options[i]) < key(options[best]))
			best = i;
	}
	return best;
}

/** Whom an enemy is attacking. */
enum class Threat : uint8_t {
	Hero,
	Companion,
	Other,
};

/** An enemy a companion could fight. */
struct TargetOption {
	int id = -1;
	Threat threat = Threat::Other;
	/** Walking distance from the companion. */
	int distance = 0;
	/** It can attack it from where it stands (a clear shot, or in reach for melee). */
	bool attackable = false;
	/** Hits already on their way (an arrow or bolt in flight, the hero's swing) will kill it. */
	bool dying = false;
};

/** Whether hits on their way, `incoming` damage in all, kill an enemy with `life` left (the same unit). */
constexpr bool AboutToDie(int life, int incoming)
{
	return incoming > 0 && incoming >= life;
}

/**
 * The enemy to fight, or -1. One it can attack from where it stands first (a companion that has to walk to its target
 * stops fighting meanwhile), then one not about to die anyway, then enemies attacking the hero, then those attacking a
 * companion, then the rest, the nearest first. A caster never spends mana on an enemy about to die.
 */
constexpr int PickTarget(std::span<const TargetOption> options, bool caster)
{
	int best = -1;
	const auto key = [](const TargetOption &o) { return std::tuple { !o.attackable, o.dying, static_cast<int>(o.threat), o.distance, o.id }; };
	for (int i = 0; i < static_cast<int>(options.size()); ++i) {
		if (caster && options[i].dying)
			continue;
		if (best < 0 || key(options[i]) < key(options[best]))
			best = i;
	}
	return best < 0 ? -1 : options[best].id;
}

} // namespace devilution::party_tactics

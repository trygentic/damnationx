/**
 * @file hireling_rules.hpp
 *
 * The rules behind the companions Ogden hires out in the campaign (hirelings.inc), free of game state so they can be
 * unit tested: what a companion costs, where its stat points go as it levels with the hero, which gear it carries and
 * what it keeps on its belt.
 */
#pragma once

#include <array>
#include <cstddef>
#include <span>

namespace devilution::hireling_rules {

/** Companions a single-player hero can have hired at once. */
inline constexpr size_t MaxHired = 2;

/**
 * Ogden's price for a companion of `level` (always the hero's level). 80 gold at level 1, so a new hero, who starts
 * with 100, can afford one; 1,520 at level 10, 5,020 at level 20.
 */
constexpr int HirePrice(int level)
{
	if (level < 1)
		level = 1;
	return 10 * level * level + 50 * level + 20;
}

/** Strength, magic, dexterity, vitality: the order of every per-stat array here, as CharacterAttribute. */
using Stats = std::array<int, 4>;

/** How a class shares its stat points out, in parts per stat. */
inline constexpr Stats WarriorShares { 5, 0, 2, 3 };
inline constexpr Stats RogueShares { 2, 0, 5, 3 };
inline constexpr Stats SorcererShares { 1, 5, 1, 3 };

/**
 * Where `points` stat points go. `gained` is what each stat has already been given above the class's start, `room` how
 * much more each can take before its class maximum. Each point goes to the stat furthest behind its share, so the
 * stats keep the class's proportions however the points arrive (one level at a time or forty at once). Once every
 * shared stat is full, the rest go to whichever stats still have room. Returns the points added to each stat.
 */
constexpr Stats AllocateStatPoints(const Stats &shares, Stats gained, Stats room, int points)
{
	Stats added {};
	for (; points > 0; --points) {
		int best = -1;
		for (int i = 0; i < 4; ++i) {
			if (room[i] <= 0 || shares[i] <= 0)
				continue;
			// Behind its share: (gained + 1) / share is smallest. Compared without division.
			if (best < 0 || (gained[i] + 1) * shares[best] < (gained[best] + 1) * shares[i])
				best = i;
		}
		if (best < 0) {
			for (int i = 0; i < 4 && best < 0; ++i)
				if (room[i] > 0)
					best = i;
		}
		if (best < 0)
			break;
		++gained[best];
		--room[best];
		++added[best];
	}
	return added;
}

/** A base item the companion could carry: what it takes to use it, and how good it is (damage or armour). */
struct GearCandidate {
	int minLevel;
	int minStr;
	int minMag;
	int minDex;
	int score;
};

/**
 * The best candidate a companion of `level` with base `stats` can use, or -1 when it can use none. The highest score
 * wins; on a tie the earlier candidate is kept.
 */
inline int BestGear(std::span<const GearCandidate> candidates, int level, const Stats &stats)
{
	int best = -1;
	for (size_t i = 0; i < candidates.size(); ++i) {
		const GearCandidate &c = candidates[i];
		if (c.minLevel > level || c.minStr > stats[0] || c.minMag > stats[1] || c.minDex > stats[2])
			continue;
		if (best < 0 || c.score > candidates[best].score)
			best = static_cast<int>(i);
	}
	return best;
}

/** The potions a companion carries on its belt, topped up whenever it is in town. */
struct BeltLoadout {
	int healing;
	int mana;
};

constexpr BeltLoadout BeltFor(bool caster)
{
	return caster ? BeltLoadout { 3, 4 } : BeltLoadout { 4, 0 };
}

} // namespace devilution::hireling_rules

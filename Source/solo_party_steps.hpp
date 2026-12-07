/**
 * @file solo_party_steps.hpp
 *
 * The bookkeeping behind the companions' step menu (solo_party.inc), free of game state so it can be unit tested:
 * which candidate tiles the menu offers, which offered steps the bridge still accepts, and when the player hears about
 * a spell a companion cannot cast.
 */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <function_ref.hpp>

#include "engine/point.hpp"

namespace devilution::party_steps {

/**
 * Up to `count` of `candidates`, in their order, that the companion can walk to. `reachable` runs a path search, so it
 * is asked only until `count` are found.
 */
inline std::vector<Point> FirstReachable(std::span<const Point> candidates, size_t count, tl::function_ref<bool(Point)> reachable)
{
	std::vector<Point> found;
	for (const Point tile : candidates) {
		if (found.size() >= count)
			break;
		if (reachable(tile))
			found.push_back(tile);
	}
	return found;
}

/**
 * The steps the last `party state` offered one companion (the bridge words after SLOT SERIAL, such as `walk 40 52`,
 * `engage 7` or `stand`). A step taken from that menu is accepted as offered even when the world moved on in the frames
 * before it arrived: carrying it out then ends at once and says why, rather than being refused as a bad step.
 */
struct OfferedSteps {
	int serial = -1;
	uint32_t at = 0;
	std::vector<std::string> steps;

	void Offer(int menuSerial, uint32_t now, std::vector<std::string> menu)
	{
		serial = menuSerial;
		at = now;
		steps = std::move(menu);
	}

	/** Whether `step` for `stepSerial` was on the menu offered within the last `lifetimeMs`. */
	[[nodiscard]] bool Holds(int stepSerial, std::string_view step, uint32_t now, uint32_t lifetimeMs) const
	{
		return stepSerial == serial && now - at < lifetimeMs && std::find(steps.begin(), steps.end(), step) != steps.end();
	}
};

/**
 * Tells the player about a companion's spell problem (such as "out of mana") once each time it starts, never more
 * often than every MinGapMs, instead of every time the companion tries again.
 */
struct CastNotice {
	static constexpr uint32_t MinGapMs = 30000;
	/** The outcome of the last cast attempt: 0 when it worked, else the problem. */
	int problem = 0;
	bool told = false;
	uint32_t toldAt = 0;

	/** Records a cast attempt's outcome (0: it worked). True when the player should hear about it now. */
	bool Report(int outcome, uint32_t now)
	{
		const bool started = outcome != 0 && outcome != problem;
		problem = outcome;
		if (!started || (told && now - toldAt < MinGapMs))
			return false;
		told = true;
		toldAt = now;
		return true;
	}

	/** A new order from the player: the next problem is worth saying again (still no more often than MinGapMs). */
	void Rearm()
	{
		problem = 0;
	}
};

} // namespace devilution::party_steps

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
#include <optional>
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
 * `engage 7` or `stand`). A step taken from that menu is accepted as offered even when the world moved on in the ticks
 * before it arrived: carrying it out then ends at once and says why, rather than being refused as a bad step.
 */
constexpr uint32_t DefaultTps = 20;
/** Step lifetime and offered-menu validity, in seconds of game time (`3 * tps` ticks). */
constexpr uint32_t StepLifetimeSeconds = 3;

constexpr uint32_t StepLifetimeTicks(uint32_t tps = DefaultTps)
{
	return StepLifetimeSeconds * (tps != 0 ? tps : DefaultTps);
}

/** Whether an accepted step still drives the companion at `tick`: not done, for `orderSerial`, and under `3 * tps` ticks old. */
constexpr bool StepActive(bool done, int stepSerial, int orderSerial, uint32_t startTick, uint32_t tick, uint32_t tps = DefaultTps)
{
	return !done && stepSerial == orderSerial && tick - startTick < StepLifetimeTicks(tps);
}

struct OfferedSteps {
	int serial = -1;
	uint32_t atTick = 0;
	std::vector<std::string> steps;

	void Offer(int menuSerial, uint32_t tick, std::vector<std::string> menu)
	{
		serial = menuSerial;
		atTick = tick;
		steps = std::move(menu);
	}

	/** Whether `step` for `stepSerial` was on the menu offered within the last `lifetimeTicks` game ticks. */
	[[nodiscard]] bool Holds(int stepSerial, std::string_view step, uint32_t tick, uint32_t lifetimeTicks) const
	{
		return stepSerial == serial && tick - atTick < lifetimeTicks && std::find(steps.begin(), steps.end(), step) != steps.end();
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

/** The top-level fields protocol 5 adds to `party state`: the game clock, the dungeon level and which view the monster list is. */
struct PartyClock {
	uint32_t tick = 0;
	int tps = 20;
	int level = 0;
	bool setLevel = false;
};

/** The protocol 5 top-level fields (`tick`, `tps`, `level`, `setLevel`, `view`), to follow `protocol` in a `party state` reply. */
inline std::string PartyClockFields(const PartyClock &clock)
{
	return std::string(R"(,"tick":)") + std::to_string(clock.tick) + R"(,"tps":)" + std::to_string(clock.tps) + R"(,"level":)"
	    + std::to_string(clock.level) + R"(,"setLevel":)" + (clock.setLevel ? "true" : "false") + R"(,"view":"team")";
}

/**
 * A companion's `step` object: what it is, the serial it serves, whether it is over and why, and the ticks at which it
 * was accepted and ended. `endTick` is left out while the step runs.
 */
inline std::string PartyStepJson(std::string_view kind, int serial, bool done, std::string_view ended, uint32_t startTick, std::optional<uint32_t> endTick)
{
	std::string out = std::string(R"({"kind":")").append(kind).append(R"(","serial":)") + std::to_string(serial) + R"(,"done":)"
	    + (done ? "true" : "false") + R"(,"ended":")";
	out.append(ended).append(R"(","startTick":)") += std::to_string(startTick);
	if (endTick)
		out += R"(,"endTick":)" + std::to_string(*endTick);
	return out + "}";
}

} // namespace devilution::party_steps

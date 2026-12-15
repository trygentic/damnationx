#include "solo_party_steps.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>

#include <gtest/gtest.h>

#include "engine/path.h"

namespace devilution::party_steps {
namespace {

// A companion at (2,2) in a room closed off by a wall on column 5: tiles past the wall cannot be walked to.
bool Open(Point tile)
{
	return tile.x >= 0 && tile.y >= 0 && tile.x < 10 && tile.y < 10 && tile.x != 5;
}

bool Reachable(Point tile)
{
	int8_t path[MaxPathLengthPlayer];
	return Open(tile) && FindPath([](Point, Point) { return true; }, Open, { 2, 2 }, tile, path, MaxPathLengthPlayer) != 0;
}

TEST(SoloPartySteps, MenuOffersOnlyTilesTheCompanionCanWalkTo)
{
	const std::array<Point, 4> candidates { Point { 7, 2 }, Point { 3, 3 }, Point { 8, 8 }, Point { 1, 4 } };
	EXPECT_EQ(FirstReachable(candidates, 2, Reachable), (std::vector<Point> { { 3, 3 }, { 1, 4 } }));
	EXPECT_TRUE(FirstReachable(std::span(candidates).first(1), 1, Reachable).empty());
}

TEST(SoloPartySteps, MenuStopsSearchingOnceItHasEnough)
{
	int searches = 0;
	const std::array<Point, 3> candidates { Point { 3, 3 }, Point { 4, 4 }, Point { 1, 1 } };
	FirstReachable(candidates, 1, [&](Point tile) { ++searches; return Reachable(tile); });
	EXPECT_EQ(searches, 1);
}

TEST(SoloPartySteps, AnOfferedStepIsAcceptedForItsSerialWhileFresh)
{
	OfferedSteps offered;
	constexpr uint32_t Tps = 20;
	const uint32_t lifetime = StepLifetimeTicks(Tps);
	EXPECT_EQ(lifetime, 3U * Tps);
	offered.Offer(7, 100, { "walk 3 3", "engage 12", "stand" });
	EXPECT_TRUE(offered.Holds(7, "engage 12", 100 + lifetime - 1, lifetime));
	EXPECT_FALSE(offered.Holds(7, "engage 12", 100 + lifetime, lifetime)) << "too old";
	EXPECT_FALSE(offered.Holds(8, "engage 12", 110, lifetime)) << "another order's serial";
	EXPECT_FALSE(offered.Holds(7, "walk 9 9", 110, lifetime)) << "never offered";
}

TEST(SoloPartySteps, StepAndMenuExpireAtThreeTpsTicksAndNotWithWallTimeAlone)
{
	for (const uint32_t tps : { 20U, 30U }) {
		const uint32_t startTick = 500;
		const uint32_t lifetime = StepLifetimeTicks(tps);
		ASSERT_EQ(lifetime, 3U * tps);

		OfferedSteps offered;
		offered.Offer(4, startTick, { "walk 3 3", "engage 12", "stand" });

		// Wall time passes while the game tick is frozen: neither the step nor the menu expires.
		const auto wallBefore = std::chrono::steady_clock::now();
		std::this_thread::sleep_for(std::chrono::milliseconds(15));
		ASSERT_GT(std::chrono::steady_clock::now(), wallBefore);
		EXPECT_TRUE(StepActive(false, 4, 4, startTick, startTick, tps));
		EXPECT_TRUE(offered.Holds(4, "engage 12", startTick, lifetime));

		// Advancing game ticks with the wall clock untouched expires both at exactly 3 * tps ticks.
		EXPECT_TRUE(StepActive(false, 4, 4, startTick, startTick + 3U * tps - 1, tps));
		EXPECT_TRUE(offered.Holds(4, "engage 12", startTick + 3U * tps - 1, lifetime));
		EXPECT_FALSE(StepActive(false, 4, 4, startTick, startTick + 3U * tps, tps));
		EXPECT_FALSE(offered.Holds(4, "engage 12", startTick + 3U * tps, lifetime));

		// A finished step or one from an older serial is never active.
		EXPECT_FALSE(StepActive(true, 4, 4, startTick, startTick, tps));
		EXPECT_FALSE(StepActive(false, 4, 5, startTick, startTick, tps));
	}
	EXPECT_EQ(StepLifetimeTicks(0), 3U * DefaultTps);
}

TEST(SoloPartySteps, OutOfManaIsSaidOnceEachTimeItStartsAndNotTooOften)
{
	CastNotice notice;
	constexpr int NoMana = 1;
	EXPECT_TRUE(notice.Report(NoMana, 1000));
	EXPECT_FALSE(notice.Report(NoMana, 2000)) << "still the same problem";
	EXPECT_FALSE(notice.Report(0, 3000));
	EXPECT_FALSE(notice.Report(NoMana, 4000)) << "started again, but within MinGapMs";
	EXPECT_FALSE(notice.Report(0, 5000));
	EXPECT_TRUE(notice.Report(NoMana, 1000 + CastNotice::MinGapMs + 1));
	notice.Rearm();
	EXPECT_FALSE(notice.Report(NoMana, 1000 + CastNotice::MinGapMs + 2)) << "a new order rearms, the gap still holds";
	EXPECT_FALSE(notice.Report(NoMana, 1000 + 3 * CastNotice::MinGapMs)) << "still the same problem";
	notice.Rearm();
	EXPECT_TRUE(notice.Report(NoMana, 1000 + 5 * CastNotice::MinGapMs)) << "after a new order the same problem is said again";
}

TEST(SoloPartySteps, Protocol5ReplyCarriesTheGameClockAndLevel)
{
	const std::string reply = R"({"ok":true,"protocol":4)" + PartyClockFields({ .tick = 1234, .tps = 20, .level = 2, .setLevel = false }) + R"(,"policy":"authored-solo"})";
	EXPECT_EQ(reply, R"({"ok":true,"protocol":4,"tick":1234,"tps":20,"level":2,"setLevel":false,"view":"team","policy":"authored-solo"})");
	EXPECT_NE(PartyClockFields({ .tick = 0, .tps = 30, .level = 0, .setLevel = true }).find(R"("tps":30,"level":0,"setLevel":true)"), std::string::npos);
}

TEST(SoloPartySteps, AStepSaysWhenItStartedAndOnlyOnceOverWhenItEnded)
{
	EXPECT_EQ(PartyStepJson("walk", 7, false, "", 100, std::nullopt), R"({"kind":"walk","serial":7,"done":false,"ended":"","startTick":100})");
	EXPECT_EQ(PartyStepJson("engage", 7, true, "target-gone", 100, 160), R"({"kind":"engage","serial":7,"done":true,"ended":"target-gone","startTick":100,"endTick":160})");
}

} // namespace
} // namespace devilution::party_steps

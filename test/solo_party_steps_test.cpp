#include "solo_party_steps.hpp"

#include <array>
#include <cstdint>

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
	offered.Offer(7, 1000, { "walk 3 3", "engage 12", "stand" });
	EXPECT_TRUE(offered.Holds(7, "engage 12", 3999, 3000));
	EXPECT_FALSE(offered.Holds(7, "engage 12", 4000, 3000)) << "too old";
	EXPECT_FALSE(offered.Holds(8, "engage 12", 1500, 3000)) << "another order's serial";
	EXPECT_FALSE(offered.Holds(7, "walk 9 9", 1500, 3000)) << "never offered";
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

} // namespace
} // namespace devilution::party_steps

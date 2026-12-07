#include <gtest/gtest.h>

#include "options.h"

namespace devilution {
namespace {

// Settings > Network > Share Usage Statistics under the Unrest Terms of Service (usage_metrics.cpp).
TEST(OptionLockTest, LockedBooleanShowsItsLockedValueAndKeepsTheStoredOne)
{
	OptionEntryBoolean option("Share Usage Statistics", OptionEntryFlags::None, "Share Usage Statistics", "", false);
	EXPECT_FALSE(option.IsLocked());
	EXPECT_TRUE(option.GetLockNote().empty());
	EXPECT_EQ(option.GetValueDescription(), "OFF");

	int changes = 0;
	auto countChange = [&changes]() { ++changes; };
	option.SetValueChangedCallback(countChange);

	option.Lock(true, "Required by the Unrest Terms of Service");
	EXPECT_TRUE(option.IsLocked());
	EXPECT_EQ(option.GetLockNote(), "Required by the Unrest Terms of Service");
	EXPECT_EQ(option.GetValueDescription(), "ON");
	EXPECT_FALSE(*option); // the player's own choice, which is what gets saved

	// The Settings menu toggles with SetValue(!*option): nothing changes and nobody is told.
	option.SetValue(!*option);
	option.SetValue(false);
	EXPECT_FALSE(*option);
	EXPECT_EQ(option.GetValueDescription(), "ON");
	EXPECT_EQ(changes, 0);
}

TEST(OptionLockTest, UnlockedBooleanStillChanges)
{
	OptionEntryBoolean option("Share Usage Statistics", OptionEntryFlags::None, "Share Usage Statistics", "", false);
	option.SetValue(true);
	EXPECT_TRUE(*option);
	EXPECT_EQ(option.GetValueDescription(), "ON");
	option.SetValue(false);
	EXPECT_FALSE(*option);
	EXPECT_EQ(option.GetValueDescription(), "OFF");
}

} // namespace
} // namespace devilution

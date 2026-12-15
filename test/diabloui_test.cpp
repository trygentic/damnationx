#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "DiabloUI/diabloui.h"
#include "utils/sdl_geometry.h"

namespace devilution {

void DrawSelector(const SDL_Rect &rect); // diabloui.cpp, not in a header

namespace {

// Sentry DAMNATIONX-B and -C: on one Mac every start crashed in the main menu, because the logo art had not loaded
// and the menu drew it anyway (a null sprite list). Menu art that failed to load is now left out.
TEST(DiabloUiTest, MenusLeaveOutArtThatFailedToLoad)
{
	ArtLogo = std::nullopt;
	ArtFocus = {};

	std::vector<std::unique_ptr<UiItemBase>> dialog;
	UiAddLogo(&dialog, 0);
	EXPECT_TRUE(dialog.empty());

	// Returns before drawing: without the check it read the missing focus art.
	DrawSelector(MakeSdlRect(0, 0, 100, 42));
	DrawSelector(MakeSdlRect(0, 0, 100, 20));
}

} // namespace
} // namespace devilution

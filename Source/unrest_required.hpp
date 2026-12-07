#pragma once

#include <string_view>

namespace devilution {

/**
 * With the DAMNATION_REQUIRE_UNREST build option, the game starts only with a valid token from the
 * DamnationX launcher (utils/unrest_launch.hpp); without one it says that DamnationX starts from the
 * Unrest launcher, offers its download and returns false. Debug, browser and Android builds and
 * exempt runs (headless and --bot-* runs) never require it.
 *
 * A valid token is deleted whenever it is given, enforced or not.
 */
bool RequireUnrestLaunch(std::string_view tokenPath, bool exempt);

} // namespace devilution

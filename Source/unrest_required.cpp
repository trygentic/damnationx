#include "unrest_required.hpp"

#include <cstdio>
#include <string>

#ifdef USE_SDL3
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_misc.h>
#else
#include <SDL.h>
#endif

#include "utils/unrest_launch.hpp"

// Source/CMakeLists.txt defines DAMNATION_REQUIRE_UNREST for this file only.
#if defined(DAMNATION_REQUIRE_UNREST) && !defined(_DEBUG) && !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
#define DAMNATION_ENFORCE_UNREST
#endif

namespace devilution {

namespace {

#ifdef DAMNATION_ENFORCE_UNREST
/** unrest_nextjs `/download`: starts the Unrest launcher installer for the visitor's platform. */
constexpr char DownloadUrl[] = "https://www.unrest.ai/download";
/** "Update" too: an Unrest from before the launch token cannot start DamnationX. */
constexpr char Message[] = "DamnationX now starts from the Unrest launcher. Install or update Unrest, then play DamnationX from there.";

void ShowStartFromUnrest()
{
	std::fprintf(stderr, "%s %s\n", Message, DownloadUrl);
#ifndef USE_SDL1
	const SDL_MessageBoxButtonData buttons[] = {
		{ SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Download Unrest" },
		{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit" },
	};
	const SDL_MessageBoxData box { SDL_MESSAGEBOX_INFORMATION, nullptr, "DamnationX", Message, 2, buttons, nullptr };
	int button = 0;
#ifdef USE_SDL3
	if (SDL_ShowMessageBox(&box, &button) && button == 1) SDL_OpenURL(DownloadUrl);
#elif SDL_VERSION_ATLEAST(2, 0, 14)
	if (SDL_ShowMessageBox(&box, &button) == 0 && button == 1) SDL_OpenURL(DownloadUrl);
#else
	SDL_ShowMessageBox(&box, &button);
#endif
#endif
}
#endif

} // namespace

bool RequireUnrestLaunch(std::string_view tokenPath, bool exempt)
{
	const bool accepted = !tokenPath.empty()
	    && AcceptUnrestLaunchToken(std::string(tokenPath), UnixTimeMs()) == UnrestLaunchToken::Accepted;
#ifdef DAMNATION_ENFORCE_UNREST
	if (accepted || exempt) return true;
	ShowStartFromUnrest();
	return false;
#else
	(void)accepted;
	(void)exempt;
	return true;
#endif
}

} // namespace devilution

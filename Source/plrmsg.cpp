/**
 * @file plrmsg.cpp
 *
 * Implementation of functionality for printing the ingame chat messages.
 */
#include "plrmsg.h"
#ifdef DAMNATION_DEBUG_BRIDGE
#include "debug_bridge.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstdint>

#ifdef USE_SDL3
#include <SDL3/SDL_timer.h>
#else
#include <SDL.h>
#endif

#include "control/control.hpp"
#include "engine/render/primitive_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/render/ui_scale.hpp"
#include "host/host_hooks.hpp"
#include "inv.h"
#include "qol/chatlog.h"
#include "qol/stash.h"
#include "utils/algorithm/container.hpp"
#include "utils/format.hpp"
#include "utils/language.h"
#include "utils/utf8.hpp"

namespace devilution {

namespace {

struct PlayerMessage {
	/** Time message was received */
	uint32_t time;
	/** The default text color */
	UiFlags style;
	/** The text message to display on screen */
	std::string text;
	/** Length of first portion of text that should be rendered in gold */
	size_t prefixLength;
	/** The line height of the text */
	int lineHeight;
};

std::array<PlayerMessage, 8> Messages;

int CountLinesOfText(std::string_view text)
{
	return static_cast<int>(1 + c_count(text, '\n'));
}

PlayerMessage &GetNextMessage()
{
	std::move_backward(Messages.begin(), Messages.end() - 1, Messages.end()); // Push back older messages

	return Messages.front();
}

} // namespace

void DelayPlrMessages(uint32_t delayTime)
{
	for (PlayerMessage &message : Messages)
		message.time += delayTime;
}

void EventPlrMsg(std::string_view text, UiFlags style)
{
	PlayerMessage &message = GetNextMessage();

	message.style = style;
	message.time = SDL_GetTicks();
	message.text = std::string(text);
	message.prefixLength = 0;
	message.lineHeight = GetLineHeight(message.text, GameFont12) + 3;
	AddMessageToChatLog(text);
}

void SendPlrMsg(Player &player, std::string_view text)
{
#ifdef DAMNATION_DEBUG_BRIDGE
	debug_bridge::RecordChat(player.getId(), text);
#endif
	PlayerMessage &message = GetNextMessage();

	const std::string from = FormatRuntime(_("{:s} (lvl {:d}): "), player._pName, player.getCharacterLevel());

	message.style = UiFlags::ColorWhite;
	message.time = SDL_GetTicks();
	message.text = from + std::string(text);
	message.prefixLength = from.size();
	message.lineHeight = GetLineHeight(message.text, GameFont12) + 3;
	AddMessageToChatLog(text, &player);
}

void InitPlrMsg()
{
#ifdef DAMNATION_DEBUG_BRIDGE
	debug_bridge::ResetChat();
#endif
	Messages = {};
}

void DrawPlrMsg(const Surface &out)
{
	if (ChatLogFlag)
		return;

	int x = 10;
	// The host's replacement HUD starts slightly above the native panel boundary.
	int y = GetMainPanel().position.y - (host::HideHud ? 38 : 13);
	int width = GetUiWidth() - 20;

	if (!ChatFlag && IsLeftPanelOpen()) {
		x += GetLeftPanel().position.x + GetLeftPanel().size.width;
		width -= GetLeftPanel().size.width;
	}
	if (!ChatFlag && IsRightPanelOpen())
		width -= GetUiWidth() - GetRightPanel().position.x;

	if (width < 300)
		return;

	width = std::min(540, width);

	for (const PlayerMessage &message : Messages) {
		if (message.text.empty())
			break;
		if (!ChatFlag && SDL_GetTicks() - message.time >= 10000)
			break;

		std::string text = WordWrapString(message.text, width);
		const int chatlines = CountLinesOfText(text);
		y -= message.lineHeight * chatlines;

		DrawHalfTransparentRectTo(out, x - 3, y, width + 6, message.lineHeight * chatlines);

		// Word wrapping can insert newlines (or replace spaces) before the player-name prefix ends.
		// The offset in the original message is therefore not an offset into the wrapped text.
		const size_t wrappedPrefixLength = std::min(text.size(),
		    WordWrapString(std::string_view(message.text).substr(0, message.prefixLength), width).size());
		std::array<DrawStringFormatArg, 2> args {
			DrawStringFormatArg { std::string_view(text.data(), wrappedPrefixLength), UiFlags::ColorWhitegold },
			DrawStringFormatArg { std::string_view(text.data() + wrappedPrefixLength, text.size() - wrappedPrefixLength), message.style }
		};
		DrawStringWithColors(out, "{:s}{:s}", args.data(), args.size(), { { x, y }, { width, 0 } },
		    { .flags = UiFlags::None, .lineHeight = message.lineHeight });
	}
}

} // namespace devilution

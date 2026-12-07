/**
 * @file usage_terms.hpp
 *
 * Who decides whether usage statistics are sent (usage_metrics.cpp), free of game state so it can be unit tested.
 *
 * The Unrest launcher starts a product only after the player accepted its Terms of Service, which make statistics a
 * condition of use. It then sets UNREST_TERMS_ACCEPTED to the accepted terms version and UNREST_USAGE_INSTALL_ID to
 * its install id for the player. With both valid, statistics are on, the game does not ask, and batches carry
 * Unrest's id. Without them (a direct launch, the browser build, an older Unrest) the player's own answer decides.
 * Bots, headless companions, demos, the Survivors playtest and DAMNATIONX_USAGE_STATS=0 never send, Unrest or not.
 */
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace devilution::usage_metrics {

/** The Terms of Service version the player accepted in Unrest, a positive decimal integer. */
inline constexpr const char *UnrestTermsAcceptedVariable = "UNREST_TERMS_ACCEPTED";
/** Unrest's usage install id for the player, 32 lowercase hex digits. */
inline constexpr const char *UnrestInstallIdVariable = "UNREST_USAGE_INSTALL_ID";

/** 32 lowercase hex digits, the only install id the lobby accepts. */
constexpr bool ValidInstallId(std::string_view id)
{
	if (id.size() != 32)
		return false;
	for (const char ch : id) {
		if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
			return false;
	}
	return true;
}

/** A positive decimal integer with no sign, spaces or leading zeros that fits in an int; nullopt for anything else. */
constexpr std::optional<int> ParseTermsVersion(std::string_view text)
{
	if (text.empty() || text.size() > 9 || text.front() == '0')
		return std::nullopt;
	int value = 0;
	for (const char ch : text) {
		if (ch < '0' || ch > '9')
			return std::nullopt;
		value = value * 10 + (ch - '0');
	}
	return value;
}

/** What Unrest passed to a game started after its Terms of Service were accepted. */
struct UnrestTerms {
	int version;
	std::string installId;
};

/**
 * Reads the two Unrest variables (nullptr when unset). Both must be valid: anything else, including one of them alone,
 * is treated as a launch from outside Unrest.
 */
inline std::optional<UnrestTerms> ParseUnrestTerms(const char *termsAccepted, const char *installId)
{
	if (termsAccepted == nullptr || installId == nullptr || !ValidInstallId(installId))
		return std::nullopt;
	const std::optional<int> version = ParseTermsVersion(termsAccepted);
	if (!version)
		return std::nullopt;
	return UnrestTerms { *version, installId };
}

enum class UsageSource : uint8_t {
	/** Not a player (a bot, headless companion, demo, the Survivors playtest) or DAMNATIONX_USAGE_STATS=0. */
	Excluded,
	/** Started from Unrest after its Terms of Service were accepted. */
	UnrestTerms,
	/** Everything else: the player's own answer and Settings toggle. */
	Player,
};

struct UsageDecision {
	UsageSource source;
	/** Record and send statistics. */
	bool send;
	/** Show the first-run question. */
	bool ask;
	/** Show the Settings toggle on and locked; the player's own choice in diablo.ini stays untouched. */
	bool locked;
};

/**
 * Exclusions first, then Unrest's terms, then the player's own choice.
 * @param excluded Not a player, or DAMNATIONX_USAGE_STATS=0.
 * @param unrestTerms Valid Unrest variables (ParseUnrestTerms).
 * @param answered The player answered the current version of the question.
 * @param shares The player's Settings toggle.
 */
constexpr UsageDecision DecideUsage(bool excluded, bool unrestTerms, bool answered, bool shares)
{
	if (excluded)
		return { UsageSource::Excluded, false, false, false };
	if (unrestTerms)
		return { UsageSource::UnrestTerms, true, false, true };
	return { UsageSource::Player, answered && shares, !answered, false };
}

} // namespace devilution::usage_metrics

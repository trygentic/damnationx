#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace devilution {

/**
 * Starting DamnationX through the Unrest launcher, so that Unrest counts its players.
 *
 * The DamnationX launcher starts the game with `--unrest-launch=<absolute path>`. The file holds
 * `{"v":1,"productId":"damnationx","nonce":"<32 lowercase hex>","createdAtMs":<unix ms>}` and is
 * accepted only if it exists, is at most 64 KiB of UTF-8, parses, `v` is 1, `productId` is
 * `damnationx`, `nonce` is 32 lowercase hex digits and it is 0 to 120 seconds old (5 seconds of clock
 * skew allowed). An accepted file is then deleted. The launcher checks the
 * token Unrest starts it with by the same rule (tools/launcher/src/unrest_launch.rs).
 */
enum class UnrestLaunchToken : uint8_t {
	Accepted,
	Unreadable,
	Malformed,
	WrongVersion,
	WrongProduct,
	Expired,
};

inline constexpr std::string_view UnrestLaunchArgument = "--unrest-launch=";

/** The token rule, on the file's text. */
UnrestLaunchToken CheckUnrestLaunchToken(std::string_view json, int64_t nowMs);

/** Reads the token file, checks it and deletes it once accepted (best effort). */
UnrestLaunchToken AcceptUnrestLaunchToken(const std::string &path, int64_t nowMs);

/** Milliseconds since the Unix epoch. */
int64_t UnixTimeMs();

/** The path in the last `--unrest-launch=<path>` argument, or empty. */
std::string_view UnrestLaunchTokenPath(int argc, char **argv);

/** A run that opens no game for a player: `--headless`, `--bot-*` or `--import-d2-sounds`. */
bool IsUnattendedRun(int argc, char **argv);

} // namespace devilution

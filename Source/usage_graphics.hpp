#pragma once
/**
 * @file usage_graphics.hpp
 *
 * The graphics snapshot of usage statistics (usage_metrics.cpp): the renderer, the art and where it comes from, the
 * window, the graphics options and the GPU. It goes with `session_start` and as a `graphics` event when any of it
 * changes. Every value is an enum, a boolean, a bounded number or short text limited to letters, digits, spaces and
 * `._()+/-`, so nothing in it needs escaping; the lobby accepts exactly these fields (tools/lobby/src/usage.rs).
 *
 * Everything but CurrentGraphics and SetHostGraphics is header-only and free of game state, so
 * test/usage_graphics_test.cpp checks it on its own.
 */

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace devilution::usage_metrics {

struct GraphicsSnapshot {
	std::string_view runtime = "classic";     // classic | toxoid
	std::string_view renderer = "classic_2d"; // classic_2d | hd_2d | world_3d
	bool hdGraphics = false;
	bool warrior3d = false;
	bool rogue3d = false;
	bool sorcerer3d = false;
	bool hdPack = false;
	std::string hdPackVersion;
	bool d2rEnvironment = false;
	bool d2rUi = false;
	bool d2rPortal = false;
	bool d2rModels = false;
	std::string_view d2rSounds = "off"; // off | classic | remastered
	uint16_t windowWidth = 0;
	uint16_t windowHeight = 0;
	uint16_t drawableWidth = 0;
	uint16_t drawableHeight = 0;
	uint16_t displayWidth = 0;
	uint16_t displayHeight = 0;
	uint16_t refreshHz = 0;
	bool fullscreen = false;
	std::string_view frameLimit = "none"; // none | vsync | sleep
	std::string_view upscale = "off";     // off | nearest | linear | best | bilinear | fsr | metalfx
	uint8_t renderScale = 100;            // percent, 1..100
	bool integerScaling = false;
	bool fitToScreen = false;
	std::string_view rayTracing = "off"; // off | low | medium | high | ultra
	std::string gpuApi = "unknown";
	std::string_view gpuVendor = "unknown";
	std::string gpuName;
	std::string gpuDriver;
};

constexpr size_t MaxGpuText = 64;
constexpr size_t MaxPackVersion = 16;
constexpr size_t MaxGpuApi = 16;
constexpr uint16_t MaxPixels = 16384;
constexpr uint16_t MaxRefreshHz = 1000;
/** A changed snapshot is sent once it has held this long, so a window drag or a run of option changes is one event. */
constexpr int64_t GraphicsDebounceMs = 5000;

/** The snapshot now (usage_graphics.cpp). */
GraphicsSnapshot CurrentGraphics();

/** HostSetUsageGraphics: the Toxoid host's part of the snapshot, `key=value` lines (ApplyHostFacts). */
void SetHostGraphics(std::string_view facts);

/** Letters, digits, spaces and `._()+/-`; anything else is dropped, runs of spaces become one, at most `max` bytes. */
inline std::string PlainText(std::string_view text, size_t max)
{
	std::string out;
	for (const char c : text) {
		const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		    || std::string_view(" ._()+/-").find(c) != std::string_view::npos;
		if (!allowed || (c == ' ' && (out.empty() || out.back() == ' ')))
			continue;
		if (out.size() == max)
			break;
		out += c;
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

/** A graphics API name: lower case letters, digits and `_`, at most MaxGpuApi bytes; "unknown" when nothing is left. */
inline std::string ApiToken(std::string_view text)
{
	std::string out;
	for (const char c : text) {
		if (out.size() == MaxGpuApi)
			break;
		if (c >= 'A' && c <= 'Z')
			out += static_cast<char>(c - 'A' + 'a');
		else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')
			out += c;
	}
	return out.empty() ? "unknown" : out;
}

/** The vendor of a PCI vendor id (wgpu's AdapterInfo::vendor); nullopt when the id says nothing. */
constexpr std::optional<std::string_view> GpuVendorFromId(uint32_t id)
{
	switch (id) {
	case 0x10DE: return "nvidia";
	case 0x1002:
	case 0x1022: return "amd";
	case 0x8086: return "intel";
	case 0x106B: return "apple";
	case 0x5143: return "qualcomm";
	case 0x13B5: return "arm";
	case 0x1010: return "imagination";
	case 0x10005: return "software"; // Mesa's software rasterizers
	default: return std::nullopt;
	}
}

/** The vendor named in a GPU's name. */
inline std::string_view GpuVendorFromName(std::string_view name)
{
	std::string lower(name);
	std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
	const auto has = [&lower](std::initializer_list<std::string_view> words) {
		return std::any_of(words.begin(), words.end(), [&lower](std::string_view w) { return lower.find(w) != std::string::npos; });
	};
	if (lower.empty()) return "unknown";
	if (has({ "llvmpipe", "softpipe", "swiftshader", "software", "basic render" })) return "software";
	if (has({ "nvidia", "geforce", "quadro", "tesla" })) return "nvidia";
	if (has({ "amd", "radeon", "ati " })) return "amd";
	if (has({ "intel" })) return "intel";
	if (has({ "apple" })) return "apple";
	if (has({ "adreno", "qualcomm" })) return "qualcomm";
	if (has({ "mali" })) return "arm";
	if (has({ "powervr", "imagination" })) return "imagination";
	return "other";
}

/** The element of `allowed` equal to `value` (a view of the list's own literal), else nullopt. */
inline std::optional<std::string_view> OneOf(std::string_view value, std::initializer_list<std::string_view> allowed)
{
	for (const std::string_view a : allowed) {
		if (a == value) return a;
	}
	return std::nullopt;
}

template <typename T>
std::optional<T> Number(std::string_view text, T max)
{
	T value {};
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	if (error != std::errc {} || end != text.data() + text.size() || value > max)
		return std::nullopt;
	return value;
}

/** Host facts read at most; more lines are ignored. */
constexpr size_t MaxHostFactLines = 32;

/**
 * Applies what the Toxoid host knows and the game does not (HostSetUsageGraphics): `key=value` lines named as the
 * snapshot's fields, plus `gpuVendorId` (a PCI vendor id). Unknown keys and values out of range are ignored, so only
 * the allow-listed fields and values can get in.
 */
inline void ApplyHostFacts(GraphicsSnapshot &s, std::string_view facts)
{
	bool vendorFromId = false;
	for (size_t line = 0; line < MaxHostFactLines && !facts.empty(); ++line) {
		const size_t end = std::min(facts.find('\n'), facts.size());
		const std::string_view entry = facts.substr(0, end);
		facts.remove_prefix(std::min(end + 1, facts.size()));
		const size_t eq = entry.find('=');
		if (eq == std::string_view::npos) continue;
		const std::string_view key = entry.substr(0, eq);
		const std::string_view value = entry.substr(eq + 1);
		const auto size = [&](uint16_t &field, uint16_t max) {
			if (const auto n = Number<uint16_t>(value, max)) field = *n;
		};
		const auto flag = [&](bool &field) {
			if (value == "0" || value == "1") field = value == "1";
		};
		const auto choice = [&](std::string_view &field, std::initializer_list<std::string_view> allowed) {
			if (const auto v = OneOf(value, allowed)) field = *v;
		};
		if (key == "windowWidth") size(s.windowWidth, MaxPixels);
		else if (key == "windowHeight") size(s.windowHeight, MaxPixels);
		else if (key == "drawableWidth") size(s.drawableWidth, MaxPixels);
		else if (key == "drawableHeight") size(s.drawableHeight, MaxPixels);
		else if (key == "displayWidth") size(s.displayWidth, MaxPixels);
		else if (key == "displayHeight") size(s.displayHeight, MaxPixels);
		else if (key == "refreshHz") size(s.refreshHz, MaxRefreshHz);
		else if (key == "fullscreen") flag(s.fullscreen);
		else if (key == "integerScaling") flag(s.integerScaling);
		else if (key == "d2rEnvironment") flag(s.d2rEnvironment);
		else if (key == "d2rUi") flag(s.d2rUi);
		else if (key == "d2rPortal") flag(s.d2rPortal);
		else if (key == "d2rModels") flag(s.d2rModels);
		else if (key == "frameLimit") choice(s.frameLimit, { "none", "vsync", "sleep" });
		else if (key == "upscale") choice(s.upscale, { "off", "bilinear", "fsr", "metalfx" });
		else if (key == "rayTracing") choice(s.rayTracing, { "off", "low", "medium", "high", "ultra" });
		else if (key == "renderScale") {
			if (const auto n = Number<uint8_t>(value, 100); n && *n >= 1) s.renderScale = *n;
		} else if (key == "hdPackVersion") s.hdPackVersion = PlainText(value, MaxPackVersion);
		else if (key == "gpuApi") s.gpuApi = ApiToken(value);
		else if (key == "gpuName") s.gpuName = PlainText(value, MaxGpuText);
		else if (key == "gpuDriver") s.gpuDriver = PlainText(value, MaxGpuText);
		else if (key == "gpuVendorId") {
			if (const auto id = Number<uint32_t>(value, UINT32_MAX)) {
				if (const auto vendor = GpuVendorFromId(*id)) {
					s.gpuVendor = *vendor;
					vendorFromId = true;
				}
			}
		}
	}
	if (!vendorFromId)
		s.gpuVendor = GpuVendorFromName(s.gpuName);
}

/** The snapshot as the lobby's `graphics` object, fields in a fixed order. */
inline std::string ToJson(const GraphicsSnapshot &s)
{
	return std::format(R"({{"runtime":"{}","renderer":"{}","hdGraphics":{},"warrior3d":{},"rogue3d":{},"sorcerer3d":{},)"
	                   R"("hdPack":{},"hdPackVersion":"{}","d2rEnvironment":{},"d2rUi":{},"d2rPortal":{},"d2rModels":{},)"
	                   R"("d2rSounds":"{}","windowWidth":{},"windowHeight":{},"drawableWidth":{},"drawableHeight":{},)"
	                   R"("displayWidth":{},"displayHeight":{},"refreshHz":{},"fullscreen":{},"frameLimit":"{}",)"
	                   R"("upscale":"{}","renderScale":{},"integerScaling":{},"fitToScreen":{},"rayTracing":"{}",)"
	                   R"("gpuApi":"{}","gpuVendor":"{}","gpuName":"{}","gpuDriver":"{}"}})",
	    s.runtime, s.renderer, s.hdGraphics, s.warrior3d, s.rogue3d, s.sorcerer3d,
	    s.hdPack, PlainText(s.hdPackVersion, MaxPackVersion), s.d2rEnvironment, s.d2rUi, s.d2rPortal, s.d2rModels,
	    s.d2rSounds, std::min(s.windowWidth, MaxPixels), std::min(s.windowHeight, MaxPixels),
	    std::min(s.drawableWidth, MaxPixels), std::min(s.drawableHeight, MaxPixels),
	    std::min(s.displayWidth, MaxPixels), std::min(s.displayHeight, MaxPixels), std::min(s.refreshHz, MaxRefreshHz),
	    s.fullscreen, s.frameLimit, s.upscale, std::clamp<int>(s.renderScale, 1, 100), s.integerScaling, s.fitToScreen,
	    s.rayTracing, ApiToken(s.gpuApi), s.gpuVendor, PlainText(s.gpuName, MaxGpuText), PlainText(s.gpuDriver, MaxGpuText));
}

/**
 * Turns a stream of snapshots into `graphics` events: one when a snapshot differs from the last one sent and has held
 * for GraphicsDebounceMs. The event's time is when that snapshot first appeared, so play time is split where the
 * change happened.
 */
class GraphicsDebounce {
public:
	struct Change {
		std::string json;
		int64_t t;
	};

	/** The snapshot sent with session_start. */
	void Start(std::string json)
	{
		sent_ = std::move(json);
		pending_.clear();
	}

	std::optional<Change> Update(std::string json, int64_t nowMs)
	{
		if (json == sent_) {
			pending_.clear();
			return std::nullopt;
		}
		if (json != pending_) {
			pending_ = std::move(json);
			since_ = nowMs;
			return std::nullopt;
		}
		if (nowMs - since_ < GraphicsDebounceMs)
			return std::nullopt;
		sent_ = std::move(pending_);
		pending_.clear();
		return Change { sent_, since_ };
	}

private:
	std::string sent_;
	std::string pending_;
	int64_t since_ = 0;
};

} // namespace devilution::usage_metrics

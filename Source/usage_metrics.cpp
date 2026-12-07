#include "usage_metrics.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#ifdef DEVILUTIONX_LOBBY
#include "DiabloUI/selyesno.h"
#include "config.h"
#include "dvlnet/lobby_api.h"
#include "engine/demomode.h"
#include "game_mode.hpp"
#include "headless_mode.hpp"
#include "options.h"
#include "player.h"
#include "solo_party.h"
#include "survivors.h"
#include "usage_graphics.hpp"
#include "usage_terms.hpp"
#include "utils/language.h"
#include "utils/utf8.hpp"
#ifdef DAMNATION_S1_BRIDGE
#include "s1_headless.hpp"
#endif

#ifndef __EMSCRIPTEN__
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#endif

namespace devilution::usage_metrics {

#ifndef DEVILUTIONX_LOBBY
// Without the lobby client there is nowhere to send statistics, so there is nothing to ask.
void AskConsentIfNeeded() { }
void AppStarted() { }
void GameStarted() { }
void Tick() { }
void GameEnded() { }
void Shutdown() { }
#else
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto HeartbeatInterval = std::chrono::seconds(60);
constexpr auto SendInterval = std::chrono::seconds(60);
/** Events waiting for the next send; newer events are dropped when it is full. */
constexpr size_t MaxPending = 64;
/** Events per request (the lobby accepts up to 64). */
constexpr size_t MaxBatch = 32;
/** Bytes per request; the lobby refuses bodies over 16 KiB. A graphics snapshot is about 800 bytes. */
constexpr size_t MaxBatchBytes = 15 * 1024;
/** How often the graphics snapshot is rebuilt to look for a change (usage_graphics.hpp debounces it). */
constexpr auto GraphicsCheckInterval = std::chrono::seconds(1);
/** The code this build is made from. Today's game is built on DevilutionX code, so the lobby
 * holds its statistics for bug reports only; the ported game will send its own value. */
constexpr const char *Codebase = "devilutionx";
/** The consent the question asks for: statistics to find and fix bugs. Raise it when their use
 * changes, and every player is asked again before anything more is sent. */
constexpr int ConsentVersion = 1;

constexpr const char *Platform()
{
#if defined(__EMSCRIPTEN__)
	return "browser";
#elif defined(__ANDROID__)
	return "android";
#elif defined(__APPLE__) && TARGET_OS_IPHONE
	return "ios";
#elif defined(__APPLE__)
	return "macos";
#elif defined(_WIN32)
	return "windows";
#elif defined(__linux__)
	return "linux";
#else
	return "other";
#endif
}

struct Session {
	std::string id;
	const char *mode = "campaign";
	bool coop = false;
	bool ally = false;
	Clock::time_point nextHeartbeat;
	Clock::time_point nextSend;
	Clock::time_point nextGraphics;
	GraphicsDebounce graphics;
};

std::vector<std::string> Pending;
Session Current;

bool Available()
{
	// Headless companions, rendered bots, demo playback and the autonomous playtest are not
	// players. DAMNATIONX_USAGE_STATS=0 turns statistics and the question off for automation.
	// Command line flags are parsed before the first call, so this is decided once.
	static const bool available = [] {
		const char *setting = std::getenv("DAMNATIONX_USAGE_STATS");
		return !HeadlessMode && !demo::IsRunning() && !demo::IsRecording()
#ifdef DAMNATION_S1_BRIDGE
		    && !s1_headless::Rendered()
#endif
		    && std::getenv("DAMNATIONX_SURVIVORS_PLAYTEST") == nullptr
		    && (setting == nullptr || std::string_view(setting) != "0");
	}();
	return available;
}

/** The player answered the question for this ConsentVersion or a later one. */
bool ConsentCurrent()
{
	const auto &network = GetOptions().Network;
	return *network.usageStatsAsked && *network.usageStatsConsentVersion >= ConsentVersion;
}

/**
 * Unrest's terms version and install id, when the Unrest launcher started the game after the player accepted its
 * Terms of Service (usage_terms.hpp). Read once; neither is ever written to diablo.ini.
 */
const std::optional<UnrestTerms> &Unrest()
{
	static const std::optional<UnrestTerms> terms = ParseUnrestTerms(std::getenv(UnrestTermsAcceptedVariable), std::getenv(UnrestInstallIdVariable));
	return terms;
}

UsageDecision Decision()
{
	return DecideUsage(!Available(), Unrest().has_value(), ConsentCurrent(), *GetOptions().Network.shareUsageStats);
}

bool Enabled()
{
	return Decision().send;
}

std::string RandomHex(size_t length)
{
	std::random_device device;
	std::string result;
	while (result.size() < length)
		result += std::format("{:08x}", static_cast<uint32_t>(device()));
	result.resize(length);
	return result;
}

int64_t WallMilliseconds()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

/**
 * The hook for the ally's on/off state. In the campaign, on from the first hire until the last companion is dismissed;
 * in Survivors, while the launcher toggle's pair is in the game.
 */
bool AllyOn()
{
	if (HirelingsEnabled())
		return IsHired(1) || IsHired(2);
	return AwakenSoloPartyAvailable() && (IsAwakenSoloCompanion(Players[1]) || IsAwakenSoloCompanion(Players[2]));
}

void Push(std::string event)
{
	if (Pending.size() < MaxPending)
		Pending.push_back(std::move(event));
}

/** `graphics` is a snapshot's JSON (session_start and graphics events); `t` is now unless given. */
void PushSessionEvent(std::string_view type, std::string_view graphics = {}, int64_t t = 0)
{
	std::string event = std::format(R"({{"type":"{}","t":{},"session":"{}","mode":"{}","coop":{},"ally":{})",
	    type, t != 0 ? t : WallMilliseconds(), Current.id, Current.mode, Current.coop, Current.ally);
	if (!graphics.empty())
		event += std::format(R"(,"graphics":{})", graphics);
	Push(event + "}");
}

#ifndef __EMSCRIPTEN__
/** One worker thread posts batches; each request gives up after the lobby client's timeout.
 * StopSender ends it before the process exits. */
struct Sender {
	std::mutex mutex;
	/** The worker waits here for a batch or the stop. */
	std::condition_variable wake;
	/** The main thread waits here for the outbox to empty or the worker to exit. */
	std::condition_variable idle;
	std::deque<std::string> outbox;
	bool busy = false;
	bool stopping = false;
	bool exited = false;
	net::lobby::RequestStop request;
	std::thread thread;
};
Sender *TheSender = nullptr;
constexpr size_t MaxOutbox = 4;

void SenderLoop(Sender *sender)
{
	std::unique_lock lock(sender->mutex);
	for (;;) {
		sender->wake.wait(lock, [sender] { return sender->stopping || !sender->outbox.empty(); });
		if (sender->stopping)
			break;
		const std::string body = std::move(sender->outbox.front());
		sender->outbox.pop_front();
		sender->busy = true;
		lock.unlock();
		net::lobby::PostUsageEvents(body, &sender->request);
		lock.lock();
		sender->busy = false;
		sender->idle.notify_all();
	}
	sender->exited = true;
	sender->idle.notify_all();
}

void Post(std::string body)
{
	if (TheSender == nullptr) {
		TheSender = new Sender();
		TheSender->thread = std::thread(SenderLoop, TheSender);
	}
	const std::scoped_lock lock(TheSender->mutex);
	if (TheSender->outbox.size() >= MaxOutbox)
		return;
	TheSender->outbox.push_back(std::move(body));
	TheSender->wake.notify_one();
}

void WaitForSender(std::chrono::milliseconds limit)
{
	if (TheSender == nullptr)
		return;
	std::unique_lock lock(TheSender->mutex);
	TheSender->idle.wait_for(lock, limit, [] { return TheSender->outbox.empty() && !TheSender->busy; });
}

/** Forgets the batches that have not gone out yet. */
void DropOutbox()
{
	if (TheSender == nullptr)
		return;
	const std::scoped_lock lock(TheSender->mutex);
	TheSender->outbox.clear();
}

/**
 * Drops unsent batches, ends the request in flight and joins the worker, so no request is still
 * using OpenSSL or other global state when the process exits. A worker that does not exit in
 * time is still looking up the lobby's name: it is detached, returns without sending when the
 * lookup ends, and touches nothing but its Sender, which is then never freed.
 */
void StopSender()
{
	if (TheSender == nullptr)
		return;
	Sender *sender = std::exchange(TheSender, nullptr);
	{
		const std::scoped_lock lock(sender->mutex);
		sender->stopping = true;
		sender->outbox.clear();
	}
	sender->wake.notify_all();
	sender->request.Stop();
	std::unique_lock lock(sender->mutex);
	const bool exited = sender->idle.wait_for(lock, std::chrono::seconds(1), [sender] { return sender->exited; });
	lock.unlock();
	if (exited) {
		sender->thread.join();
		delete sender;
	} else {
		sender->thread.detach();
	}
}
#else
void Post(std::string body)
{
	net::lobby::PostUsageEvents(body);
}

void WaitForSender(std::chrono::milliseconds /*limit*/)
{
}

// Browser batches are already handed to fetch.
void DropOutbox()
{
}

void StopSender()
{
}
#endif

/** Forgets every event and batch that has not gone out yet. */
void DropUnsent()
{
	Pending.clear();
	DropOutbox();
}

/** The id batches carry: Unrest's under its terms, else the game's own from diablo.ini. */
std::string_view InstallId()
{
	if (Decision().source == UsageSource::UnrestTerms)
		return Unrest()->installId;
	auto &network = GetOptions().Network;
	// Made on the first send. An id that was edited by hand is replaced, since the lobby would reject
	// every batch that carries it.
	if (!ValidInstallId(network.szUsageInstallId)) {
		CopyUtf8(network.szUsageInstallId, RandomHex(32), sizeof(network.szUsageInstallId));
		SaveOptions();
	}
	return network.szUsageInstallId;
}

void Send()
{
	if (Pending.empty())
		return;
	const std::string_view installId = InstallId();
	std::string_view version = PROJECT_VERSION;
	version = version.substr(0, 64);
	const char *consent = Decision().source == UsageSource::UnrestTerms ? "unrest_terms" : "opt_in";
	for (size_t next = 0; next < Pending.size();) {
		std::string body = std::format(R"({{"schema":1,"codebase":"{}","consent":"{}","installId":"{}","version":"{}","platform":"{}","events":[)",
		    Codebase, consent, installId, version, Platform());
		// At least one event per request; every event is far below the byte limit.
		for (size_t count = 0; next < Pending.size() && count < MaxBatch; ++count, ++next) {
			if (count != 0 && body.size() + Pending[next].size() + 3 > MaxBatchBytes) break;
			if (count != 0) body += ',';
			body += Pending[next];
		}
		body += "]}";
		Post(std::move(body));
	}
	Pending.clear();
}

} // namespace

void AskConsentIfNeeded()
{
	auto &network = GetOptions().Network;
	const UsageDecision decision = Decision();
	if (decision.locked) {
		// Shown on and unchangeable while Unrest's terms apply. The stored choice is left as it is, so a later
		// launch from outside Unrest behaves as before.
		network.shareUsageStats.Lock(true, N_("Required by the Unrest Terms of Service"));
	}
	if (!decision.ask)
		return;
	const bool share = UiSelHeroYesNoDialog(_("Usage statistics").data(),
	    _("Share anonymous statistics to help us find and fix bugs? No names, chat or IP addresses are kept. Change this in Settings.").data());
	network.shareUsageStats.SetValue(share);
	network.usageStatsAsked.SetValue(true);
	network.usageStatsConsentVersion.SetValue(ConsentVersion);
	SaveOptions();
}

void AppStarted()
{
	if (!Enabled())
		return;
	Push(std::format(R"({{"type":"app_start","t":{}}})", WallMilliseconds()));
	Send();
}

void GameStarted()
{
	// The Survivors camp shop runs as a game but is a menu, not play.
	if (!Enabled() || IsSurvivorsCampShop())
		return;
	Current = { };
	Current.id = RandomHex(16);
	Current.mode = IsSurvivorsMode() ? "survivors" : "campaign";
	Current.coop = gbIsMultiplayer;
	Current.ally = AllyOn();
	Current.nextHeartbeat = Clock::now() + HeartbeatInterval;
	Current.nextSend = Clock::now() + SendInterval;
	Current.nextGraphics = Clock::now() + GraphicsCheckInterval;
	std::string graphics = ToJson(CurrentGraphics());
	PushSessionEvent("session_start", graphics);
	Current.graphics.Start(std::move(graphics));
}

void Tick()
{
	if (Current.id.empty())
		return;
	if (!Enabled()) {
		// Turned off in Settings: forget the session and everything not yet sent.
		DropUnsent();
		Current = { };
		return;
	}
	if (const bool ally = AllyOn(); ally != Current.ally) {
		Current.ally = ally;
		PushSessionEvent(ally ? "ally_on" : "ally_off");
	}
	const auto now = Clock::now();
	if (now >= Current.nextGraphics) {
		Current.nextGraphics = now + GraphicsCheckInterval;
		if (auto change = Current.graphics.Update(ToJson(CurrentGraphics()), WallMilliseconds()))
			PushSessionEvent("graphics", change->json, change->t);
	}
	if (now >= Current.nextHeartbeat) {
		Current.nextHeartbeat = now + HeartbeatInterval;
		PushSessionEvent("heartbeat");
	}
	if (now >= Current.nextSend || Pending.size() >= MaxBatch) {
		Current.nextSend = now + SendInterval;
		Send();
	}
}

void GameEnded()
{
	if (Current.id.empty())
		return;
	if (Enabled()) {
		PushSessionEvent("session_end");
		Send();
	} else {
		DropUnsent();
	}
	Current = { };
}

void Shutdown()
{
	GameEnded();
	if (Enabled()) {
		Send();
		// Give the last batches a moment to go out, then end whatever is left.
		WaitForSender(std::chrono::milliseconds(1500));
	}
	StopSender();
}
#endif

} // namespace devilution::usage_metrics

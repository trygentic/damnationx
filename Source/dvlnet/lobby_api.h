#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace devilution::net::lobby {

enum class Transport { WebRtc, Relay };

void SetHostTransport(Transport transport);
Transport HostTransport();

struct Game {
	std::string id;
	std::string name;
	std::string host;
	int players = 1;
	Transport transport = Transport::Relay;
};

struct Created {
	std::string id;
	std::string hostToken;
	std::string roomToken;
};

std::string Origin();
std::string WebSocketUrl(const std::string &path);
std::string DeepLinkGameId();
std::string TakeDeepLinkGameId();
// Accepts damnationx://join/<gameId>, the argument the DamnationX launcher passes for
// `--join`; returns false for anything else. The game registers no URL scheme: join links
// (unrest://join/damnationx/<gameId>) open Unrest, which starts the launcher with `--join`.
bool SetDeepLinkUrl(std::string_view url);
void SetHostCharacter(std::string name);
std::string HostCharacter();
// Invite link (<origin>/open/<gameId>) for the last game this client created, "" before any.
std::string InviteUrl();
bool Create(const std::string &name, const std::string &host, bool isPublic, Created &created, std::string &error);
bool Join(const std::string &id, std::string &roomToken, Transport &transport, std::string &error);
bool List(std::vector<Game> &games, std::string &error);

// Lets one thread end the native requests that another thread makes with it.
struct RequestStop {
	// Ends the request in flight, if any, and makes later requests return without sending. Returns
	// at once. A request that is connecting or connected returns within milliseconds. One that is
	// still resolving the lobby's name returns when the lookup ends, and touches nothing after it
	// but this object.
	void Stop();

	std::mutex mutex;
	bool stopped = false;
	std::function<void()> stopActive;
};

// Sends one usage statistics batch to POST /api/v1/events and drops it on failure (docs/privacy.md).
// Native: blocks until the reply or a timeout, so call it off the main thread; `stop` can end it
// sooner and must outlive the call. Browser: starts a fetch and returns.
void PostUsageEvents(const std::string &body, RequestStop *stop = nullptr);

} // namespace devilution::net::lobby

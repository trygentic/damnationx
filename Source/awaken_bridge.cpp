#include "awaken_bridge.hpp"

#ifdef DAMNATION_AWAKEN_BRIDGE

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#ifdef USE_SDL3
#include <SDL3/SDL_timer.h>
#else
#include <SDL.h>
#endif

#include "solo_party.h"
#include "utils/log.hpp"

namespace devilution::awaken_bridge {
namespace {

constexpr uint16_t DefaultPort = 8794;
/** A client that sends a longer line is dropped. */
constexpr size_t MaxLineBytes = 4096;
/** Requests answered per frame; the rest wait for the next frame, so a flood cannot stall the game. */
constexpr int MaxRequestsPerFrame = 16;
/**
 * Unanswered input a client may leave waiting once a frame's requests are answered. A client that sends faster than
 * it is answered is dropped when it passes this. Awaken sends one request and waits for the reply.
 */
constexpr size_t MaxPendingRequestBytes = MaxLineBytes * MaxRequestsPerFrame;
/** A client that stops reading its replies is dropped once this much is waiting. */
constexpr size_t MaxPendingReplyBytes = 1 << 20;
/** Awaken counts as connected while it asked something this recently. Its steps last as long. */
constexpr uint32_t ConnectedWindowMs = 3000;
/** When the port is taken, try again this often instead of every frame. */
constexpr uint32_t ListenRetryMs = 5000;

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket InvalidSocket = INVALID_SOCKET;
struct WinsockRuntime {
	WSADATA data {};
	bool ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
	~WinsockRuntime()
	{
		if (ready) WSACleanup();
	}
};
#else
using Socket = int;
constexpr Socket InvalidSocket = -1;
#endif

Socket Listener = InvalidSocket;
Socket Client = InvalidSocket;
std::string Incoming;
std::string Outgoing;
uint32_t LastRequestMs = 0;
bool AnsweredClient = false;
uint32_t LastListenAttemptMs = 0;
bool ListenAttempted = false;

uint32_t Now()
{
	return static_cast<uint32_t>(SDL_GetTicks());
}

uint16_t Port()
{
	const char *value = std::getenv("DX_AWAKEN_BRIDGE_PORT");
	if (value == nullptr) return DefaultPort;
	char *end = nullptr;
	const long port = std::strtol(value, &end, 10);
	return end != value && *end == '\0' && port > 0 && port <= 65535 ? static_cast<uint16_t>(port) : DefaultPort;
}

void CloseSocket(Socket fd)
{
#ifdef _WIN32
	closesocket(fd);
#else
	close(fd);
#endif
}

bool WouldBlock()
{
#ifdef _WIN32
	return WSAGetLastError() == WSAEWOULDBLOCK;
#else
	return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

void SetNonBlocking(Socket fd)
{
#ifdef _WIN32
	u_long enabled = 1;
	ioctlsocket(fd, FIONBIO, &enabled);
#else
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
#endif
}

bool Listen()
{
#ifdef _WIN32
	static WinsockRuntime winsock;
	if (!winsock.ready) return false;
#endif
	Listener = socket(AF_INET, SOCK_STREAM, 0);
	if (Listener == InvalidSocket) return false;
	const int yes = 1;
#ifdef _WIN32
	// On Windows SO_REUSEADDR would let another program bind the same port and take the clients; this forbids it.
	setsockopt(Listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&yes), sizeof(yes));
#else
	setsockopt(Listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
#endif
	sockaddr_in address {};
	address.sin_family = AF_INET;
	address.sin_port = htons(Port());
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // never reachable from other machines
	if (bind(Listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 || listen(Listener, 2) != 0) {
		CloseSocket(Listener);
		Listener = InvalidSocket;
		static bool warned = false;
		if (!std::exchange(warned, true))
			LogWarn("Awaken companion bridge: port {} is busy; companions use the built-in AI until it is free", Port());
		return false;
	}
	SetNonBlocking(Listener);
	LogInfo("Awaken companion bridge listening on 127.0.0.1:{}", Port());
	return true;
}

void DropClient()
{
	if (Client == InvalidSocket) return;
	CloseSocket(Client);
	Client = InvalidSocket;
	Incoming.clear();
	Outgoing.clear();
	AnsweredClient = false;
	// The built-in rules take over at once instead of when the last step runs out.
	ReleaseAwakenSoloPartySteps();
}

/** The bridge's whole surface. Anything that is not a party command never reaches the game. */
std::string Handle(std::string_view line)
{
	if (line.starts_with("party "))
		return AwakenSoloPartyCompanionRequest(line.substr(6));
	return R"({"ok":false,"error":"not available on the companion bridge"})";
}

void AcceptClient()
{
	const Socket incoming = accept(Listener, nullptr, nullptr);
	if (incoming == InvalidSocket) return;
	DropClient(); // the newest connection wins, so a restarted Awaken is never locked out by a stale one
	Client = incoming;
	SetNonBlocking(Client);
#ifdef SO_NOSIGPIPE
	const int yes = 1;
	setsockopt(Client, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes)); // a vanished client must not kill the game
#endif
}

bool ReadRequests()
{
	char buffer[4096];
	// Input past the cap stays in the socket. If it is still there after this frame's answers, the client is dropped.
	while (Incoming.size() <= MaxPendingRequestBytes) {
		const auto received = recv(Client, buffer, sizeof(buffer), 0);
		if (received > 0) {
			Incoming.append(buffer, static_cast<size_t>(received));
			continue;
		}
		return received < 0 && WouldBlock();
	}
	return true;
}

/** Answers up to MaxRequestsPerFrame lines. False when the client broke a limit: a line too long, or too much waiting. */
bool AnswerRequests()
{
	size_t start = 0;
	for (int answered = 0; answered < MaxRequestsPerFrame; ++answered) {
		const size_t end = Incoming.find('\n', start);
		if (end == std::string::npos) break;
		if (end - start > MaxLineBytes) return false;
		std::string_view line(Incoming.data() + start, end - start);
		if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
		Outgoing += Handle(line);
		Outgoing += '\n';
		start = end + 1;
		LastRequestMs = Now();
		AnsweredClient = true;
	}
	Incoming.erase(0, start); // once a frame, not once a line
	const size_t lastNewline = Incoming.rfind('\n');
	const size_t unfinished = lastNewline == std::string::npos ? Incoming.size() : Incoming.size() - lastNewline - 1;
	return unfinished <= MaxLineBytes && Incoming.size() <= MaxPendingRequestBytes;
}

bool SendReplies()
{
	if (Outgoing.empty()) return true;
	const int size = static_cast<int>(std::min(Outgoing.size(), static_cast<size_t>(std::numeric_limits<int>::max())));
#ifdef MSG_NOSIGNAL
	const auto sent = send(Client, Outgoing.data(), size, MSG_NOSIGNAL);
#else
	const auto sent = send(Client, Outgoing.data(), size, 0);
#endif
	if (sent > 0)
		Outgoing.erase(0, static_cast<size_t>(sent));
	else if (sent < 0 && !WouldBlock())
		return false;
	return Outgoing.size() <= MaxPendingReplyBytes;
}

} // namespace

bool Chosen()
{
	static const bool chosen = [] {
		const char *ai = std::getenv("DX_COMPANION_AI");
		// Campaign companions are hired in game, so the choice alone opens the bridge; with nobody in the party it answers
		// that the party is inactive.
		return ai != nullptr && std::string_view(ai) == "awaken";
	}();
	return chosen;
}

bool Connected()
{
	return Client != InvalidSocket && AnsweredClient && Now() - LastRequestMs < ConnectedWindowMs;
}

void Poll()
{
	if (!Chosen()) return;
	if (Listener == InvalidSocket) {
		if (ListenAttempted && Now() - LastListenAttemptMs < ListenRetryMs) return;
		ListenAttempted = true;
		LastListenAttemptMs = Now();
		if (!Listen()) return;
	}
	AcceptClient();
	if (Client == InvalidSocket) return;
	if (!ReadRequests()) {
		DropClient();
		return;
	}
	if (!AnswerRequests()) {
		LogInfo("Awaken companion bridge: dropped a client that sent a line over {} bytes or left over {} bytes unanswered",
		    MaxLineBytes, MaxPendingRequestBytes);
		DropClient();
		return;
	}
	if (!SendReplies()) DropClient();
}

} // namespace devilution::awaken_bridge

#endif // DAMNATION_AWAKEN_BRIDGE

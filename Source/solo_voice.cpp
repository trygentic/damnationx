#include "solo_voice.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef USE_SDL3
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_init.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_video.h>
#else
#include <SDL.h>
#endif
#include <whisper.h>

#include "control/control.hpp"
#include "cursor.h"
#include "diablo.h"
#include "game_mode.hpp"
#include "headless_mode.hpp"
#include "host/host_hooks.hpp"
#include "init.hpp"
#include "levels/gendung.h"
#include "plrmsg.h"
#include "solo_party.h"
#include "utils/display.h"

namespace devilution {
namespace {

constexpr int SampleRate = WHISPER_SAMPLE_RATE;
constexpr size_t MaxSamples = 8 * SampleRate;
constexpr size_t MinSamples = SampleRate / 6;

struct Utterance {
	std::vector<float> pcm;
	Point cursor;
	unsigned session;
};

struct Recognition {
	unsigned session;
	std::optional<Point> cursor;
	std::string transcript;
	bool modelReady;
};

// Only the serial recognition worker uses this context. The future is destroyed first.
std::unique_ptr<whisper_context, decltype(&whisper_free)> Model(nullptr, whisper_free);
std::future<Recognition> Work;
std::optional<Utterance> Queued;
std::vector<float> Samples;
unsigned Session = 0;
bool ModelRequested = false;
bool ModelReady = false;
std::string MicrophoneName;
#ifdef USE_SDL3
SDL_AudioStream *Input = nullptr;
#else
SDL_AudioDeviceID Input = 0;
#endif

bool CanReceiveVoice()
{
	return gbRunGame && AwakenSoloPartyAvailable() && !HeadlessMode && PauseMode == 0 && !IsChatActive();
}

bool HasKeyboardFocus()
{
	if (host::IsActive())
		return host::VoiceHasFocus();
	return ghMainWnd != nullptr && (SDL_GetWindowFlags(ghMainWnd) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

std::string ModelPath()
{
	if (const char *path = std::getenv("DX_WHISPER_MODEL"); path != nullptr && *path != '\0')
		return path;
#ifdef USE_SDL3
	const char *base = SDL_GetBasePath();
#else
	const std::unique_ptr<char, decltype(&SDL_free)> storage(SDL_GetBasePath(), SDL_free);
	const char *base = storage.get();
#endif
	return std::string(base != nullptr ? base : "") + "ggml-tiny.en.bin";
}

void WarmModel()
{
	if (ModelRequested || Work.valid())
		return;
	ModelRequested = true;
	const auto path = ModelPath();
	const auto session = Session;
	Work = std::async(std::launch::async, [path, session] {
		auto params = whisper_context_default_params();
		params.use_gpu = false;
		Model.reset(whisper_init_from_file_with_params(path.c_str(), params));
		return Recognition { session, std::nullopt, {}, Model != nullptr };
	});
}

void Decode(Utterance utterance)
{
	Work = std::async(std::launch::async, [utterance = std::move(utterance)] {
		Recognition result { utterance.session, utterance.cursor, {}, Model != nullptr };
		if (!Model)
			return result;
		auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
		params.language = "en";
		params.n_threads = 4;
		params.no_context = true;
		params.no_timestamps = true;
		params.print_progress = false;
		params.print_realtime = false;
		params.print_timestamps = false;
		params.print_special = false;
		params.initial_prompt = "Rogue, hold. Sorcerer, attack the Skeleton Captain. Attack here. Take the shot.";
		if (whisper_full(Model.get(), params, utterance.pcm.data(), static_cast<int>(utterance.pcm.size())) == 0)
			for (int i = 0; i < whisper_full_n_segments(Model.get()); ++i)
				result.transcript += whisper_full_get_segment_text(Model.get(), i);
		return result;
	});
}

bool InitializeCapture()
{
	if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) != 0)
		return true;
	SDL_SetMainReady();
#ifdef USE_SDL3
	return SDL_InitSubSystem(SDL_INIT_AUDIO);
#else
	return SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
#endif
}

struct Microphone {
	std::string name;
	SDL_AudioDeviceID id;
};

std::optional<std::vector<Microphone>> RecordingDevices()
{
	std::vector<Microphone> result;
#ifdef USE_SDL3
	int count = 0;
	const std::unique_ptr<SDL_AudioDeviceID, decltype(&SDL_free)> ids(SDL_GetAudioRecordingDevices(&count), SDL_free);
	if (!ids)
		return std::nullopt;
	for (int i = 0; i < count; ++i) {
		const auto id = ids.get()[i];
		if (const char *name = SDL_GetAudioDeviceName(id); name != nullptr && *name != '\0')
			result.push_back({ name, id });
	}
#else
	const int count = SDL_GetNumAudioDevices(1);
	if (count < 0)
		return std::nullopt;
	for (int i = 0; i < count; ++i) {
		if (const char *name = SDL_GetAudioDeviceName(i, 1); name != nullptr && *name != '\0')
			result.push_back({ name, 0 });
	}
#endif
	return result;
}

bool OpenMicrophone()
{
	if (!InitializeCapture()) {
		EventPlrMsg("Voice: microphone unavailable. Check your microphone permissions.");
		return false;
	}
#ifdef USE_SDL3
	SDL_AudioDeviceID selected = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
#else
	const char *selected = nullptr;
#endif
	if (!MicrophoneName.empty()) {
		const auto devices = RecordingDevices();
		if (!devices || std::ranges::count(*devices, MicrophoneName, &Microphone::name) != 1) {
			EventPlrMsg("Voice: selected microphone unavailable. Check the launcher settings.");
			return false;
		}
#ifdef USE_SDL3
		selected = std::ranges::find(*devices, MicrophoneName, &Microphone::name)->id;
#else
		selected = MicrophoneName.c_str();
#endif
	}
	SDL_AudioSpec spec {};
	spec.freq = SampleRate;
	spec.channels = 1;
#ifdef USE_SDL3
	spec.format = SDL_AUDIO_F32;
	Input = SDL_OpenAudioDeviceStream(selected, &spec, nullptr, nullptr);
	if (Input != nullptr && !SDL_ResumeAudioStreamDevice(Input)) {
		SDL_DestroyAudioStream(Input);
		Input = nullptr;
	}
#else
	spec.format = AUDIO_F32SYS;
	spec.samples = 512;
	Input = SDL_OpenAudioDevice(selected, 1, &spec, nullptr, 0);
	if (Input != 0)
		SDL_PauseAudioDevice(Input, 0);
#endif
	if (Input == 0)
		EventPlrMsg("Voice: could not open the microphone. Check your device and permissions.");
	return Input != 0;
}

void CloseMicrophone()
{
	if (Input != 0) {
#ifdef USE_SDL3
		SDL_DestroyAudioStream(Input);
		Input = nullptr;
#else
		SDL_CloseAudioDevice(Input);
		Input = 0;
#endif
	}
	SetAwakenSoloNativeListening(false);
}

bool ReadMicrophone()
{
	if (Input == 0)
		return true;
#ifdef USE_SDL3
	const int available = SDL_GetAudioStreamAvailable(Input);
	if (available < 0)
		return false;
#else
	if (SDL_GetAudioDeviceStatus(Input) != SDL_AUDIO_PLAYING)
		return false;
	const size_t available = SDL_GetQueuedAudioSize(Input);
#endif
	const size_t count = static_cast<size_t>(available) / sizeof(float);
	if (Samples.size() + count > MaxSamples)
		return false;
	if (count == 0)
		return true;
	const size_t previous = Samples.size();
	Samples.resize(previous + count);
#ifdef USE_SDL3
	const int bytes = SDL_GetAudioStreamData(Input, Samples.data() + previous, static_cast<int>(count * sizeof(float)));
	if (bytes < 0)
		return false;
#else
	const auto bytes = SDL_DequeueAudio(Input, Samples.data() + previous, static_cast<Uint32>(count * sizeof(float)));
#endif
	Samples.resize(previous + static_cast<size_t>(bytes) / sizeof(float));
	return true;
}

} // namespace

std::unique_ptr<std::string> ListAwakenMicrophones()
{
	if (!InitializeCapture())
		return nullptr;
	const auto devices = RecordingDevices();
	if (!devices)
		return nullptr;
	auto names = std::make_unique<std::string>();
	for (const auto &device : *devices) {
		// With two identical backend names the saved name cannot identify a device.
		if (std::ranges::count(*devices, device.name, &Microphone::name) == 1) {
			*names += device.name;
			*names += '\0';
		}
	}
	return names;
}

void SetAwakenVoiceMicrophone(const std::string &name)
{
	MicrophoneName = name;
}

bool AwakenVoiceEnabled()
{
	return AwakenSoloPartyAvailable();
}

void AwakenVoiceStart()
{
	if (Input != 0 || !CanReceiveVoice() || !HasKeyboardFocus())
		return;
	if (!ModelReady) {
		WarmModel();
		EventPlrMsg("Voice: loading or missing the local Whisper model.");
		return;
	}
	if (Queued) {
		EventPlrMsg("Voice: finish the previous order first.");
		return;
	}
	Samples.clear();
	if (!OpenMicrophone())
		return;
	SetAwakenSoloNativeListening(true);
}

void AwakenVoiceRelease()
{
	if (Input == 0)
		return;
	if (!CanReceiveVoice() || !HasKeyboardFocus()) {
		AwakenVoiceCancel();
		return;
	}
	// Resolve the pointer now, before handing audio to asynchronous recognition.
	const Point cursorAtRelease = GetAwakenVoicePointerTile();
	const bool complete = ReadMicrophone();
	CloseMicrophone();
	if (!complete || Samples.size() < MinSamples)
		return;
	Queued = Utterance { std::move(Samples), cursorAtRelease, Session };
}

void AwakenVoicePoll()
{
	if (!AwakenVoiceEnabled())
		return;
	WarmModel();
	if (!CanReceiveVoice() || !HasKeyboardFocus()) {
		if (Input != 0 || Queued)
			AwakenVoiceCancel();
	}
	if (Input != 0 && !ReadMicrophone()) {
		CloseMicrophone();
		Samples.clear();
		EventPlrMsg("Voice: microphone interrupted or order too long.");
	}
	if (Work.valid() && Work.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
		const auto result = Work.get();
		ModelReady = result.modelReady;
		if (result.cursor && result.session == Session && CanReceiveVoice() && HasKeyboardFocus()) {
			if (result.transcript.empty())
				EventPlrMsg("Voice: no order recognized.");
			else {
				const auto reply = AwakenSoloPartyVoiceCommand(result.transcript, result.cursor->x, result.cursor->y);
				if (reply.find("unknown companion order") != std::string::npos)
					EventPlrMsg("Voice: order not recognized.");
			}
		}
	}
	if (!Work.valid() && Queued && CanReceiveVoice() && HasKeyboardFocus()) {
		Decode(std::move(*Queued));
		Queued.reset();
	}
}

void AwakenVoiceFinishSession()
{
	AwakenVoiceCancel();
	if (Work.valid())
		ModelReady = Work.get().modelReady;
}

void AwakenVoiceCancel()
{

	CloseMicrophone();
	Samples.clear();
	Queued.reset();
	++Session;
}

} // namespace devilution

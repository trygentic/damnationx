#pragma once

#include <memory>
#include <string>

namespace devilution {

#ifdef DX_NATIVE_COMPANION_VOICE
std::unique_ptr<std::string> ListAwakenMicrophones();
void SetAwakenVoiceMicrophone(const std::string &name);
void AwakenVoiceStart();
void AwakenVoiceRelease();
void AwakenVoicePoll();
void AwakenVoiceCancel();
void AwakenVoiceFinishSession();
bool AwakenVoiceEnabled();
#else
inline std::unique_ptr<std::string> ListAwakenMicrophones() { return nullptr; }
inline void SetAwakenVoiceMicrophone(const std::string &) {}
inline void AwakenVoicePoll() {}
inline void AwakenVoiceCancel() {}
inline void AwakenVoiceFinishSession() {}
#endif

}

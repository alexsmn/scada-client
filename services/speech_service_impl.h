#pragma once

#include "services/speech_service.h"

#ifdef _WIN32
#include <wrl/client.h>
#endif

namespace SpeechLib {
struct ISpVoice;
}

class Speech final : public SpeechService {
 public:
  Speech();
  ~Speech();

  bool is_ok() const override {
#ifdef _WIN32
    return !!voice_;
#else
    return false;
#endif
  }

  void Speak(std::u16string_view text) override;

  // Keeps every voice of this process quiet: a test or a capture run raises
  // alarms beside whoever works on the machine. `is_ok` still answers for the
  // voice, since the «Speech» command is enabled by it.
  static void SetSilentForTesting(bool silent = true) {
    g_silent_for_testing = silent;
  }

 private:
  static inline bool g_silent_for_testing = false;

#ifdef _WIN32
  Microsoft::WRL::ComPtr<SpeechLib::ISpVoice> voice_;
#endif
};

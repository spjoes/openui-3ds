#pragma once

#include "openui3ds/canvas.hpp"
#include "openui3ds/llm_host.hpp"
#include "openui3ds/oauth.hpp"
#include "openui3ds/voice.hpp"

#include <string>
#include <vector>

namespace openui3ds {

// Full-screen app pages drawn outside the OpenUI tree: the first-run setup wizard and the
// voice prompt overlay. Both draw on both screens and take touch + button input.

struct ScreenButton {
    Rect rect;
    std::string label;
    Color color;
    int id = 0;
};

// First-run setup: welcome, AI connection, optional voice input, done.
// SELECT reopens it later.
class SetupWizard {
public:
    enum class Request { None, ChatGPTSignIn };

    SetupWizard(Canvas& canvas, const Theme& theme, LLMHost& llm);

    void open(int step = 0);
    bool active() const { return active_; }

    Request handleInput(const InputState& input);
    void render();

private:
    enum Step { Welcome = 0, Assistant, Voice, Done, StepCount };

    Canvas& canvas_;
    const Theme& th_;
    LLMHost& llm_;
    bool active_ = false;
    int step_ = Welcome;

    // Voice step: microphone test
    MicRecorder mic_;
    Transcriber stt_;
    std::string testResult_;
    std::string testError_;
    QrMatrix groqQr_;

    std::vector<ScreenButton> buttons() const;
    void finish();
    void startMicTest();
    void stopMicTest();
};

// Speak a prompt: record, transcribe with Whisper, review, send.
class VoiceOverlay {
public:
    VoiceOverlay(Canvas& canvas, const Theme& theme, LLMHost& llm);

    void begin();
    bool active() const { return phase_ != Phase::Closed; }

    // Returns true when the user confirms a transcript; it is written to promptOut.
    bool handleInput(const InputState& input, std::string& promptOut);
    void render();

private:
    enum class Phase { Closed, NeedsKey, Recording, Transcribing, Review, Error };

    Canvas& canvas_;
    const Theme& th_;
    LLMHost& llm_;
    Phase phase_ = Phase::Closed;
    MicRecorder mic_;
    Transcriber stt_;
    std::string transcript_;
    std::string error_;
    QrMatrix groqQr_;

    std::vector<ScreenButton> buttons() const;
    void startRecording();
    void stopAndTranscribe();
    void close();
};

} // namespace openui3ds

#include "openui3ds/version.hpp"
#include "app/screens.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace openui3ds {

namespace {

constexpr const char* kGroqKeysUrl = "https://console.groq.com/keys";
constexpr float kPi = 3.14159265f;

std::vector<std::string> wrap(Canvas& c, const std::string& text, float scale, float maxW) {
    std::vector<std::string> lines;
    std::istringstream paras(text);
    std::string para;
    while (std::getline(paras, para)) {
        std::istringstream words(para);
        std::string word, cur;
        while (words >> word) {
            std::string cand = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && c.measureTextWidth(cand, scale) > maxW) {
                lines.push_back(cur);
                cur = word;
            } else {
                cur = cand;
            }
        }
        lines.push_back(cur);
    }
    return lines;
}

float paragraph(Canvas& c, float x, float y, const std::string& text, float scale, Color col, float maxW,
                size_t maxLines = 99) {
    float lh = c.measureTextHeight(scale) + 2.0f;
    auto lines = wrap(c, text, scale, maxW);
    for (size_t i = 0; i < lines.size() && i < maxLines; ++i) {
        c.drawText(x, y, scale, col, lines[i]);
        y += lh;
    }
    return y;
}

void topBar(Canvas& c, const Theme& th, const std::string& title, const std::string& right = "") {
    c.drawRect(0, 0, TOP_SCREEN_W, 20, th.surface);
    c.drawRect(0, 19, TOP_SCREEN_W, 1, th.border);
    c.drawText(10, 5, 0.44f, th.textPrimary, title);
    if (!right.empty()) {
        float w = c.measureTextWidth(right, 0.40f);
        c.drawText(TOP_SCREEN_W - w - 10, 6, 0.40f, th.textSecondary, right);
    }
}

void bottomBar(Canvas& c, const Theme& th, const std::string& title) {
    c.drawRect(0, 0, BOTTOM_SCREEN_W, 20, th.surface);
    c.drawRect(0, 19, BOTTOM_SCREEN_W, 1, th.border);
    c.drawText(10, 5, 0.42f, th.info, title);
}

// Microphone glyph: capsule, cradle, stand
void drawMic(Canvas& c, float cx, float cy, Color col, Color bg) {
    c.drawRoundedRect(cx - 9, cy - 22, 18, 30, 9.0f, col);
    c.drawCircle(cx, cy - 2, 16.0f, col);
    c.drawCircle(cx, cy - 2, 13.0f, bg);
    c.drawRect(cx - 17, cy - 12, 34, 10, bg);
    c.drawRoundedRect(cx - 9, cy - 22, 18, 30, 9.0f, col);
    c.drawRect(cx - 1.5f, cy + 14, 3, 8, col);
    c.drawRoundedRect(cx - 10, cy + 21, 20, 4, 2.0f, col);
}

std::string maskKey(const std::string& key) {
    if (key.empty()) return "none";
    if (key.size() <= 10) return "saved";
    return key.substr(0, 4) + "..." + key.substr(key.size() - 4);
}

std::string hostOf(const std::string& url) {
    size_t s = url.find("://");
    size_t start = (s == std::string::npos) ? 0 : s + 3;
    size_t end = url.find('/', start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string connectionSummary(const LLMHost& llm) {
    if (llm.isSignedInWithChatGPT()) return "Signed in with ChatGPT. Model: " + llm.model();
    if (!llm.apiKey().empty()) return "API key saved for " + hostOf(llm.endpoint()) + ". Model: " + llm.model();
    if (llm.endpoint().find("://localhost") != std::string::npos ||
        llm.endpoint().find("://192.168.") != std::string::npos ||
        llm.endpoint().find("://10.") != std::string::npos) {
        return "Local server at " + hostOf(llm.endpoint());
    }
    return "Not connected. The built-in demos still work.";
}

} // namespace

void drawButtons(Canvas& c, const Theme& th, const std::vector<ScreenButton>& buttons, float scale, float textDy) {
    for (const auto& b : buttons) {
        c.drawRoundedRect(b.rect.x, b.rect.y, b.rect.w, b.rect.h, 5.0f, b.color);
        float tw = c.measureTextWidth(b.label, scale);
        float ty = textDy >= 0.0f ? b.rect.y + textDy : b.rect.y + (b.rect.h - c.measureTextHeight(scale)) * 0.5f;
        c.drawText(b.rect.x + std::max(6.0f, (b.rect.w - tw) * 0.5f), ty, scale, th.textPrimary, b.label);
    }
}

int hitButton(const std::vector<ScreenButton>& buttons, const InputState& in) {
    if (!in.touchUp) return -1;
    for (const auto& b : buttons) {
        if (b.rect.contains(in.touchX, in.touchY)) return b.id;
    }
    return -1;
}

float qrSide(const QrMatrix& qr, float box, float minCell) {
    return std::max(minCell, std::floor(box / static_cast<float>(qr.size + 4))) * static_cast<float>(qr.size + 4);
}

void drawQr(Canvas& c, const QrMatrix& qr, float x, float y, float box, float minCell) {
    if (qr.size <= 0) return;
    float cell = std::max(minCell, std::floor(box / static_cast<float>(qr.size + 4)));
    float size = cell * static_cast<float>(qr.size + 4);
    c.drawRect(x, y, size, size, {255, 255, 255, 255});
    for (int yy = 0; yy < qr.size; ++yy) {
        for (int xx = 0; xx < qr.size; ++xx) {
            if (qr.at(xx, yy)) {
                c.drawRect(x + cell * (xx + 2), y + cell * (yy + 2), cell, cell, {12, 16, 24, 255});
            }
        }
    }
}

// ===========================================================================
// SetupWizard
// ===========================================================================

SetupWizard::SetupWizard(Canvas& canvas, const Theme& theme, LLMHost& llm)
    : canvas_(canvas), th_(theme), llm_(llm) {}

void SetupWizard::open(int step) {
    active_ = true;
    step_ = std::clamp(step, 0, StepCount - 1);
    testResult_.clear();
    testError_.clear();
    if (groqQr_.size == 0) generateQrCode(kGroqKeysUrl, groqQr_);
}

void SetupWizard::finish() {
    mic_.cancel();
    stt_.cancel();
    llm_.setSetupComplete(true);
    active_ = false;
}

std::vector<ScreenButton> SetupWizard::buttons() const {
    std::vector<ScreenButton> b;
    auto nav = [&](bool back, const std::string& nextLabel) {
        if (back) b.push_back({{16, 196, 100, 32}, "Back", th_.secondary, 98});
        b.push_back({{204, 196, 100, 32}, nextLabel, th_.primary, 99});
    };
    switch (step_) {
        case Welcome:
            b.push_back({{16, 60, 288, 40}, "Get started", th_.primary, 1});
            b.push_back({{16, 112, 288, 32}, "Skip setup", th_.secondary, 2});
            break;
        case Assistant:
            b.push_back({{16, 30, 288, 34}, llm_.isSignedInWithChatGPT() ? "ChatGPT: signed in" : "Sign in with ChatGPT",
                         Color{16, 163, 127, 255}, 10});
            b.push_back({{16, 72, 288, 30}, "Enter an API key", th_.surfaceAlt, 11});
            b.push_back({{16, 110, 288, 30}, "Change endpoint URL", th_.surfaceAlt, 12});
            nav(true, "Next");
            break;
        case Voice: {
            b.push_back({{16, 30, 288, 34}, llm_.sttApiKey().empty() ? "Enter Groq API key" : "Change Groq API key",
                         th_.primary, 20});
            std::string micLabel = mic_.recording() ? "Stop and transcribe"
                                 : stt_.active() ? "Transcribing..." : "Test the microphone";
            b.push_back({{16, 72, 288, 34}, micLabel, mic_.recording() ? th_.danger : th_.surfaceAlt, 21});
            nav(true, "Next");
            break;
        }
        case Done:
            b.push_back({{16, 120, 288, 44}, "Start", th_.primary, 30});
            b.push_back({{16, 196, 100, 32}, "Back", th_.secondary, 98});
            break;
        default:
            break;
    }
    return b;
}

void SetupWizard::startMicTest() {
    testResult_.clear();
    testError_.clear();
    if (!mic_.start(8.0f)) testError_ = mic_.lastError();
}

void SetupWizard::stopMicTest() {
    std::vector<int16_t> pcm = mic_.stop();
    float secs = static_cast<float>(pcm.size()) / static_cast<float>(mic_.sampleRate());
    if (secs < 0.4f) {
        testError_ = "That was too short. Tap, speak, then tap again.";
        return;
    }
    if (llm_.sttApiKey().empty()) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Recorded %.1f s. Add a Groq key to transcribe it.", secs);
        testResult_ = buf;
        return;
    }
    stt_.start(llm_.sttEndpoint(), llm_.sttApiKey(), llm_.sttModel(), encodeWav(std::move(pcm), mic_.sampleRate()));
}

SetupWizard::Request SetupWizard::handleInput(const InputState& in) {
    // Background work for the mic test
    if (mic_.recording()) mic_.poll();
    else if (mic_.seconds() > 0.0f && !stt_.active()) stopMicTest(); // hit the time limit
    if (stt_.active() && stt_.poll()) {
        if (!stt_.error().empty()) testError_ = stt_.error();
        else testResult_ = "Heard: \"" + stt_.text() + "\"";
    }

    int hit = hitButton(buttons(), in);
    if (hit < 0 && (in.keysDown & InputState::BTN_A)) hit = 99;
    if (hit < 0 && (in.keysDown & InputState::BTN_B)) hit = 98;
    if (hit < 0) return Request::None;

    switch (hit) {
        case 1: step_ = Assistant; break;
        case 2: finish(); break;
        case 10:
            if (!llm_.isSignedInWithChatGPT()) return Request::ChatGPTSignIn;
            break;
        case 11: {
            std::string key = llm_.apiKey();
            if (canvas_.openKeyboard("API key (sk-..., sk-or-..., gsk_...)", key, key)) {
                llm_.setApiKey(key);
                // Point the endpoint at the provider the key belongs to, unless it was customised
                bool defaultEp = llm_.endpoint() == "https://api.openai.com/v1/chat/completions";
                if (defaultEp && key.rfind("sk-or-", 0) == 0) {
                    llm_.setEndpoint("https://openrouter.ai/api/v1/chat/completions");
                } else if (defaultEp && key.rfind("gsk_", 0) == 0) {
                    llm_.setEndpoint("https://api.groq.com/openai/v1/chat/completions");
                }
            }
            break;
        }
        case 12: {
            std::string ep = llm_.endpoint();
            if (canvas_.openKeyboard("Chat completions URL", ep, ep) && !ep.empty()) llm_.setEndpoint(ep);
            break;
        }
        case 20: {
            std::string key = llm_.sttApiKey();
            if (canvas_.openKeyboard("Groq API key (gsk_...)", key, key)) llm_.setSttApiKey(key);
            break;
        }
        case 21:
            if (mic_.recording()) stopMicTest();
            else if (!stt_.active()) startMicTest();
            break;
        case 30:
            finish();
            break;
        case 98:
            if (step_ == Welcome) finish();
            else {
                mic_.cancel();
                step_ -= 1;
            }
            break;
        case 99:
            if (step_ == Welcome) step_ = Assistant;
            else if (step_ == Done) finish();
            else {
                mic_.cancel();
                step_ += 1;
            }
            break;
        default:
            break;
    }
    return Request::None;
}

void SetupWizard::render() {
    Canvas& c = canvas_;
    c.beginFrame();
    c.setParallaxScale(0.0f);
    c.setTiltOffset(0.0f, 0.0f);

    // ---- Top screen: explanation ----
    c.beginScreen(ScreenTarget::TopLeft, th_.bgTop);
    char stepBuf[32];
    std::snprintf(stepBuf, sizeof(stepBuf), "Step %d of %d", step_ + 1, static_cast<int>(StepCount));
    topBar(c, th_, "Setup - OpenUI 3DS v" OPENUI3DS_VERSION, stepBuf);
    const float x = 14.0f, w = TOP_SCREEN_W - 28.0f;
    float y = 30.0f;

    switch (step_) {
        case Welcome: {
            c.drawText(x, y, 0.60f, th_.textPrimary, "Welcome to OpenUI 3DS");
            y += 24.0f;
            y = paragraph(c, x, y, "This app draws OpenUI Lang, the language AI models use to describe "
                                   "interfaces, as native 3DS screens. Ask for something and it streams "
                                   "in across both screens while the model writes it.",
                          0.40f, th_.textSecondary, w);
            y += 8.0f;
            const char* rows[][2] = {
                {"Touch", "tap buttons, fields and tabs"},
                {"Circle Pad", "scroll the top screen"},
                {"L / R", "switch demos"},
                {"X", "replay the stream"},
                {"Y", "show the OpenUI source and $state"},
                {"SELECT", "open this setup again"},
            };
            for (const auto& r : rows) {
                c.drawText(x, y, 0.38f, th_.info, r[0]);
                c.drawText(x + 92.0f, y, 0.38f, th_.textPrimary, r[1]);
                y += 14.0f;
            }
            break;
        }
        case Assistant: {
            c.drawText(x, y, 0.56f, th_.textPrimary, "Connect an AI model");
            y += 22.0f;
            y = paragraph(c, x, y, "Sign in with ChatGPT to use your ChatGPT plan with no API key. "
                                   "Or enter a key for any OpenAI-compatible service: OpenAI, OpenRouter, "
                                   "Groq, or a local Ollama server.",
                          0.40f, th_.textSecondary, w);
            y += 10.0f;
            c.drawRoundedRect(x, y, w, 52.0f, 5.0f, th_.surface);
            c.drawText(x + 8.0f, y + 6.0f, 0.36f, th_.textMuted, "Status");
            paragraph(c, x + 8.0f, y + 20.0f, connectionSummary(llm_), 0.40f,
                      (llm_.isSignedInWithChatGPT() || !llm_.apiKey().empty()) ? th_.success : th_.warning, w - 16.0f, 2);
            y += 60.0f;
            c.drawText(x, y, 0.34f, th_.textMuted, "Endpoint: " + llm_.endpoint());
            break;
        }
        case Voice: {
            c.drawText(x, y, 0.56f, th_.textPrimary, "Voice prompts (optional)");
            y += 22.0f;
            y = paragraph(c, x, y, "The 3DS has no speech recognition, so recordings go to Whisper on "
                                   "Groq. Groq's free tier doesn't need a card. Scan the code to make a "
                                   "key, then enter it below.",
                          0.38f, th_.textSecondary, w);
            y += 6.0f;
            drawQr(c, groqQr_, x, y, 104.0f);
            float rx = x + 116.0f, rw = w - 116.0f;
            c.drawText(rx, y, 0.36f, th_.textMuted, "console.groq.com/keys");
            c.drawText(rx, y + 16.0f, 0.40f, th_.textPrimary, "Key: " + maskKey(llm_.sttApiKey()));
            float ty = y + 38.0f;
            if (mic_.recording()) {
                c.drawText(rx, ty, 0.40f, th_.danger, "Recording...");
                float barW = rw * std::min(1.0f, mic_.level() * 2.5f);
                c.drawRoundedRect(rx, ty + 16.0f, rw, 8.0f, 3.0f, th_.surfaceAlt);
                c.drawRoundedRect(rx, ty + 16.0f, std::max(4.0f, barW), 8.0f, 3.0f, th_.success);
            } else if (stt_.active()) {
                c.drawText(rx, ty, 0.40f, th_.info, "Transcribing...");
            } else if (!testError_.empty()) {
                paragraph(c, rx, ty, testError_, 0.36f, th_.danger, rw, 4);
            } else if (!testResult_.empty()) {
                paragraph(c, rx, ty, testResult_, 0.38f, th_.success, rw, 4);
            } else {
                paragraph(c, rx, ty, "Test the mic below. Without a key, the Mic button stays off.",
                          0.36f, th_.textSecondary, rw, 4);
            }
            break;
        }
        case Done: {
            c.drawText(x, y, 0.60f, th_.textPrimary, "You're set");
            y += 28.0f;
            c.drawText(x, y, 0.38f, th_.textMuted, "AI");
            y = paragraph(c, x + 50.0f, y, connectionSummary(llm_), 0.38f, th_.textPrimary, w - 50.0f, 2) + 4.0f;
            c.drawText(x, y, 0.38f, th_.textMuted, "Voice");
            c.drawText(x + 50.0f, y, 0.38f, th_.textPrimary,
                       llm_.sttApiKey().empty() ? "Off (no Groq key)" : "On, " + llm_.sttModel());
            y += 24.0f;
            y = paragraph(c, x, y, "Tap Ask AI to type a request, or Mic to say it. The demos on L and R "
                                   "work offline. SELECT brings this setup back.",
                          0.40f, th_.textSecondary, w);
            break;
        }
        default:
            break;
    }

    // ---- Bottom screen: actions ----
    c.beginScreen(ScreenTarget::Bottom, th_.bgBottom);
    static const char* titles[] = {"WELCOME", "AI MODEL", "VOICE", "DONE"};
    bottomBar(c, th_, titles[step_]);
    drawButtons(c, th_, buttons());
    if (step_ == Assistant || step_ == Voice) {
        c.drawText(16, 172, 0.34f, th_.textMuted, step_ == Assistant ? "You can change this later with SELECT."
                                                                    : "Skip this step if you only want to type.");
    }
    c.endFrame();
}

// ===========================================================================
// VoiceOverlay
// ===========================================================================

VoiceOverlay::VoiceOverlay(Canvas& canvas, const Theme& theme, LLMHost& llm)
    : canvas_(canvas), th_(theme), llm_(llm) {}

void VoiceOverlay::begin() {
    transcript_.clear();
    error_.clear();
    if (llm_.sttApiKey().empty()) {
        if (groqQr_.size == 0) generateQrCode(kGroqKeysUrl, groqQr_);
        phase_ = Phase::NeedsKey;
        return;
    }
    startRecording();
}

void VoiceOverlay::startRecording() {
    transcript_.clear();
    error_.clear();
    if (mic_.start(15.0f)) {
        phase_ = Phase::Recording;
    } else {
        error_ = mic_.lastError();
        phase_ = Phase::Error;
    }
}

void VoiceOverlay::stopAndTranscribe() {
    std::vector<int16_t> pcm = mic_.stop();
    float secs = static_cast<float>(pcm.size()) / static_cast<float>(mic_.sampleRate());
    if (secs < 0.4f) {
        error_ = "That was too short. Speak, then tap Stop.";
        phase_ = Phase::Error;
        return;
    }
    if (!stt_.start(llm_.sttEndpoint(), llm_.sttApiKey(), llm_.sttModel(),
                    encodeWav(std::move(pcm), mic_.sampleRate()))) {
        error_ = stt_.error();
        phase_ = Phase::Error;
        return;
    }
    phase_ = Phase::Transcribing;
}

void VoiceOverlay::close() {
    mic_.cancel();
    stt_.cancel();
    phase_ = Phase::Closed;
}

std::vector<ScreenButton> VoiceOverlay::buttons() const {
    std::vector<ScreenButton> b;
    Rect cancel{16, 190, 288, 34};
    switch (phase_) {
        case Phase::NeedsKey:
            b.push_back({{16, 40, 288, 40}, "Enter Groq API key", th_.primary, 1});
            break;
        case Phase::Recording:
            b.push_back({{16, 36, 288, 70}, "Stop and transcribe  (A)", th_.danger, 2});
            break;
        case Phase::Review:
            b.push_back({{16, 32, 288, 44}, "Send to AI  (A)", th_.primary, 3});
            b.push_back({{16, 84, 140, 34}, "Edit text", th_.surfaceAlt, 4});
            b.push_back({{164, 84, 140, 34}, "Record again", th_.surfaceAlt, 5});
            break;
        case Phase::Error:
            b.push_back({{16, 40, 288, 40}, "Try again  (A)", th_.primary, 5});
            break;
        default:
            break;
    }
    b.push_back({cancel, "Cancel  (B)", th_.secondary, 9});
    return b;
}

bool VoiceOverlay::handleInput(const InputState& in, std::string& promptOut) {
    if (phase_ == Phase::Recording) {
        mic_.poll();
        if (!mic_.recording()) stopAndTranscribe(); // reached the 15 s limit
    }
    if (phase_ == Phase::Transcribing && stt_.poll()) {
        if (!stt_.error().empty()) {
            error_ = stt_.error();
            phase_ = Phase::Error;
        } else {
            transcript_ = stt_.text();
            phase_ = Phase::Review;
        }
    }

    int hit = hitButton(buttons(), in);
    if (hit < 0 && (in.keysDown & InputState::BTN_B)) hit = 9;
    if (hit < 0 && (in.keysDown & InputState::BTN_A)) {
        if (phase_ == Phase::Recording) hit = 2;
        else if (phase_ == Phase::Review) hit = 3;
        else if (phase_ == Phase::Error) hit = 5;
    }

    switch (hit) {
        case 1: {
            std::string key;
            if (canvas_.openKeyboard("Groq API key (gsk_...)", "", key) && !key.empty()) {
                llm_.setSttApiKey(key);
                startRecording();
            }
            break;
        }
        case 2: stopAndTranscribe(); break;
        case 3:
            promptOut = transcript_;
            close();
            return !promptOut.empty();
        case 4: {
            std::string edited = transcript_;
            if (canvas_.openKeyboard("Edit your request", transcript_, edited) && !edited.empty()) {
                transcript_ = edited;
            }
            break;
        }
        case 5: startRecording(); break;
        case 9: close(); break;
        default: break;
    }
    return false;
}

void VoiceOverlay::render() {
    Canvas& c = canvas_;
    c.beginFrame();
    c.setParallaxScale(0.0f);
    c.setTiltOffset(0.0f, 0.0f);

    c.beginScreen(ScreenTarget::TopLeft, th_.bgTop);
    topBar(c, th_, "Voice prompt", llm_.sttModel());
    const float cx = TOP_SCREEN_W * 0.5f;
    uint64_t t = c.nowMs();

    auto centered = [&](float y, float scale, Color col, const std::string& s) {
        c.drawText(cx - c.measureTextWidth(s, scale) * 0.5f, y, scale, col, s);
    };

    switch (phase_) {
        case Phase::NeedsKey: {
            c.drawText(14, 30, 0.54f, th_.textPrimary, "Voice needs a Groq key");
            paragraph(c, 14, 52, "The 3DS has no speech recognition, so your recording is sent to "
                                 "Whisper on Groq. The free tier doesn't need a card.",
                      0.38f, th_.textSecondary, TOP_SCREEN_W - 28.0f);
            drawQr(c, groqQr_, 14, 100, 120.0f);
            paragraph(c, 150, 110, "Scan to open console.groq.com/keys, create a key, then tap "
                                   "Enter Groq API key below.",
                      0.40f, th_.textPrimary, TOP_SCREEN_W - 164.0f);
            break;
        }
        case Phase::Recording: {
            float level = std::min(1.0f, mic_.level() * 2.5f);
            float pulse = 34.0f + level * 26.0f;
            c.drawCircle(cx, 96, pulse, th_.danger.withAlpha(50));
            c.drawCircle(cx, 96, 34.0f, th_.danger.withAlpha(90));
            drawMic(c, cx, 98, th_.textPrimary, th_.danger.withAlpha(90));
            centered(150, 0.56f, th_.textPrimary, "Listening");
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f s / 15 s", mic_.seconds());
            centered(174, 0.42f, th_.textSecondary, buf);
            centered(204, 0.38f, th_.textMuted, "Tap Stop or press A when you're done.");
            break;
        }
        case Phase::Transcribing: {
            drawMic(c, cx, 92, th_.info, th_.bgTop);
            for (int i = -1; i <= 1; ++i) {
                float phase = static_cast<float>((t / 140 + static_cast<uint64_t>(i + 2)) % 6);
                float bounce = std::max(0.0f, std::sin(phase * kPi / 3.0f) * 5.0f);
                c.drawCircle(cx + static_cast<float>(i) * 16.0f, 140 - bounce, 4.0f, th_.primary);
            }
            centered(160, 0.52f, th_.textPrimary, "Transcribing...");
            break;
        }
        case Phase::Review: {
            c.drawText(14, 30, 0.40f, th_.textMuted, "You said:");
            paragraph(c, 14, 50, "\"" + transcript_ + "\"", 0.54f, th_.textPrimary, TOP_SCREEN_W - 28.0f, 9);
            break;
        }
        case Phase::Error: {
            c.drawText(14, 30, 0.54f, th_.danger, "Voice prompt failed");
            paragraph(c, 14, 56, error_, 0.40f, th_.textPrimary, TOP_SCREEN_W - 28.0f, 10);
            break;
        }
        default:
            break;
    }

    c.beginScreen(ScreenTarget::Bottom, th_.bgBottom);
    bottomBar(c, th_, phase_ == Phase::Review ? "SEND THIS?" : "VOICE");
    drawButtons(c, th_, buttons());
    c.endFrame();
}

} // namespace openui3ds

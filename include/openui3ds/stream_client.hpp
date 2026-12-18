#pragma once

#include "openui/runtime.hpp"

#include <cstdint>
#include <string>

typedef void CURL;
typedef void CURLM;
struct curl_slist;

namespace openui3ds {

// TLS settings shared by every HTTPS request (on 3DS: SD-card CA bundle if present).
void applyTlsOptions(CURL* easy);

// Smooth token-by-token local streamer for demonstrating progressive OpenUI Lang
// rendering offline on 3DS hardware, emulators, and desktop simulator.
class SimulatedStreamer {
public:
    void start(const std::string& fullProgram, size_t charsPerTick = 12, uint64_t intervalMs = 24);
    void stop();
    bool active() const { return active_; }
    float progress() const;

    // Call once per frame; feeds next chunk into session and calls finishStream() when done.
    bool tick(uint64_t nowMs, openui::Session& session);

private:
    std::string source_;
    size_t cursor_ = 0;
    size_t charsPerTick_ = 12;
    uint64_t intervalMs_ = 24;
    uint64_t lastTickMs_ = 0;
    bool active_ = false;
};

// Direct non-blocking HTTPS/HTTP SSE streaming client powered by libcurl multi-handle.
// On Nintendo 3DS: uses libctru socInit + 3ds-curl + 3ds-mbedtls to call OpenAI, Gemini,
// OpenRouter, or any OpenAI-compatible HTTPS API directly over 3DS Wi-Fi — no LAN bridge needed.
class HttpStreamClient {
public:
    HttpStreamClient() = default;
    ~HttpStreamClient();

    static bool initNetwork();
    static void shutdownNetwork();

    // Start a non-blocking HTTPS/HTTP POST request (OpenAI-compatible SSE or raw OpenUI stream)
    bool startPost(const std::string& url, const std::string& jsonBody,
                   const std::string& apiKey = "");
    void cancel();

    bool isActive() const { return active_; }
    const std::string& lastError() const { return lastError_; }
    const std::string& statusText() const { return statusText_; }

    // Non-blocking per-frame poll (curl_multi_perform); pushes streamed tokens into session.
    void poll(openui::Session& session);

private:
    CURLM* multi_ = nullptr;
    CURL* easy_ = nullptr;
    curl_slist* headers_ = nullptr;
    std::string postBody_;
    std::string sseBuf_;
    std::string pendingTokens_;
    std::string lastError_;
    std::string statusText_;
    bool active_ = false;
    bool sawSSE_ = false;
    bool doneMarker_ = false;

    static size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata);
    void onChunkReceived(const char* data, size_t len);
    void flushTokensToSession(openui::Session& session);
};

} // namespace openui3ds

#pragma once

#include "openui/runtime.hpp"
#include "openui3ds/sse_decoder.hpp"

#include <cstdint>
#include <string>

typedef void CURL;
typedef void CURLM;
struct curl_slist;

namespace openui3ds {

// TLS settings shared by every HTTPS request. Every request verifies the server's certificate
// and host name. On a 3DS the CA bundle comes from the SD card. Without one, HTTPS requests fail.
void applyTlsOptions(CURL* easy);

// curl_easy_strerror, except that a missing CA bundle says how to add one. Takes a CURLcode.
std::string curlErrorText(int code);

// Feeds a program into a Session a few characters at a time, to show progressive rendering
// without a network.
class SimulatedStreamer {
public:
    void start(const std::string& fullProgram, size_t charsPerTick = 12, uint64_t intervalMs = 24);
    void stop();
    bool active() const { return active_; }
    float progress() const;

    // Call once per frame. Calls session.finishStream() after the last chunk.
    bool tick(uint64_t nowMs, openui::Session& session);

private:
    std::string source_;
    size_t cursor_ = 0;
    size_t charsPerTick_ = 12;
    uint64_t intervalMs_ = 24;
    uint64_t lastTickMs_ = 0;
    bool active_ = false;
};

// Non-blocking HTTP(S) SSE client on a curl multi handle. On 3DS it uses socInit, 3ds-curl
// and 3ds-mbedtls to reach OpenAI-compatible APIs directly over Wi-Fi.
class HttpStreamClient {
public:
    HttpStreamClient() = default;
    ~HttpStreamClient();

    static bool initNetwork();
    static void shutdownNetwork();

    // Starts a POST. The response can be OpenAI-compatible SSE or raw OpenUI Lang.
    bool startPost(const std::string& url, const std::string& jsonBody,
                   const std::string& apiKey = "");
    void cancel();

    bool isActive() const { return active_; }
    const std::string& lastError() const { return lastError_; }
    const std::string& statusText() const { return statusText_; }

    // Call once per frame. Pushes received text into session.
    void poll(openui::Session& session);

private:
    CURLM* multi_ = nullptr;
    CURL* easy_ = nullptr;
    curl_slist* headers_ = nullptr;
    std::string postBody_;
    SseDecoder decoder_;
    std::string lastError_;
    std::string statusText_;
    bool active_ = false;

    static size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata);
    void onChunkReceived(const char* data, size_t len);
    void flushTokensToSession(openui::Session& session);
};

} // namespace openui3ds

#include "openui3ds/stream_client.hpp"
#include "openui3ds/version.hpp"

#include "openui/value.hpp"

#include <algorithm>
#include <cstdio>
#include <curl/curl.h>
#include <fstream>

#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#endif

namespace openui3ds {

// ---------------------------------------------------------------------------
// SimulatedStreamer
// ---------------------------------------------------------------------------
void SimulatedStreamer::start(const std::string& fullProgram, size_t charsPerTick, uint64_t intervalMs) {
    source_ = fullProgram;
    cursor_ = 0;
    charsPerTick_ = std::max<size_t>(1, charsPerTick);
    intervalMs_ = intervalMs;
    lastTickMs_ = 0;
    active_ = !source_.empty();
}

void SimulatedStreamer::stop() {
    active_ = false;
}

float SimulatedStreamer::progress() const {
    if (source_.empty()) return 1.0f;
    return static_cast<float>(cursor_) / static_cast<float>(source_.size());
}

bool SimulatedStreamer::tick(uint64_t nowMs, openui::Session& session) {
    if (!active_) return false;
    if (lastTickMs_ != 0 && (nowMs - lastTickMs_) < intervalMs_) return false;
    lastTickMs_ = nowMs;

    size_t remain = source_.size() - cursor_;
    size_t step = std::min(charsPerTick_, remain);
    if (step > 0) {
        session.pushChunk(source_.substr(cursor_, step));
        cursor_ += step;
    }
    if (cursor_ >= source_.size()) {
        active_ = false;
        session.finishStream();
    }
    return true;
}

// ---------------------------------------------------------------------------
// HttpStreamClient (Direct 3DS Wi-Fi HTTPS via libcurl + mbedTLS + curl_multi)
// ---------------------------------------------------------------------------
namespace {
bool g_netInitialized = false;
#ifdef __3DS__
constexpr u32 SOC_ALIGN = 0x1000;
constexpr u32 SOC_BUFFERSIZE = 0x100000;
u32* g_socBuffer = nullptr;
#endif
} // namespace

bool HttpStreamClient::initNetwork() {
    if (g_netInitialized) return true;
#ifdef __3DS__
    g_socBuffer = static_cast<u32*>(memalign(SOC_ALIGN, SOC_BUFFERSIZE));
    if (!g_socBuffer) return false;
    if (socInit(g_socBuffer, SOC_BUFFERSIZE) != 0) {
        free(g_socBuffer);
        g_socBuffer = nullptr;
        return false;
    }
#endif
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_netInitialized = true;
    return true;
}

void HttpStreamClient::shutdownNetwork() {
    if (!g_netInitialized) return;
    curl_global_cleanup();
#ifdef __3DS__
    socExit();
    free(g_socBuffer);
    g_socBuffer = nullptr;
#endif
    g_netInitialized = false;
}

void applyTlsOptions(CURL* easy) {
#ifdef __3DS__
    // 3ds-mbedtls has no CA store of its own. Luma3DS and the Homebrew Menu (2.4.2+) ship
    // Mozilla's bundle at sdmc:/config/ssl/cacert.pem for curl-based homebrew, so use that,
    // or one placed in our own folder. Without either, HTTPS still works but unverified.
    // Checked once: the SD card doesn't change while the app runs.
    static const char* const caBundle = []() -> const char* {
        for (const char* path : {"sdmc:/config/ssl/cacert.pem", "sdmc:/3ds/openui3ds/cacert.pem"}) {
            if (std::ifstream(path).good()) return path;
        }
        return nullptr;
    }();
    if (caBundle) {
        curl_easy_setopt(easy, CURLOPT_CAINFO, caBundle);
        curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
        return;
    }
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 0L);
#else
    (void)easy;
#endif
}

HttpStreamClient::~HttpStreamClient() {
    cancel();
}

void HttpStreamClient::cancel() {
    if (multi_ && easy_) {
        curl_multi_remove_handle(multi_, easy_);
    }
    if (easy_) {
        curl_easy_cleanup(easy_);
        easy_ = nullptr;
    }
    if (multi_) {
        curl_multi_cleanup(multi_);
        multi_ = nullptr;
    }
    if (headers_) {
        curl_slist_free_all(headers_);
        headers_ = nullptr;
    }
    postBody_.clear();
    sseBuf_.clear();
    pendingTokens_.clear();
    statusText_.clear();
    active_ = false;
    sawSSE_ = false;
    doneMarker_ = false;
}

size_t HttpStreamClient::writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    auto* self = static_cast<HttpStreamClient*>(userdata);
    if (self && total > 0) {
        self->onChunkReceived(ptr, total);
    }
    return total;
}

void HttpStreamClient::onChunkReceived(const char* data, size_t len) {
    sseBuf_.append(data, len);

    // Detect SSE format (`data: ...`) vs raw OpenUI Lang stream
    if (!sawSSE_ && sseBuf_.find("data:") != std::string::npos) {
        sawSSE_ = true;
    }

    if (!sawSSE_) {
        // If response looks like a JSON error object, hold until done; otherwise stream raw OpenUI
        if (!sseBuf_.empty() && sseBuf_[0] != '{') {
            pendingTokens_ += sseBuf_;
            sseBuf_.clear();
        }
        return;
    }

    size_t pos = 0;
    while (true) {
        size_t nl = sseBuf_.find('\n', pos);
        if (nl == std::string::npos) break;
        std::string line = sseBuf_.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = nl + 1;

        if (line.rfind("data:", 0) == 0) {
            std::string payload = line.substr(5);
            size_t ws = 0;
            while (ws < payload.size() && payload[ws] == ' ') ws++;
            payload = payload.substr(ws);

            if (payload == "[DONE]") {
                doneMarker_ = true;
                continue;
            }
            openui::Value doc;
            if (openui::parseJson(payload, doc)) {
                // 1. OpenAI Responses API (/v1/responses) — used by Sign in with ChatGPT
                const openui::Value* evType = doc.getField("type");
                if (evType && evType->isString()) {
                    const std::string& et = evType->strVal;
                    if (et == "response.output_text.delta") {
                        statusText_ = "Streaming OpenUI...";
                        const openui::Value* delta = doc.getField("delta");
                        if (delta && delta->isString() && !delta->strVal.empty()) {
                            pendingTokens_ += delta->strVal;
                        }
                    } else if (et == "response.created" || et == "response.in_progress") {
                        statusText_ = "Thinking...";
                    } else if (et.find("web_search_call.in_progress") != std::string::npos ||
                               et.find("web_search_call.searching") != std::string::npos) {
                        statusText_ = "Searching the web...";
                    } else if (et.find("web_search_call.completed") != std::string::npos) {
                        statusText_ = "Reading search results...";
                    } else if (et.find("reasoning") != std::string::npos) {
                        statusText_ = "Reasoning...";
                    } else if (et == "response.completed") {
                        doneMarker_ = true;
                    } else if (et == "error" || et == "response.failed") {
                        const openui::Value* errObj = doc.getField("error");
                        if (errObj && errObj->isObject()) {
                            if (const auto* msg = errObj->getField("message"); msg && msg->isString()) {
                                lastError_ = msg->strVal;
                            }
                        }
                    }
                }
                // 2. OpenAI Chat Completions API (/v1/chat/completions) — API keys / Ollama / OpenRouter
                const openui::Value* choices = doc.getField("choices");
                if (choices && choices->isArray() && choices->arrVal && !choices->arrVal->empty()) {
                    const openui::Value* delta = (*choices->arrVal)[0].getField("delta");
                    if (delta) {
                        const openui::Value* content = delta->getField("content");
                        if (content && content->isString() && !content->strVal.empty()) {
                            pendingTokens_ += content->strVal;
                        }
                    }
                }
            }
        }
    }
    sseBuf_.erase(0, pos);
}

bool HttpStreamClient::startPost(const std::string& url, const std::string& jsonBody,
                                 const std::string& apiKey) {
    cancel();
    lastError_.clear();

    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
        lastError_ = "URL must start with https:// or http://";
        return false;
    }

    multi_ = curl_multi_init();
    easy_ = curl_easy_init();
    if (!multi_ || !easy_) {
        cancel();
        lastError_ = "libcurl init failed";
        return false;
    }

    postBody_ = jsonBody;

    headers_ = curl_slist_append(headers_, "Content-Type: application/json");
    headers_ = curl_slist_append(headers_, "Accept: text/event-stream, application/json");
    if (!apiKey.empty()) {
        std::string auth = "Authorization: Bearer " + apiKey;
        headers_ = curl_slist_append(headers_, auth.c_str());
    }

    curl_easy_setopt(easy_, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy_, CURLOPT_HTTPHEADER, headers_);
    curl_easy_setopt(easy_, CURLOPT_POST, 1L);
    curl_easy_setopt(easy_, CURLOPT_POSTFIELDS, postBody_.c_str());
    curl_easy_setopt(easy_, CURLOPT_POSTFIELDSIZE, static_cast<long>(postBody_.size()));
    curl_easy_setopt(easy_, CURLOPT_WRITEFUNCTION, &HttpStreamClient::writeCallback);
    curl_easy_setopt(easy_, CURLOPT_WRITEDATA, this);
    curl_easy_setopt(easy_, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy_, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(easy_, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(easy_, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(easy_, CURLOPT_USERAGENT, OPENUI3DS_USER_AGENT);

    applyTlsOptions(easy_);

    curl_multi_add_handle(multi_, easy_);
    active_ = true;
    statusText_ = "Connecting...";

    // Kick off non-blocking DNS/TLS handshake immediately
    int running = 0;
    curl_multi_perform(multi_, &running);
    return true;
}

void HttpStreamClient::flushTokensToSession(openui::Session& session) {
    if (!pendingTokens_.empty()) {
        session.pushChunk(pendingTokens_);
        pendingTokens_.clear();
    }
}

void HttpStreamClient::poll(openui::Session& session) {
    if (!active_ || !multi_) return;

    int running = 0;
    CURLMcode mc = curl_multi_perform(multi_, &running);
    flushTokensToSession(session);

    if (mc != CURLM_OK) {
        lastError_ = curl_multi_strerror(mc);
        cancel();
        session.finishStream();
        return;
    }

    if (doneMarker_ || running == 0) {
        // Check HTTP status / curl result for helpful error diagnostics
        int msgsLeft = 0;
        while (CURLMsg* msg = curl_multi_info_read(multi_, &msgsLeft)) {
            if (msg->msg == CURLMSG_DONE && msg->data.result != CURLE_OK) {
                lastError_ = curl_easy_strerror(msg->data.result);
            }
        }
        if (lastError_.empty() && easy_) {
            long httpCode = 0;
            curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &httpCode);
            if (httpCode >= 400) {
                std::string detail;
                openui::Value errDoc;
                if (!sseBuf_.empty() && openui::parseJson(sseBuf_, errDoc)) {
                    if (const auto* eo = errDoc.getField("error"); eo && eo->isObject()) {
                        if (const auto* m = eo->getField("message"); m && m->isString()) detail = m->strVal;
                    } else if (const auto* d = errDoc.getField("detail"); d && d->isString()) {
                        detail = d->strVal;
                    }
                }
#ifndef __3DS__
                std::fprintf(stderr, "[HTTP %ld] %s\n", httpCode,
                             detail.empty() ? sseBuf_.c_str() : detail.c_str());
#endif
                char buf[160];
                if (!detail.empty()) {
                    std::snprintf(buf, sizeof(buf), "HTTP %ld: %.120s", httpCode, detail.c_str());
                } else {
                    std::snprintf(buf, sizeof(buf), "HTTP %ld (check auth/model)", httpCode);
                }
                lastError_ = buf;
            }
        }
        // If non-SSE JSON response arrived with non-streaming completion, extract content
        if (!sawSSE_ && !sseBuf_.empty() && lastError_.empty()) {
            openui::Value doc;
            if (openui::parseJson(sseBuf_, doc)) {
                const openui::Value* choices = doc.getField("choices");
                if (choices && choices->isArray() && choices->arrVal && !choices->arrVal->empty()) {
                    const openui::Value* m = (*choices->arrVal)[0].getField("message");
                    if (m) {
                        const openui::Value* c = m->getField("content");
                        if (c && c->isString()) session.pushChunk(c->strVal);
                    }
                }
            }
        }
        cancel();
        session.finishStream();
    }
}

} // namespace openui3ds

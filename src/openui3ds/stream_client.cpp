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
    // or one placed in our own folder. Without either, point curl at our folder anyway: the
    // file is missing, so the request fails with CURLE_SSL_CACERT_BADFILE instead of sending
    // an API key to a server nobody checked. Checked once: the SD card doesn't change while
    // the app runs.
    static const char* const caBundle = []() -> const char* {
        for (const char* path : {"sdmc:/config/ssl/cacert.pem", "sdmc:/3ds/openui3ds/cacert.pem"}) {
            if (std::ifstream(path).good()) return path;
        }
        return "sdmc:/3ds/openui3ds/cacert.pem";
    }();
    curl_easy_setopt(easy, CURLOPT_CAINFO, caBundle);
#endif
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
}

std::string curlErrorText(int code) {
    if (code == CURLE_SSL_CACERT_BADFILE) {
        return "No CA bundle: add sdmc:/3ds/openui3ds/cacert.pem";
    }
    return curl_easy_strerror(static_cast<CURLcode>(code));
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
    decoder_.reset();
    statusText_.clear();
    active_ = false;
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
    decoder_.feed(data, len);
    if (!decoder_.status().empty()) statusText_ = decoder_.status();
    if (!decoder_.error().empty()) lastError_ = decoder_.error();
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

    // Start DNS and the TLS handshake now instead of on the first poll
    int running = 0;
    curl_multi_perform(multi_, &running);
    return true;
}

void HttpStreamClient::flushTokensToSession(openui::Session& session) {
    std::string text = decoder_.takeText();
    if (!text.empty()) session.pushChunk(text);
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

    if (decoder_.done() || running == 0) {
        // Turn curl failures and HTTP error statuses into lastError_
        int msgsLeft = 0;
        while (CURLMsg* msg = curl_multi_info_read(multi_, &msgsLeft)) {
            if (msg->msg == CURLMSG_DONE && msg->data.result != CURLE_OK) {
                lastError_ = curlErrorText(msg->data.result);
            }
        }
        if (lastError_.empty() && easy_) {
            long httpCode = 0;
            curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &httpCode);
            if (httpCode >= 400) {
                std::string detail;
                openui::Value errDoc;
                const std::string& body = decoder_.heldBody();
                if (!body.empty() && openui::parseJson(body, errDoc)) {
                    if (const auto* eo = errDoc.getField("error"); eo && eo->isObject()) {
                        if (const auto* m = eo->getField("message"); m && m->isString()) detail = m->strVal;
                    } else if (const auto* d = errDoc.getField("detail"); d && d->isString()) {
                        detail = d->strVal;
                    }
                }
#ifndef __3DS__
                std::fprintf(stderr, "[HTTP %ld] %s\n", httpCode,
                             detail.empty() ? body.c_str() : detail.c_str());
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
        // A non-streaming JSON completion, or the end of the stream
        if (lastError_.empty()) {
            decoder_.finish();
            flushTokensToSession(session);
        }
        cancel();
        session.finishStream();
    }
}

} // namespace openui3ds

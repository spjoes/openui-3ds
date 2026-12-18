#include "openui3ds/voice.hpp"

#include "openui/value.hpp"
#include "openui3ds/stream_client.hpp"
#include "openui3ds/version.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <curl/curl.h>

#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#else
#include <SDL.h>
#endif

namespace openui3ds {

// ---------------------------------------------------------------------------
// MicRecorder
// ---------------------------------------------------------------------------

#ifdef __3DS__
namespace {
constexpr uint32_t kMicBufSize = 0x30000; // ring buffer, must be 0x1000-aligned and sized
}
#endif

MicRecorder::~MicRecorder() {
    release();
}

float MicRecorder::seconds() const {
    return sampleRate_ ? static_cast<float>(samples_.size()) / static_cast<float>(sampleRate_) : 0.0f;
}

void MicRecorder::appendSamples(const int16_t* data, size_t count) {
    if (samples_.size() + count > maxSamples_) count = maxSamples_ - samples_.size();
    int peak = 0;
    for (size_t i = 0; i < count; ++i) peak = std::max(peak, std::abs(static_cast<int>(data[i])));
    samples_.insert(samples_.end(), data, data + count);
    float instant = static_cast<float>(peak) / 32768.0f;
    // Fast attack, slow release so the meter is readable
    level_ = std::max(instant, level_ * 0.85f);
}

bool MicRecorder::start(float maxSeconds) {
    release();
    samples_.clear();
    level_ = 0.0f;
    lastError_.clear();

#ifdef __3DS__
    sampleRate_ = 16364; // MICU_SAMPLE_RATE_16360 is 16364.04 Hz
    micBuf_ = static_cast<uint8_t*>(memalign(0x1000, kMicBufSize));
    if (!micBuf_) {
        lastError_ = "Out of memory for mic buffer";
        return false;
    }
    if (R_FAILED(micInit(micBuf_, kMicBufSize))) {
        free(micBuf_);
        micBuf_ = nullptr;
        lastError_ = "micInit failed";
        return false;
    }
    micDataSize_ = micGetSampleDataSize();
    readPos_ = 0;
    haveOddByte_ = false;
    if (R_FAILED(MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, MICU_SAMPLE_RATE_16360, 0, micDataSize_, true))) {
        micExit();
        free(micBuf_);
        micBuf_ = nullptr;
        lastError_ = "Mic sampling failed";
        return false;
    }
#else
    if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        lastError_ = std::string("SDL audio: ") + SDL_GetError();
        return false;
    }
    SDL_AudioSpec want{};
    SDL_AudioSpec have{};
    want.freq = 16000;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 1, &want, &have, 0);
    if (dev == 0) {
        lastError_ = std::string("No microphone: ") + SDL_GetError();
        return false;
    }
    device_ = dev;
    sampleRate_ = 16000;
    SDL_PauseAudioDevice(dev, 0);
#endif
    maxSamples_ = static_cast<size_t>(maxSeconds * static_cast<float>(sampleRate_));
    samples_.reserve(maxSamples_);
    recording_ = true;
    return true;
}

void MicRecorder::poll() {
    if (!recording_) return;
#ifdef __3DS__
    uint32_t writePos = micGetLastSampleOffset();
    int16_t chunk[1024];
    size_t n = 0;
    while (readPos_ != writePos && samples_.size() + n < maxSamples_) {
        uint8_t b = micBuf_[readPos_];
        readPos_ = (readPos_ + 1) % micDataSize_;
        if (!haveOddByte_) {
            oddByte_ = b;
            haveOddByte_ = true;
            continue;
        }
        haveOddByte_ = false;
        chunk[n++] = static_cast<int16_t>(static_cast<uint16_t>(oddByte_) | (static_cast<uint16_t>(b) << 8));
        if (n == 1024) {
            appendSamples(chunk, n);
            n = 0;
        }
    }
    if (n) appendSamples(chunk, n);
#else
    int16_t buf[2048];
    while (true) {
        Uint32 got = SDL_DequeueAudio(device_, buf, sizeof(buf));
        if (got == 0) break;
        appendSamples(buf, got / sizeof(int16_t));
    }
#endif
    if (samples_.size() >= maxSamples_) {
        // Keep the samples; the caller sees recording() turn false and calls stop()
        release();
    }
    level_ *= 0.97f;
}

std::vector<int16_t> MicRecorder::stop() {
    if (recording_) poll();
    release();
    std::vector<int16_t> out;
    out.swap(samples_);
    return out;
}

void MicRecorder::cancel() {
    release();
    samples_.clear();
}

void MicRecorder::release() {
#ifdef __3DS__
    if (micBuf_) {
        MICU_StopSampling();
        micExit();
        free(micBuf_);
        micBuf_ = nullptr;
    }
#else
    if (device_) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
#endif
    recording_ = false;
}

// ---------------------------------------------------------------------------
// WAV encoding
// ---------------------------------------------------------------------------

namespace {
void putU32(std::string& s, uint32_t v) {
    for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}
void putU16(std::string& s, uint16_t v) {
    s.push_back(static_cast<char>(v & 0xFF));
    s.push_back(static_cast<char>((v >> 8) & 0xFF));
}
} // namespace

std::string encodeWav(std::vector<int16_t> samples, uint32_t sampleRate) {
    if (!samples.empty()) {
        double mean = 0.0;
        for (int16_t v : samples) mean += v;
        mean /= static_cast<double>(samples.size());
        int peak = 1;
        for (int16_t& v : samples) {
            int c = static_cast<int>(std::lround(v - mean));
            v = static_cast<int16_t>(std::clamp(c, -32768, 32767));
            peak = std::max(peak, std::abs(c));
        }
        // Bring the peak to ~90% of full scale, but never amplify more than 8x (noise floor)
        double gain = std::min(8.0, (0.9 * 32767.0) / peak);
        if (gain > 1.05) {
            for (int16_t& v : samples) {
                v = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(v * gain)), -32768, 32767));
            }
        }
    }

    uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    std::string wav;
    wav.reserve(44 + dataBytes);
    wav += "RIFF";
    putU32(wav, 36 + dataBytes);
    wav += "WAVEfmt ";
    putU32(wav, 16);            // fmt chunk size
    putU16(wav, 1);             // PCM
    putU16(wav, 1);             // mono
    putU32(wav, sampleRate);
    putU32(wav, sampleRate * 2); // byte rate
    putU16(wav, 2);             // block align
    putU16(wav, 16);            // bits per sample
    wav += "data";
    putU32(wav, dataBytes);
    for (int16_t v : samples) putU16(wav, static_cast<uint16_t>(v));
    return wav;
}

// ---------------------------------------------------------------------------
// Transcriber
// ---------------------------------------------------------------------------

Transcriber::~Transcriber() {
    cancel();
}

size_t Transcriber::onWrite(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* self = static_cast<Transcriber*>(userdata);
    self->response_.append(ptr, size * nmemb);
    return size * nmemb;
}

bool Transcriber::start(const std::string& endpoint, const std::string& apiKey,
                        const std::string& model, std::string wavBytes) {
    cancel();
    text_.clear();
    error_.clear();
    response_.clear();
    wav_ = std::move(wavBytes);

    multi_ = curl_multi_init();
    easy_ = curl_easy_init();
    if (!multi_ || !easy_) {
        error_ = "libcurl init failed";
        cancel();
        return false;
    }

    mime_ = curl_mime_init(easy_);
    curl_mimepart* part = curl_mime_addpart(mime_);
    curl_mime_name(part, "file");
    curl_mime_filename(part, "prompt.wav");
    curl_mime_type(part, "audio/wav");
    curl_mime_data(part, wav_.data(), wav_.size());
    part = curl_mime_addpart(mime_);
    curl_mime_name(part, "model");
    curl_mime_data(part, model.c_str(), CURL_ZERO_TERMINATED);
    part = curl_mime_addpart(mime_);
    curl_mime_name(part, "response_format");
    curl_mime_data(part, "json", CURL_ZERO_TERMINATED);
    part = curl_mime_addpart(mime_);
    curl_mime_name(part, "temperature");
    curl_mime_data(part, "0", CURL_ZERO_TERMINATED);

    if (!apiKey.empty()) {
        std::string auth = "Authorization: Bearer " + apiKey;
        headers_ = curl_slist_append(headers_, auth.c_str());
    }

    curl_easy_setopt(easy_, CURLOPT_URL, endpoint.c_str());
    curl_easy_setopt(easy_, CURLOPT_HTTPHEADER, headers_);
    curl_easy_setopt(easy_, CURLOPT_MIMEPOST, mime_);
    curl_easy_setopt(easy_, CURLOPT_WRITEFUNCTION, &Transcriber::onWrite);
    curl_easy_setopt(easy_, CURLOPT_WRITEDATA, this);
    curl_easy_setopt(easy_, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(easy_, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(easy_, CURLOPT_USERAGENT, OPENUI3DS_USER_AGENT);
    applyTlsOptions(easy_);

    curl_multi_add_handle(multi_, easy_);
    active_ = true;
    int running = 0;
    curl_multi_perform(multi_, &running);
    return true;
}

bool Transcriber::poll() {
    if (!active_) return false;
    int running = 0;
    CURLMcode mc = curl_multi_perform(multi_, &running);
    if (mc != CURLM_OK) {
        error_ = curl_multi_strerror(mc);
        cancel();
        return true;
    }
    int queued = 0;
    while (CURLMsg* msg = curl_multi_info_read(multi_, &queued)) {
        if (msg->msg != CURLMSG_DONE) continue;
        if (msg->data.result != CURLE_OK) {
            error_ = curl_easy_strerror(msg->data.result);
            cancel();
            return true;
        }
        finish();
        return true;
    }
    return false;
}

void Transcriber::finish() {
    long status = 0;
    curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &status);
    openui::Value doc;
    bool parsed = openui::parseJson(response_, doc) && doc.isObject();
    if (status >= 200 && status < 300 && parsed) {
        const openui::Value* t = doc.getField("text");
        text_ = t ? t->toDisplayString() : "";
        // Whisper often adds a leading space
        size_t b = text_.find_first_not_of(" \n\t");
        text_ = (b == std::string::npos) ? "" : text_.substr(b);
        if (text_.empty()) error_ = "Didn't catch that. Try again closer to the mic.";
    } else {
        const openui::Value* e = parsed ? doc.getField("error") : nullptr;
        const openui::Value* m = (e && e->isObject()) ? e->getField("message") : nullptr;
        error_ = "HTTP " + std::to_string(status) + ": " +
                 (m ? m->toDisplayString() : response_.substr(0, 120));
    }
    cancel();
}

void Transcriber::cancel() {
    if (multi_ && easy_) curl_multi_remove_handle(multi_, easy_);
    if (easy_) {
        curl_easy_cleanup(easy_);
        easy_ = nullptr;
    }
    if (mime_) {
        curl_mime_free(mime_);
        mime_ = nullptr;
    }
    if (multi_) {
        curl_multi_cleanup(multi_);
        multi_ = nullptr;
    }
    if (headers_) {
        curl_slist_free_all(headers_);
        headers_ = nullptr;
    }
    wav_.clear();
    active_ = false;
}

} // namespace openui3ds

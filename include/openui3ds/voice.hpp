#pragma once

#include <cstdint>
#include <string>
#include <vector>

typedef void CURL;
typedef void CURLM;
struct curl_slist;
struct curl_mime;

namespace openui3ds {

// Push-to-talk recorder.
// 3DS: mic:u service, 16-bit signed PCM at ~16.36 kHz, copied out of libctru's ring buffer.
// Desktop: SDL2 capture device at 16 kHz mono.
class MicRecorder {
public:
    MicRecorder() = default;
    ~MicRecorder();
    MicRecorder(const MicRecorder&) = delete;
    MicRecorder& operator=(const MicRecorder&) = delete;

    bool start(float maxSeconds = 15.0f);
    // Call every frame while recording: drains new samples. Stops by itself at maxSeconds.
    void poll();
    // Stops recording and returns everything captured.
    std::vector<int16_t> stop();
    void cancel();

    bool recording() const { return recording_; }
    uint32_t sampleRate() const { return sampleRate_; }
    float seconds() const;
    float level() const { return level_; } // recent peak, 0..1, for a level meter
    const std::string& lastError() const { return lastError_; }

private:
    bool recording_ = false;
    uint32_t sampleRate_ = 16000;
    size_t maxSamples_ = 0;
    float level_ = 0.0f;
    std::vector<int16_t> samples_;
    std::string lastError_;

#ifdef __3DS__
    uint8_t* micBuf_ = nullptr;
    uint32_t micDataSize_ = 0;
    uint32_t readPos_ = 0;
    bool haveOddByte_ = false;
    uint8_t oddByte_ = 0;
#else
    uint32_t device_ = 0;
#endif

    void appendSamples(const int16_t* data, size_t count);
    void release();
};

// 16-bit mono WAV in memory. Removes DC offset and raises quiet recordings (the 3DS mic is
// quiet and noisy) to a normal level before upload.
std::string encodeWav(std::vector<int16_t> samples, uint32_t sampleRate);

// Non-blocking speech-to-text upload to an OpenAI-compatible /audio/transcriptions endpoint.
// Default target: Groq's free tier running whisper-large-v3-turbo.
class Transcriber {
public:
    static constexpr const char* kDefaultEndpoint = "https://api.groq.com/openai/v1/audio/transcriptions";
    static constexpr const char* kDefaultModel = "whisper-large-v3-turbo";

    Transcriber() = default;
    ~Transcriber();
    Transcriber(const Transcriber&) = delete;
    Transcriber& operator=(const Transcriber&) = delete;

    bool start(const std::string& endpoint, const std::string& apiKey,
               const std::string& model, std::string wavBytes);
    // Call every frame. Returns true on the frame the request finishes; then read text() or error().
    bool poll();
    void cancel();

    bool active() const { return active_; }
    const std::string& text() const { return text_; }
    const std::string& error() const { return error_; }

private:
    CURLM* multi_ = nullptr;
    CURL* easy_ = nullptr;
    curl_slist* headers_ = nullptr;
    curl_mime* mime_ = nullptr;
    std::string wav_;
    std::string response_;
    std::string text_;
    std::string error_;
    bool active_ = false;

    static size_t onWrite(char* ptr, size_t size, size_t nmemb, void* userdata);
    void finish();
};

} // namespace openui3ds

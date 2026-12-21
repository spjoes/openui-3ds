#pragma once

#include <cstddef>
#include <string>

namespace openui3ds {

// Turns a model's HTTP response body into OpenUI Lang text, as the bytes arrive. HttpStreamClient
// feeds it what curl receives. It has no network code, so tests can feed it bytes directly.
//
// It reads three kinds of body:
//   - OpenAI-compatible SSE from /v1/chat/completions: `data: {"choices":[{"delta":{"content":...}}]}`
//   - SSE from the Responses API (/v1/responses): `data: {"type":"response.output_text.delta","delta":...}`
//   - anything else, streamed as raw OpenUI Lang. A body that starts with `{` is held until
//     finish(), since it may be a JSON error or a non-streaming completion.
class SseDecoder {
public:
    void reset() { *this = SseDecoder{}; }

    void feed(const char* data, size_t len);
    void feed(const std::string& s) { feed(s.data(), s.size()); }

    // Call once the body has ended. Reads the text of a non-streaming JSON completion.
    void finish();

    // OpenUI Lang decoded since the last call
    std::string takeText();

    bool isSse() const { return mode_ == Mode::Sse; }
    bool done() const { return done_; }                  // [DONE] or response.completed arrived
    const std::string& status() const { return status_; } // "Thinking...", "Streaming OpenUI...", ...
    const std::string& error() const { return error_; }   // message of an `error` or `response.failed` event
    const std::string& heldBody() const { return buf_; }  // the body when it was held: an HTTP error's JSON

private:
    enum class Mode { Unknown, Sse, Raw, HeldJson };
    void decideMode();
    void readLines();
    void onLine(const std::string& line);
    void dispatch();
    void onData(const std::string& payload);

    Mode mode_ = Mode::Unknown;
    std::string buf_;
    std::string data_;           // the current event's data lines, joined with \n
    bool hasData_ = false;
    bool skipLf_ = false;        // the last line ended with \r, so a \n that follows is part of it
    std::string text_;
    std::string status_;
    std::string error_;
    bool done_ = false;
};

} // namespace openui3ds

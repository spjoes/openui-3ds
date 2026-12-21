#include "openui3ds/sse_decoder.hpp"

#include "openui/value.hpp"

namespace openui3ds {

namespace {

bool startsWith(const std::string& s, size_t at, const char* prefix) {
    return s.compare(at, std::char_traits<char>::length(prefix), prefix) == 0;
}

} // namespace

// The first bytes decide how the body is read. An SSE body starts with a field name or a
// comment. Raw OpenUI Lang can start with a statement such as `data = ...`, so the decision
// waits until the bytes can only be one of the two.
void SseDecoder::decideMode() {
    size_t at = 0;
    if (startsWith(buf_, 0, "\xEF\xBB\xBF")) at = 3;
    while (at < buf_.size() && (buf_[at] == ' ' || buf_[at] == '\t' || buf_[at] == '\r' || buf_[at] == '\n')) ++at;
    if (at == buf_.size()) return;
    if (buf_[at] == '{') {
        mode_ = Mode::HeldJson;
        return;
    }
    const std::string rest = buf_.substr(at);
    for (const char* field : {"data:", "event:", "id:", "retry:", ":"}) {
        std::string f(field);
        if (startsWith(rest, 0, field)) {
            mode_ = Mode::Sse;
            return;
        }
        if (rest.size() < f.size() && f.compare(0, rest.size(), rest) == 0) return; // could still be this field
    }
    mode_ = Mode::Raw;
}

void SseDecoder::feed(const char* data, size_t len) {
    buf_.append(data, len);
    if (mode_ == Mode::Unknown) decideMode();
    if (mode_ == Mode::Raw) {
        text_ += buf_;
        buf_.clear();
    } else if (mode_ == Mode::Sse) {
        readLines();
    }
}

// Lines end with \r\n, \n or \r (WHATWG HTML, "Server-sent events", 9.2.6). A \r at the end of
// the buffer may be the first half of \r\n, so skipLf_ drops a \n that arrives in the next read.
void SseDecoder::readLines() {
    size_t pos = 0;
    if (skipLf_ && !buf_.empty()) {
        if (buf_[0] == '\n') pos = 1;
        skipLf_ = false;
    }
    while (pos < buf_.size()) {
        size_t end = buf_.find_first_of("\r\n", pos);
        if (end == std::string::npos) break;
        onLine(buf_.substr(pos, end - pos));
        if (buf_[end] == '\r') {
            if (end + 1 < buf_.size()) {
                pos = end + (buf_[end + 1] == '\n' ? 2 : 1);
            } else {
                skipLf_ = true;
                pos = end + 1;
            }
        } else {
            pos = end + 1;
        }
    }
    buf_.erase(0, pos);
}

// A blank line ends the event. The data: lines of one event are one payload, joined with \n.
// Only data: matters here: event:, id:, retry: and comments carry nothing this client needs.
void SseDecoder::onLine(const std::string& line) {
    if (line.empty()) {
        dispatch();
        return;
    }
    if (line[0] == ':') return;
    size_t colon = line.find(':');
    std::string field = line.substr(0, colon);
    if (field != "data") return;
    std::string value;
    if (colon != std::string::npos) {
        size_t from = colon + 1;
        if (from < line.size() && line[from] == ' ') ++from;  // one space, no more
        value = line.substr(from);
    }
    if (hasData_) data_ += '\n';
    data_ += value;
    hasData_ = true;
}

void SseDecoder::dispatch() {
    if (!hasData_) return;
    std::string payload;
    payload.swap(data_);
    hasData_ = false;
    openui::Value probe;
    if (payload == "[DONE]" || payload.find('\n') == std::string::npos || openui::parseJson(payload, probe)) {
        onData(payload);
        return;
    }
    // Some servers send one JSON object per data: line and no blank line between them. When the
    // joined payload is not JSON, each line is read as its own payload.
    size_t pos = 0;
    while (pos <= payload.size()) {
        size_t nl = payload.find('\n', pos);
        if (nl == std::string::npos) nl = payload.size();
        onData(payload.substr(pos, nl - pos));
        pos = nl + 1;
    }
}

void SseDecoder::onData(const std::string& payload) {
    if (payload == "[DONE]") {
        done_ = true;
        return;
    }
    openui::Value doc;
    if (!openui::parseJson(payload, doc)) return;

    // Responses API events (/v1/responses, Sign in with ChatGPT)
    if (const openui::Value* evType = doc.getField("type"); evType && evType->isString()) {
        const std::string& et = evType->strVal;
        if (et == "response.output_text.delta") {
            status_ = "Streaming OpenUI...";
            const openui::Value* delta = doc.getField("delta");
            if (delta && delta->isString()) text_ += delta->strVal;
        } else if (et == "response.created" || et == "response.in_progress") {
            status_ = "Thinking...";
        } else if (et.find("web_search_call.in_progress") != std::string::npos ||
                   et.find("web_search_call.searching") != std::string::npos) {
            status_ = "Searching the web...";
        } else if (et.find("web_search_call.completed") != std::string::npos) {
            status_ = "Reading search results...";
        } else if (et.find("reasoning") != std::string::npos) {
            status_ = "Reasoning...";
        } else if (et == "response.completed") {
            done_ = true;
        } else if (et == "error" || et == "response.failed") {
            const openui::Value* errObj = doc.getField("error");
            if (!errObj && et == "response.failed") {
                if (const openui::Value* resp = doc.getField("response")) errObj = resp->getField("error");
            }
            const openui::Value* msg = errObj && errObj->isObject() ? errObj->getField("message") : doc.getField("message");
            error_ = msg && msg->isString() ? msg->strVal : "the model reported an error";
        }
    }

    // Chat Completions chunks (/v1/chat/completions: API keys, Ollama, OpenRouter)
    const openui::Value* choices = doc.getField("choices");
    if (choices && choices->isArray() && choices->arrVal && !choices->arrVal->empty()) {
        if (const openui::Value* delta = (*choices->arrVal)[0].getField("delta")) {
            const openui::Value* content = delta->getField("content");
            if (content && content->isString()) text_ += content->strVal;
        }
    }
    if (const openui::Value* errObj = doc.getField("error"); errObj && errObj->isObject() && error_.empty()) {
        const openui::Value* msg = errObj->getField("message");
        error_ = msg && msg->isString() ? msg->strVal : "the model reported an error";
    }
}

void SseDecoder::finish() {
    if (mode_ == Mode::Unknown) {
        // Too short to tell: the whole body is a few bytes of raw text or whitespace
        text_ += buf_;
        buf_.clear();
    } else if (mode_ == Mode::Sse) {
        // The SSE standard drops an event that the end of the body cuts off. A model's last
        // event can arrive without its blank line and still holds text, so it's read.
        if (!buf_.empty()) {
            onLine(buf_);
            buf_.clear();
        }
        dispatch();
    } else if (mode_ == Mode::HeldJson) {
        // A non-streaming completion: {"choices":[{"message":{"content":"..."}}]}
        openui::Value doc;
        if (openui::parseJson(buf_, doc)) {
            const openui::Value* choices = doc.getField("choices");
            if (choices && choices->isArray() && choices->arrVal && !choices->arrVal->empty()) {
                if (const openui::Value* m = (*choices->arrVal)[0].getField("message")) {
                    const openui::Value* c = m->getField("content");
                    if (c && c->isString()) text_ += c->strVal;
                }
            }
        }
    }
}

std::string SseDecoder::takeText() {
    std::string out;
    out.swap(text_);
    return out;
}

} // namespace openui3ds

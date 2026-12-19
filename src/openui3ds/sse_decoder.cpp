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

void SseDecoder::readLines() {
    size_t pos = 0;
    while (true) {
        size_t nl = buf_.find('\n', pos);
        if (nl == std::string::npos) break;
        std::string line = buf_.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = nl + 1;
        if (line.rfind("data:", 0) == 0) {
            size_t ws = 5;
            while (ws < line.size() && line[ws] == ' ') ++ws;
            onData(line.substr(ws));
        }
        // event:, id:, retry: and comment lines carry nothing this client needs
    }
    buf_.erase(0, pos);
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
        // A last event without its closing newline
        if (!buf_.empty()) feed("\n", 1);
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

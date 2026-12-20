#pragma once

#include "openui/evaluator.hpp"
#include "openui/parser.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace openui {

struct ValidationResult {
    bool valid = true;
    std::string failedRule;
    std::string message;
};

// Validates a value against an OpenUI validation rules object (spec/language.md section 5.4).
// Supports: required, email, url, numeric, minLength, maxLength, min, max, pattern.
ValidationResult validateValue(const Value& value, const Value& rules);

struct HostEvent {
    std::string type;                 // "continue_conversation", "open_url", or custom action name
    std::string humanFriendlyMessage;
    Value params;                     // Object (e.g. { context: ... } or { url: ... } or custom params)
    std::string formName;             // Empty if outside a Form
    Value formState;                  // Object snapshot at action execution time
};

struct ToolCallResult {
    bool ok = true;
    Value data;
    std::string error;
};

using ToolHandler = std::function<ToolCallResult(const Value& args)>;
using HostEventCallback = std::function<void(const HostEvent& ev)>;

struct FormFieldEntry {
    Value value;
    std::string componentType = "input";
    Value rules;
};

// Runtime for one program: streaming, $state, forms, validation, queries, mutations and actions.
class Session {
public:
    explicit Session(LibrarySpec lib);

    const LibrarySpec& library() const { return lib_; }
    LibrarySpec& libraryMut() { return lib_; }

    // Program lifecycle
    void reset();
    void setProgram(const std::string& fullSource);
    void pushChunk(const std::string& chunk);
    void finishStream();
    void applyPatch(const std::string& patchSource);

    bool isStreaming() const { return streaming_; }
    const Program& program() const { return program_; }
    const EvalResult& lastEval() const { return evalResult_; }
    const Value& rootTree() const { return evalResult_.root; }
    const std::string& rawSource() const { return rawSource_; }

    // State store ($variables)
    Value getState(const std::string& stateName) const;
    void setState(const std::string& stateName, Value val);
    void resetState(const std::string& stateName);
    const std::unordered_map<std::string, Value>& stateStore() const { return stateStore_; }

    // Form fields and validation
    void setFormField(const std::string& formName, const std::string& fieldName,
                      Value val, const std::string& componentType = "input",
                      const Value& rules = Value::makeNull());
    Value getFormField(const std::string& formName, const std::string& fieldName) const;
    bool validateForm(const std::string& formName,
                      std::unordered_map<std::string, std::string>* outFieldErrors = nullptr) const;
    const std::unordered_map<std::string, std::string>& fieldErrors() const { return lastFieldErrors_; }

    // Tools and host events
    void registerTool(const std::string& name, ToolHandler handler);
    void setEventCallback(HostEventCallback cb) { eventCallback_ = std::move(cb); }
    // The most recent host events, oldest first (at most MAX_EMITTED_EVENTS are kept)
    static constexpr size_t MAX_EMITTED_EVENTS = 64;
    const std::vector<HostEvent>& emittedEvents() const { return emittedEvents_; }
    void clearEmittedEvents() { emittedEvents_.clear(); }

    // Runs an ActionList. Inside a Form, it validates the form first and stops if it's invalid.
    bool dispatchAction(const ActionList& actions, const std::string& formName = "");

    // Rebuilds the tree from the current state, query and mutation values
    void reevaluate();

    // Advance timed Query refreshes (spec/language.md section 6.1, 4th argument refreshSeconds)
    void tick(uint64_t nowMs);

private:
    LibrarySpec lib_;
    StreamingParser streamer_;
    std::string rawSource_;
    Program program_;
    EvalResult evalResult_;
    bool streaming_ = false;

    std::unordered_map<std::string, Value> stateStore_;
    std::unordered_map<std::string, bool> userModifiedState_;
    // formName -> fieldName -> entry ("" = page-level scope)
    std::unordered_map<std::string, std::unordered_map<std::string, FormFieldEntry>> formFields_;
    std::unordered_map<std::string, std::string> lastFieldErrors_;

    std::unordered_map<std::string, ToolHandler> tools_;
    std::unordered_map<std::string, Value> queryResults_;
    std::unordered_map<std::string, std::string> lastQueryArgsJson_;
    std::unordered_map<std::string, uint64_t> lastQueryRunMs_;
    std::unordered_map<std::string, Value> mutationResults_;
    std::set<std::string> cyclicQueries_;
    std::unordered_map<std::string, std::set<std::string>> queryDeps_;

    // Spec 6.1: a query that reads another query's result waits until that query has one
    bool queryReady(const QueryDef& q) const;

    HostEventCallback eventCallback_;
    std::vector<HostEvent> emittedEvents_;

    void applyStateDefaults(const std::unordered_map<std::string, Value>& defaults);
    void runQueries(bool forceAll);
    bool runSingleQuery(const QueryDef& q, bool force);
    bool runSingleMutation(const MutationDef& m);
    Value buildFormStateSnapshot(const std::string& formName) const;
    void emitEvent(const HostEvent& ev); // records it (capped) and calls the host callback
};

} // namespace openui

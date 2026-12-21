#pragma once

#include "openui/evaluator.hpp"
#include "openui/parser.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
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

// An async tool starts its work and returns. The host delivers the result later, from its main
// loop, with Session::completeToolCall(id, result). It may also call that from inside the
// handler, which then behaves like a synchronous tool. Ids are never reused.
using ToolCallId = uint64_t;
using AsyncToolHandler = std::function<void(ToolCallId id, const Value& args)>;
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
    void registerAsyncTool(const std::string& name, AsyncToolHandler handler);
    // Delivers an async tool's result (spec 6.1 to 6.3). Returns false and changes nothing when
    // the call is unknown or stale: its query's arguments changed or it was fetched again since,
    // or reset(), setProgram() or a new stream replaced the program it was made for.
    bool completeToolCall(ToolCallId id, ToolCallResult result);
    size_t pendingToolCalls() const { return pendingCalls_.size(); }
    // Spec 6.1 __openui_loading / __openui_refetching, for the host: a fetch is in flight and
    // the query has no result yet (its defaults show), or it has one (that result stays visible)
    bool isQueryLoading(const std::string& queryId) const;
    bool isQueryRefetching(const std::string& queryId) const;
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

    struct ToolEntry {
        ToolHandler sync;
        AsyncToolHandler async;
    };
    // A tool call that hasn't delivered its result yet
    struct PendingCall {
        bool isMutation = false;
        std::string statementId;
        std::string toolName;
        bool inHandler = false;  // completeToolCall from inside the handler stores the result here
        bool completed = false;
        ToolCallResult result;
        // A mutation run by an action: the steps after it, which run once it succeeds (spec 6.3)
        bool resumesAction = false;
        std::vector<ActionCall> remainingSteps;
        std::string formName;
    };
    enum class RunOutcome { Failed, Succeeded, Pending };

    std::unordered_map<std::string, ToolEntry> tools_;
    std::map<ToolCallId, PendingCall> pendingCalls_;
    ToolCallId nextCallId_ = 1;
    std::unordered_map<std::string, ToolCallId> queryInFlight_;     // query id -> latest call
    std::unordered_map<std::string, ToolCallId> mutationInFlight_;  // mutation id -> its call
    std::unordered_map<std::string, Value> queryResults_;
    std::unordered_map<std::string, std::string> lastQueryArgsJson_;
    std::unordered_map<std::string, uint64_t> lastQueryRunMs_;
    std::unordered_map<std::string, Value> mutationResults_;
    std::set<std::string> cyclicQueries_;
    std::unordered_map<std::string, std::set<std::string>> queryDeps_;
    // Spec 8.2 and 8.3: a query or mutation whose last call failed keeps its tool-not-found or
    // tool-error in the error list until a call succeeds. Keyed by statement id.
    std::map<std::string, OpenUIError> toolErrors_;
    bool toolErrorsChanged_ = false;  // a query's error changed since the last reevaluate
    bool setToolError(const std::string& statementId, bool isMutation, const std::string& code,
                      const std::string& toolName, const std::string& detail);
    bool clearToolError(const std::string& statementId);

    // Spec 6.1: a query whose latest fetch failed keeps the queries that read it waiting until
    // a fetch succeeds. Unlike toolErrors_, a new stream doesn't clear this: it's the state of
    // the query's data, not the error list.
    std::set<std::string> failedQueries_;

    // Spec 6.1: a query that reads another query's result waits until that query has one, and
    // while that query's latest fetch has failed
    bool queryReady(const QueryDef& q) const;
    // The program's queries with each one after the queries it reads, so one pass never runs a
    // query on an upstream result that the same pass is about to replace or mark failed
    std::vector<const QueryDef*> queriesInDependencyOrder() const;

    HostEventCallback eventCallback_;
    std::vector<HostEvent> emittedEvents_;

    void applyStateDefaults(const std::unordered_map<std::string, Value>& defaults);
    void runQueries(bool forceAll);
    bool runSingleQuery(const QueryDef& q, bool force);
    RunOutcome runSingleMutation(const MutationDef& m, ToolCallId* pendingId);
    bool runActionSteps(const std::vector<ActionCall>& steps, size_t from, const std::string& formName);
    // Calls a tool. Returns true with `out` set when the result is already known, false while
    // the call is in flight (it stays in pendingCalls_ under `id`).
    bool invokeTool(const ToolEntry& tool, ToolCallId id, const Value& args, ToolCallResult& out);
    bool applyQueryResult(const std::string& queryId, const std::string& toolName, ToolCallResult res);
    bool applyMutationResult(const std::string& mutationId, const std::string& toolName, ToolCallResult res);
    void dropPendingCalls();  // forget calls made for the program being replaced
    Value buildFormStateSnapshot(const std::string& formName) const;
    void emitEvent(const HostEvent& ev); // records it (capped) and calls the host callback
};

} // namespace openui

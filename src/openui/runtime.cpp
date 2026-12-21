#include "openui/runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <regex>

namespace openui {

namespace {

bool isEmptyForValidation(const Value& v) {
    if (v.isNull()) return true;
    if (v.isString()) return v.strVal.empty();
    if (v.isArray()) return !v.arrVal || v.arrVal->empty();
    if (v.isObject()) return !v.objVal || v.objVal->empty();
    return false;
}

bool isValidEmail(const std::string& s) {
    // Spec 5.4: ^[^\s@]+@[^\s@]+\.[^\s@]+$
    if (s.empty()) return false;
    size_t at = s.find('@');
    if (at == std::string::npos || at == 0) return false;
    if (s.find('@', at + 1) != std::string::npos) return false;
    for (unsigned char c : s) {
        if (std::isspace(c)) return false;
    }
    size_t dot = s.find('.', at + 1);
    if (dot == std::string::npos || dot == at + 1 || dot == s.size() - 1) return false;
    return true;
}

bool isValidUrl(const std::string& s) {
    // Spec 5.4: absolute URL with a scheme and a host
    size_t schemeEnd = s.find("://");
    if (schemeEnd == std::string::npos || schemeEnd == 0) return false;
    // Scheme starts with alpha, followed by alnum/+/-/.
    if (!std::isalpha(static_cast<unsigned char>(s[0]))) return false;
    for (size_t i = 1; i < schemeEnd; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (!std::isalnum(c) && c != '+' && c != '-' && c != '.') return false;
    }
    size_t hostStart = schemeEnd + 3;
    if (hostStart >= s.size()) return false;
    size_t hostEnd = s.find_first_of("/?#", hostStart);
    std::string host = (hostEnd == std::string::npos) ? s.substr(hostStart) : s.substr(hostStart, hostEnd - hostStart);
    if (host.empty()) return false;
    for (unsigned char c : host) {
        if (std::isspace(c)) return false;
    }
    return true;
}

bool isValidNumeric(const Value& v) {
    // Spec 5.4: number not NaN, or non-blank string whose parseFloat is not NaN ("12abc" passes)
    if (v.isNumber()) return !std::isnan(v.numVal);
    if (v.isString()) {
        size_t i = 0;
        while (i < v.strVal.size() && std::isspace(static_cast<unsigned char>(v.strVal[i]))) i++;
        if (i >= v.strVal.size()) return false;
        const char* start = v.strVal.c_str() + i;
        char* endPtr = nullptr;
        double d = std::strtod(start, &endPtr);
        return (endPtr != start) && !std::isnan(d);
    }
    return false;
}

// minLength / maxLength as a count. Clamped before the cast, which is undefined for huge values.
size_t lengthLimit(const Value& param) {
    double n = std::max(0.0, param.toNumber()); // NaN becomes 0
    return n >= 1e9 ? static_cast<size_t>(1000000000) : static_cast<size_t>(n);
}

} // namespace

ValidationResult validateValue(const Value& value, const Value& rules) {
    if (!rules.isObject() || !rules.objVal) return {true, "", ""};

    if (const Value* req = rules.getField("required")) {
        if (req->toBoolean() && isEmptyForValidation(value)) {
            return {false, "required", "This field is required"};
        }
    }

    // Spec 5.4: Every rule except required skips empty values
    if (isEmptyForValidation(value)) return {true, "", ""};

    for (const auto& kv : *rules.objVal) {
        const std::string& rule = kv.first;
        const Value& param = kv.second;
        if (rule == "required") continue;

        if (rule == "email" && param.toBoolean()) {
            if (!value.isString() || !isValidEmail(value.strVal)) {
                return {false, "email", "Must be a valid email address"};
            }
        } else if (rule == "url" && param.toBoolean()) {
            if (!value.isString() || !isValidUrl(value.strVal)) {
                return {false, "url", "Must be a valid URL"};
            }
        } else if (rule == "numeric" && param.toBoolean()) {
            if (!isValidNumeric(value)) {
                return {false, "numeric", "Must be a number"};
            }
        } else if (rule == "minLength") {
            size_t minLen = lengthLimit(param);
            size_t len = value.isString() ? value.strVal.size()
                       : (value.isArray() && value.arrVal ? value.arrVal->size() : 0);
            if (len < minLen) {
                return {false, "minLength", "Must be at least " + std::to_string(minLen) + " characters"};
            }
        } else if (rule == "maxLength") {
            size_t maxLen = lengthLimit(param);
            size_t len = value.isString() ? value.strVal.size()
                       : (value.isArray() && value.arrVal ? value.arrVal->size() : 0);
            if (len > maxLen) {
                return {false, "maxLength", "Must be at most " + std::to_string(maxLen) + " characters"};
            }
        } else if (rule == "min") {
            double minV = param.toNumber();
            if (value.toNumber() < minV) {
                return {false, "min", "Must be at least " + jsNumberToString(minV)};
            }
        } else if (rule == "max") {
            double maxV = param.toNumber();
            if (value.toNumber() > maxV) {
                return {false, "max", "Must be at most " + jsNumberToString(maxV)};
            }
        } else if (rule == "pattern" && param.isString()) {
            try {
                std::regex re(param.strVal);
                std::string s = value.toDisplayString();
                if (!std::regex_search(s, re)) {
                    return {false, "pattern", "Does not match required pattern"};
                }
            } catch (...) {
                // Ignore invalid regex without crashing
            }
        }
    }

    return {true, "", ""};
}

Session::Session(LibrarySpec lib) : lib_(std::move(lib)), streamer_(lib_) {}

void Session::reset() {
    streamer_.reset();
    rawSource_.clear();
    program_ = Program{};
    evalResult_ = EvalResult{};
    streaming_ = false;
    stateStore_.clear();
    userModifiedState_.clear();
    formFields_.clear();
    lastFieldErrors_.clear();
    queryResults_.clear();
    lastQueryArgsJson_.clear();
    lastQueryRunMs_.clear();
    mutationResults_.clear();
    cyclicQueries_.clear();
    emittedEvents_.clear();
    toolErrors_.clear();
    failedQueries_.clear();
    pendingCalls_.clear();
    queryInFlight_.clear();
    mutationInFlight_.clear();
}

void Session::setProgram(const std::string& fullSource) {
    dropPendingCalls();
    rawSource_ = fullSource;
    streaming_ = false;
    program_ = parseProgram(fullSource, lib_, false);
    reevaluate();
    runQueries(false);
}

void Session::pushChunk(const std::string& chunk) {
    if (!streaming_) {
        // A new stream replaces the program, so a call made for the old one can't land in it.
        // Its query runs again when this stream ends. Spec 8.3: the stream starts with no errors.
        dropPendingCalls();
        toolErrors_.clear();
    }
    streaming_ = true;
    program_ = streamer_.push(chunk);
    rawSource_ = streamer_.rawBuffer();
    reevaluate();
}

void Session::finishStream() {
    streaming_ = false;
    program_ = streamer_.finish();
    rawSource_ = streamer_.rawBuffer();
    reevaluate();
    runQueries(false);
}

void Session::applyPatch(const std::string& patchSource) {
    std::string merged = mergeStatements(rawSource_, patchSource);
    setProgram(merged);
}

void Session::applyStateDefaults(const std::unordered_map<std::string, Value>& defaults) {
    // Spec 5.1: Defaults apply only when the variable has not been modified by the user.
    // While streaming, a default from a truncated statement is replaced when the full statement arrives.
    for (const auto& kv : defaults) {
        if (!userModifiedState_[kv.first]) {
            stateStore_[kv.first] = kv.second;
        }
    }
    // A cut-off name such as "$u" (on its way to "$urgentOnly") is declared only while the
    // stream is mid-token. Drop it once no statement declares it, unless the user set it.
    for (auto it = stateStore_.begin(); it != stateStore_.end();) {
        auto mod = userModifiedState_.find(it->first);
        bool userSet = mod != userModifiedState_.end() && mod->second;
        if (!defaults.count(it->first) && !userSet) it = stateStore_.erase(it);
        else ++it;
    }
}

void Session::reevaluate() {
    EvalContext ctx;
    ctx.program = &program_;
    ctx.library = &lib_;
    ctx.stateStore = &stateStore_;
    ctx.queryResults = &queryResults_;
    ctx.mutationResults = &mutationResults_;
    ctx.isStreaming = streaming_;

    // The defaults don't read the state store, so they go into it before the tree is built,
    // which then reads them in one pass.
    evalResult_ = evaluateProgram(ctx, [this](const EvalResult& r) { applyStateDefaults(r.stateDefaults); });
    toolErrorsChanged_ = false;

    // The failed tool calls of queries and mutations still in the program, in program order
    if (toolErrors_.empty()) return;
    std::set<std::string> live;
    for (const auto& q : program_.queries) {
        live.insert(q.id);
        auto it = toolErrors_.find(q.id);
        if (it != toolErrors_.end()) evalResult_.errors.push_back(it->second);
    }
    for (const auto& m : program_.mutations) {
        live.insert(m.id);
        auto it = toolErrors_.find(m.id);
        if (it != toolErrors_.end()) evalResult_.errors.push_back(it->second);
    }
    // A statement a patch removed takes its error with it
    for (auto it = toolErrors_.begin(); it != toolErrors_.end();) {
        if (!streaming_ && !live.count(it->first)) it = toolErrors_.erase(it);
        else ++it;
    }
}

bool Session::setToolError(const std::string& statementId, bool isMutation, const std::string& code,
                           const std::string& toolName, const std::string& detail) {
    OpenUIError err;
    err.source = isMutation ? "mutation" : "query";
    err.code = code;
    err.statementId = statementId;
    err.component = isMutation ? "Mutation" : "Query";
    err.toolName = toolName;
    const char* kind = isMutation ? "Mutation" : "Query";
    if (code == "tool-not-found") {
        err.message = std::string(kind) + " tool \"" + toolName + "\" not found";
        // Spec 6.4: the hint lists the tools
        std::vector<std::string> names;
        for (const auto& kv : tools_) names.push_back(kv.first);
        std::sort(names.begin(), names.end());
        if (!names.empty()) {
            err.hint = "Available tools: ";
            for (size_t i = 0; i < names.size(); ++i) err.hint += (i ? ", " : "") + names[i];
        }
    } else {
        err.message = std::string(kind) + " \"" + toolName + "\" failed: " + detail;
    }
    auto it = toolErrors_.find(statementId);
    if (it != toolErrors_.end() && it->second.code == err.code && it->second.message == err.message &&
        it->second.hint == err.hint) {
        return false;
    }
    toolErrors_[statementId] = std::move(err);
    return true;
}

bool Session::clearToolError(const std::string& statementId) {
    return toolErrors_.erase(statementId) > 0;
}

void Session::tick(uint64_t nowMs) {
    if (streaming_ || program_.queries.empty()) return;
    bool anyUpdated = false;
    EvalContext ctx;
    ctx.program = &program_;
    ctx.library = &lib_;
    ctx.stateStore = &stateStore_;
    ctx.queryResults = &queryResults_;
    ctx.mutationResults = &mutationResults_;
    ctx.isStreaming = false;

    for (const auto& q : program_.queries) {
        if (!q.refreshExpr || cyclicQueries_.count(q.id) || !queryReady(q)) continue;
        if (queryInFlight_.count(q.id)) continue;  // a slow tool's refresh waits for its last fetch
        double sec = evaluateStandaloneExpr(q.refreshExpr, ctx).toNumber();
        // Zero, negative, NaN and infinite intervals never refresh. A finite interval too long
        // for a uint64_t of milliseconds is held at the largest one.
        if (!(sec > 0.0) || !std::isfinite(sec)) continue;
        double ms = sec * 1000.0;
        uint64_t intervalMs = ms >= 18446744073709549568.0 ? UINT64_MAX : static_cast<uint64_t>(ms);
        uint64_t last = lastQueryRunMs_.count(q.id) ? lastQueryRunMs_[q.id] : 0;
        if (last == 0 || (nowMs - last) >= intervalMs) {
            lastQueryRunMs_[q.id] = nowMs;
            if (runSingleQuery(q, true)) anyUpdated = true;
        }
    }
    if (anyUpdated) {
        reevaluate();
        runQueries(false);  // queries that read a refreshed result run again
    } else if (toolErrorsChanged_) {
        reevaluate();
    }
}

Value Session::getState(const std::string& stateName) const {
    auto it = stateStore_.find(stateName);
    return (it != stateStore_.end()) ? it->second : Value::makeNull();
}

void Session::setState(const std::string& stateName, Value val) {
    stateStore_[stateName] = std::move(val);
    userModifiedState_[stateName] = true;
    reevaluate();
    if (!streaming_) {
        runQueries(false);
    }
}

void Session::resetState(const std::string& stateName) {
    auto it = evalResult_.stateDefaults.find(stateName);
    if (it != evalResult_.stateDefaults.end()) {
        stateStore_[stateName] = it->second;
    } else {
        stateStore_[stateName] = Value::makeNull();
    }
    userModifiedState_[stateName] = false;
    reevaluate();
    if (!streaming_) {
        runQueries(false);
    }
}

void Session::setFormField(const std::string& formName, const std::string& fieldName,
                           Value val, const std::string& componentType, const Value& rules) {
    auto& entry = formFields_[formName][fieldName];
    entry.value = std::move(val);
    entry.componentType = componentType;
    if (!rules.isNull()) entry.rules = rules;
}

Value Session::getFormField(const std::string& formName, const std::string& fieldName) const {
    auto fit = formFields_.find(formName);
    if (fit == formFields_.end()) return Value::makeNull();
    auto it = fit->second.find(fieldName);
    return (it != fit->second.end()) ? it->second.value : Value::makeNull();
}

bool Session::validateForm(const std::string& formName,
                           std::unordered_map<std::string, std::string>* outFieldErrors) const {
    bool allValid = true;
    auto fit = formFields_.find(formName);
    if (fit == formFields_.end()) return true;
    for (const auto& kv : fit->second) {
        ValidationResult r = validateValue(kv.second.value, kv.second.rules);
        if (!r.valid) {
            allValid = false;
            if (outFieldErrors) (*outFieldErrors)[kv.first] = r.message;
        }
    }
    return allValid;
}

void Session::registerTool(const std::string& name, ToolHandler handler) {
    tools_[name] = ToolEntry{std::move(handler), nullptr};
}

void Session::registerAsyncTool(const std::string& name, AsyncToolHandler handler) {
    tools_[name] = ToolEntry{nullptr, std::move(handler)};
}

bool Session::invokeTool(const ToolEntry& tool, ToolCallId id, const Value& args, ToolCallResult& out) {
    if (tool.sync) {
        out = tool.sync(args);
        pendingCalls_.erase(id);
        return true;
    }
    pendingCalls_[id].inHandler = true;
    tool.async(id, args);
    auto it = pendingCalls_.find(id);
    if (it == pendingCalls_.end()) return false;
    it->second.inHandler = false;
    if (!it->second.completed) return false;
    out = std::move(it->second.result);
    pendingCalls_.erase(it);
    return true;
}

void Session::dropPendingCalls() {
    // A query that was in flight runs again for the new program, even with the same arguments.
    // A mutation that was in flight goes back to idle, and the rest of its action never runs.
    for (const auto& kv : queryInFlight_) lastQueryArgsJson_.erase(kv.first);
    for (const auto& kv : mutationInFlight_) mutationResults_.erase(kv.first);
    pendingCalls_.clear();
    queryInFlight_.clear();
    mutationInFlight_.clear();
}

bool Session::completeToolCall(ToolCallId id, ToolCallResult result) {
    auto it = pendingCalls_.find(id);
    if (it == pendingCalls_.end()) return false;
    if (it->second.inHandler) {
        if (it->second.completed) return false;
        it->second.completed = true;
        it->second.result = std::move(result);
        return true;
    }
    PendingCall call = std::move(it->second);
    pendingCalls_.erase(it);

    if (!call.isMutation) {
        // Only the latest fetch may land. runSingleQuery drops a call when its arguments change.
        auto qi = queryInFlight_.find(call.statementId);
        if (qi == queryInFlight_.end() || qi->second != id) return false;
        queryInFlight_.erase(qi);
        if (applyQueryResult(call.statementId, call.toolName, std::move(result))) {
            reevaluate();
            runQueries(false);  // queries that read it run again, or for the first time
        } else if (toolErrorsChanged_) {
            reevaluate();
        }
        return true;
    }

    auto mi = mutationInFlight_.find(call.statementId);
    if (mi == mutationInFlight_.end() || mi->second != id) return false;
    mutationInFlight_.erase(mi);
    bool ok = applyMutationResult(call.statementId, call.toolName, std::move(result));
    // Spec 6.3: the action awaited this mutation. It goes on if it succeeded and stops if not.
    if (ok && call.resumesAction) runActionSteps(call.remainingSteps, 0, call.formName);
    return true;
}

bool Session::isQueryLoading(const std::string& queryId) const {
    return queryInFlight_.count(queryId) && !queryResults_.count(queryId);
}

bool Session::isQueryRefetching(const std::string& queryId) const {
    return queryInFlight_.count(queryId) && queryResults_.count(queryId);
}

bool Session::queryReady(const QueryDef& q) const {
    auto it = queryDeps_.find(q.id);
    if (it == queryDeps_.end()) return true;
    for (const auto& dep : it->second) {
        if (!queryResults_.count(dep) || failedQueries_.count(dep)) return false;
    }
    return true;
}

std::vector<const QueryDef*> Session::queriesInDependencyOrder() const {
    // Kahn's algorithm over queryDeps_, keeping program order among queries that are ready
    // together. Queries in a cycle never become ready. They don't run (spec 6.1), so they go last.
    const auto& qs = program_.queries;
    std::unordered_map<std::string, size_t> index;
    for (size_t i = 0; i < qs.size(); ++i) index[qs[i].id] = i;
    std::vector<size_t> waitingOn(qs.size(), 0);
    std::vector<std::vector<size_t>> readers(qs.size());
    for (size_t i = 0; i < qs.size(); ++i) {
        auto d = queryDeps_.find(qs[i].id);
        if (d == queryDeps_.end()) continue;
        for (const auto& dep : d->second) {
            auto j = index.find(dep);
            if (j == index.end() || j->second == i) continue;
            ++waitingOn[i];
            readers[j->second].push_back(i);
        }
    }
    std::vector<size_t> queue;
    for (size_t i = 0; i < qs.size(); ++i) {
        if (waitingOn[i] == 0) queue.push_back(i);
    }
    std::vector<const QueryDef*> order;
    order.reserve(qs.size());
    for (size_t k = 0; k < queue.size(); ++k) {
        order.push_back(&qs[queue[k]]);
        for (size_t r : readers[queue[k]]) {
            if (--waitingOn[r] == 0) queue.push_back(r);
        }
    }
    for (size_t i = 0; i < qs.size(); ++i) {
        if (waitingOn[i] > 0) order.push_back(&qs[i]);
    }
    return order;
}

void Session::runQueries(bool forceAll) {
    if (streaming_) return;
    std::vector<OpenUIError> cycleErrs;
    cyclicQueries_ = detectQueryCycles(program_, cycleErrs);
    queryDeps_ = queryDependencies(program_);

    // Spec 6.1: a query that reads another query's result waits until that result arrives, and
    // runs again whenever it changes. Each pass runs the queries whose inputs are ready. A query
    // runs again only when its arguments changed, so this stops once results stop changing.
    // Queries form no cycle here, so a chain of N queries settles within N passes.
    std::set<std::string> forced;
    bool anyChanged = false;
    const std::vector<const QueryDef*> order = queriesInDependencyOrder();
    for (size_t pass = 0; pass <= order.size(); ++pass) {
        bool changed = false;
        for (const QueryDef* q : order) {
            if (cyclicQueries_.count(q->id) || !queryReady(*q)) continue;
            bool force = forceAll && forced.insert(q->id).second;
            if (runSingleQuery(*q, force)) changed = true;
        }
        if (!changed) break;
        anyChanged = true;
    }
    if (anyChanged || toolErrorsChanged_) {
        reevaluate();
    }
}

bool Session::runSingleQuery(const QueryDef& q, bool force) {
    EvalContext ctx;
    ctx.program = &program_;
    ctx.library = &lib_;
    ctx.stateStore = &stateStore_;
    ctx.queryResults = &queryResults_;
    ctx.mutationResults = &mutationResults_;
    ctx.isStreaming = false;

    Value toolNameVal = evaluateStandaloneExpr(q.toolExpr, ctx);
    std::string toolName = toolNameVal.toDisplayString();
    Value argsVal = q.argsExpr ? evaluateStandaloneExpr(q.argsExpr, ctx) : Value::makeObject();
    std::string argsKey = toolName + ":" + argsVal.toJson();

    if (!force && lastQueryArgsJson_.count(q.id) && lastQueryArgsJson_[q.id] == argsKey) {
        return false;
    }
    lastQueryArgsJson_[q.id] = argsKey;

    // Spec 6.1: a result for stale arguments is discarded. The call in flight, if any, was made
    // for the arguments just replaced, or for the same ones on a forced run, which starts a new
    // call. Either way it can't land, even when no new call starts because the tool is missing.
    auto stale = queryInFlight_.find(q.id);
    if (stale != queryInFlight_.end()) {
        pendingCalls_.erase(stale->second);
        queryInFlight_.erase(stale);
    }

    auto it = tools_.find(toolName);
    if (it == tools_.end()) {
        // Spec 8.2: the query keeps its defaults or last good data, and reports the error
        failedQueries_.insert(q.id);
        if (setToolError(q.id, false, "tool-not-found", toolName, "")) toolErrorsChanged_ = true;
        return false;
    }

    // Spec 6.1: while it's in flight, the previous result (or the defaults) stays visible
    ToolCallId id = nextCallId_++;
    PendingCall& pc = pendingCalls_[id];
    pc.statementId = q.id;
    pc.toolName = toolName;
    queryInFlight_[q.id] = id;
    ToolCallResult res;
    if (!invokeTool(it->second, id, argsVal, res)) return false;
    auto qi = queryInFlight_.find(q.id);
    if (qi != queryInFlight_.end() && qi->second == id) queryInFlight_.erase(qi);
    return applyQueryResult(q.id, toolName, std::move(res));
}

bool Session::applyQueryResult(const std::string& queryId, const std::string& toolName, ToolCallResult res) {
    if (res.ok) {
        failedQueries_.erase(queryId);
        if (clearToolError(queryId)) toolErrorsChanged_ = true;
        queryResults_[queryId] = std::move(res.data);
        return true;
    }
    failedQueries_.insert(queryId);
    if (setToolError(queryId, false, "tool-error", toolName, res.error)) toolErrorsChanged_ = true;
    return false;
}

Session::RunOutcome Session::runSingleMutation(const MutationDef& m, ToolCallId* pendingId) {
    // Spec 6.2: while loading, a second run is rejected
    if (mutationInFlight_.count(m.id)) return RunOutcome::Failed;

    EvalContext ctx;
    ctx.program = &program_;
    ctx.library = &lib_;
    ctx.stateStore = &stateStore_;
    ctx.queryResults = &queryResults_;
    ctx.mutationResults = &mutationResults_;
    ctx.isStreaming = false;

    Value toolNameVal = evaluateStandaloneExpr(m.toolExpr, ctx);
    std::string toolName = toolNameVal.toDisplayString();
    Value argsVal = m.argsExpr ? evaluateStandaloneExpr(m.argsExpr, ctx) : Value::makeObject();

    auto it = tools_.find(toolName);
    if (it == tools_.end()) {
        setToolError(m.id, true, "tool-not-found", toolName, "");
        mutationResults_[m.id] = Value::makeObject({
            {"status", Value::makeString("error")},
            {"data", Value::makeNull()},
            {"error", Value::makeString("Unknown tool: " + toolName)}
        });
        reevaluate();
        return RunOutcome::Failed;
    }

    ToolCallId id = nextCallId_++;
    PendingCall& pc = pendingCalls_[id];
    pc.isMutation = true;
    pc.statementId = m.id;
    pc.toolName = toolName;
    ToolCallResult res;
    if (invokeTool(it->second, id, argsVal, res)) {
        return applyMutationResult(m.id, toolName, std::move(res)) ? RunOutcome::Succeeded : RunOutcome::Failed;
    }

    // Spec 6.2: status is loading until the result arrives. The last data stays readable.
    mutationInFlight_[m.id] = id;
    auto prev = mutationResults_.find(m.id);
    const Value* prevData = prev != mutationResults_.end() ? prev->second.getField("data") : nullptr;
    mutationResults_[m.id] = Value::makeObject({
        {"status", Value::makeString("loading")},
        {"data", prevData ? *prevData : Value::makeNull()},
        {"error", Value::makeNull()}
    });
    reevaluate();
    if (pendingId) *pendingId = id;
    return RunOutcome::Pending;
}

bool Session::applyMutationResult(const std::string& mutationId, const std::string& toolName, ToolCallResult res) {
    if (res.ok) {
        clearToolError(mutationId);
        mutationResults_[mutationId] = Value::makeObject({
            {"status", Value::makeString("success")},
            {"data", std::move(res.data)},
            {"error", Value::makeNull()}
        });
    } else {
        setToolError(mutationId, true, "tool-error", toolName, res.error);
        mutationResults_[mutationId] = Value::makeObject({
            {"status", Value::makeString("error")},
            {"data", Value::makeNull()},
            {"error", Value::makeString(res.error)}
        });
    }
    reevaluate();
    return res.ok;
}

Value Session::buildFormStateSnapshot(const std::string& formName) const {
    Value snap = Value::makeObject();
    if (!formName.empty()) {
        Value formObj = Value::makeObject();
        auto fit = formFields_.find(formName);
        if (fit != formFields_.end()) {
            for (const auto& kv : fit->second) {
                formObj.setField(kv.first, Value::makeObject({
                    {"value", kv.second.value},
                    {"componentType", Value::makeString(kv.second.componentType)}
                }));
            }
        }
        snap.setField(formName, std::move(formObj));
    } else {
        for (const auto& kv : stateStore_) {
            snap.setField(kv.first, kv.second);
        }
        auto fit = formFields_.find("");
        if (fit != formFields_.end()) {
            for (const auto& kv : fit->second) {
                snap.setField(kv.first, Value::makeObject({
                    {"value", kv.second.value},
                    {"componentType", Value::makeString(kv.second.componentType)}
                }));
            }
        }
    }
    return snap;
}

bool Session::dispatchAction(const ActionList& actions, const std::string& formName) {
    // Inside a form, an invalid form blocks every action
    if (!formName.empty()) {
        lastFieldErrors_.clear();
        if (!validateForm(formName, &lastFieldErrors_)) {
            return false;
        }
    }

    // Spec 4: queries and mutations MUST NOT run while streaming. An action with @Run does
    // nothing until the stream ends, so a later step such as @Reset can't act as if it ran.
    if (streaming_) {
        for (const auto& a : actions.actions) {
            if (a.name == "Run") return false;
        }
    }

    return runActionSteps(actions.actions, 0, formName);
}

bool Session::runActionSteps(const std::vector<ActionCall>& steps, size_t from, const std::string& formName) {
    for (size_t i = from; i < steps.size(); ++i) {
        const ActionCall& a = steps[i];
        if (a.name == "Set") {
            if (a.args.size() >= 2 && a.args[0].isString()) {
                // Spec 6.3: the value is evaluated when the action runs, so it sees what earlier
                // steps in the same Action([...]) wrote.
                Value v = a.args[1];
                if (a.setValueExpr) {
                    EvalContext ctx;
                    ctx.program = &program_;
                    ctx.library = &lib_;
                    ctx.stateStore = &stateStore_;
                    ctx.queryResults = &queryResults_;
                    ctx.mutationResults = &mutationResults_;
                    ctx.isStreaming = streaming_;
                    v = evaluateStandaloneExpr(a.setValueExpr, ctx, a.setLocals.get());
                }
                setState(a.args[0].strVal, std::move(v));
            }
        } else if (a.name == "Reset") {
            for (const auto& target : a.args) {
                if (target.isString()) resetState(target.strVal);
            }
        } else if (a.name == "Run") {
            if (!a.args.empty() && a.args[0].isString()) {
                const std::string& refId = a.args[0].strVal;
                bool handled = false;
                for (const auto& m : program_.mutations) {
                    if (m.id == refId) {
                        handled = true;
                        ToolCallId pendingId = 0;
                        RunOutcome r = runSingleMutation(m, &pendingId);
                        if (r == RunOutcome::Failed) {
                            return false; // Spec 6.3: failed mutation stops remaining actions
                        }
                        if (r == RunOutcome::Pending) {
                            // Spec 6.3: a mutation run is awaited. The rest runs when it succeeds.
                            auto pit = pendingCalls_.find(pendingId);
                            if (pit != pendingCalls_.end() && i + 1 < steps.size()) {
                                pit->second.resumesAction = true;
                                pit->second.remainingSteps.assign(steps.begin() + static_cast<std::ptrdiff_t>(i) + 1, steps.end());
                                pit->second.formName = formName;
                            }
                            return true;
                        }
                        break;
                    }
                }
                if (!handled) {
                    for (const auto& q : program_.queries) {
                        if (q.id == refId) {
                            if (queryReady(q) && !cyclicQueries_.count(q.id)) {
                                runSingleQuery(q, true);
                                reevaluate();
                                runQueries(false);  // queries that read it run again
                            }
                            break;
                        }
                    }
                }
            }
        } else if (a.name == "ToAssistant") {
            HostEvent ev;
            ev.type = "continue_conversation";
            ev.humanFriendlyMessage = (!a.args.empty()) ? a.args[0].toDisplayString() : "";
            ev.params = Value::makeObject();
            if (a.args.size() >= 2) {
                ev.params.setField("context", a.args[1]);
            }
            ev.formName = formName;
            ev.formState = buildFormStateSnapshot(formName);
            emitEvent(ev);
        } else if (a.name == "OpenUrl") {
            HostEvent ev;
            ev.type = "open_url";
            ev.humanFriendlyMessage = "";
            ev.params = Value::makeObject();
            if (!a.args.empty()) {
                ev.params.setField("url", a.args[0]);
            }
            ev.formName = formName;
            ev.formState = buildFormStateSnapshot(formName);
            emitEvent(ev);
        } else if (const ActionSchema* as = lib_.findAction(a.name)) {
            HostEvent ev;
            ev.type = a.name;
            ev.humanFriendlyMessage = "";
            ev.params = Value::makeObject();
            for (size_t p = 0; p < as->params.size() && p < a.args.size(); ++p) {
                ev.params.setField(as->params[p].name, a.args[p]);
            }
            ev.formName = formName;
            ev.formState = buildFormStateSnapshot(formName);
            emitEvent(ev);
        }
    }

    return true;
}

void Session::emitEvent(const HostEvent& ev) {
    emittedEvents_.push_back(ev);
    if (emittedEvents_.size() > MAX_EMITTED_EVENTS) emittedEvents_.erase(emittedEvents_.begin());
    if (eventCallback_) eventCallback_(ev);
}

} // namespace openui

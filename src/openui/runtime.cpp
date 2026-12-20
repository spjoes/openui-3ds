#include "openui/runtime.hpp"

#include <algorithm>
#include <cctype>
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
}

void Session::setProgram(const std::string& fullSource) {
    rawSource_ = fullSource;
    streaming_ = false;
    program_ = parseProgram(fullSource, lib_, false);
    reevaluate();
    runQueries(false);
}

void Session::pushChunk(const std::string& chunk) {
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
        double sec = evaluateStandaloneExpr(q.refreshExpr, ctx).toNumber();
        if (sec <= 0.0) continue;
        uint64_t intervalMs = static_cast<uint64_t>(sec * 1000.0);
        uint64_t last = lastQueryRunMs_.count(q.id) ? lastQueryRunMs_[q.id] : 0;
        if (last == 0 || (nowMs - last) >= intervalMs) {
            lastQueryRunMs_[q.id] = nowMs;
            if (runSingleQuery(q, true)) anyUpdated = true;
        }
    }
    if (anyUpdated) {
        reevaluate();
        runQueries(false);  // queries that read a refreshed result run again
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
    tools_[name] = std::move(handler);
}

bool Session::queryReady(const QueryDef& q) const {
    auto it = queryDeps_.find(q.id);
    if (it == queryDeps_.end()) return true;
    for (const auto& dep : it->second) {
        if (!queryResults_.count(dep)) return false;
    }
    return true;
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
    for (size_t pass = 0; pass <= program_.queries.size(); ++pass) {
        bool changed = false;
        for (const auto& q : program_.queries) {
            if (cyclicQueries_.count(q.id) || !queryReady(q)) continue;
            bool force = forceAll && forced.insert(q.id).second;
            if (runSingleQuery(q, force)) changed = true;
        }
        if (!changed) break;
        anyChanged = true;
    }
    if (anyChanged) {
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

    auto it = tools_.find(toolName);
    if (it == tools_.end()) {
        OpenUIError err;
        err.source = "query";
        err.code = "tool-not-found";
        err.statementId = q.id;
        err.toolName = toolName;
        err.message = "Unknown tool: " + toolName;
        evalResult_.errors.push_back(std::move(err));
        return false;
    }

    ToolCallResult res = it->second(argsVal);
    if (res.ok) {
        queryResults_[q.id] = std::move(res.data);
        return true;
    } else {
        OpenUIError err;
        err.source = "query";
        err.code = "tool-error";
        err.statementId = q.id;
        err.toolName = toolName;
        err.message = res.error;
        evalResult_.errors.push_back(std::move(err));
        return false;
    }
}

bool Session::runSingleMutation(const MutationDef& m) {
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
        mutationResults_[m.id] = Value::makeObject({
            {"status", Value::makeString("error")},
            {"data", Value::makeNull()},
            {"error", Value::makeString("Unknown tool: " + toolName)}
        });
        reevaluate();
        return false;
    }

    ToolCallResult res = it->second(argsVal);
    if (res.ok) {
        mutationResults_[m.id] = Value::makeObject({
            {"status", Value::makeString("success")},
            {"data", std::move(res.data)},
            {"error", Value::makeNull()}
        });
        reevaluate();
        return true;
    } else {
        mutationResults_[m.id] = Value::makeObject({
            {"status", Value::makeString("error")},
            {"data", Value::makeNull()},
            {"error", Value::makeString(res.error)}
        });
        reevaluate();
        return false;
    }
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

    for (const auto& a : actions.actions) {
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
                        if (!runSingleMutation(m)) {
                            return false; // Spec 6.3: failed mutation stops remaining actions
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
            for (size_t i = 0; i < as->params.size() && i < a.args.size(); ++i) {
                ev.params.setField(as->params[i].name, a.args[i]);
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

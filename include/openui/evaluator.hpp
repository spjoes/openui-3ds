#pragma once

#include "openui/ast.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"

#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace openui {

struct EvalResult {
    Value root; // ComponentInstance or Null
    std::vector<OpenUIError> errors;
    std::set<std::string> unresolved;
    std::set<std::string> orphans;
    std::unordered_map<std::string, Value> stateDefaults;
    bool incomplete = false;
};

struct EvalContext {
    const Program* program = nullptr;
    const LibrarySpec* library = nullptr;
    const std::unordered_map<std::string, Value>* stateStore = nullptr;
    const std::unordered_map<std::string, Value>* queryResults = nullptr;
    const std::unordered_map<std::string, Value>* mutationResults = nullptr;
    bool isStreaming = false;
};

// Evaluates a parsed Program into a Value tree plus errors.
EvalResult evaluateProgram(const EvalContext& ctx);

// The same, but calls afterDefaults once the state defaults are known and before the tree is
// built, so the caller can put them in ctx.stateStore. The defaults never read ctx.stateStore.
EvalResult evaluateProgram(const EvalContext& ctx, const std::function<void(const EvalResult&)>& afterDefaults);

// Evaluates one expression outside the tree (action, Query and Mutation arguments).
Value evaluateStandaloneExpr(const ExprPtr& expr, const EvalContext& ctx,
                             const std::unordered_map<std::string, Value>* locals = nullptr);

// For each query, the queries its tool name or args read, directly or through plain statements.
std::unordered_map<std::string, std::set<std::string>> queryDependencies(const Program& prog);

// Detect query cycles (spec/language.md section 6.1). Returns IDs of queries in or blocked by cycles.
std::set<std::string> detectQueryCycles(const Program& prog, std::vector<OpenUIError>& outErrors);

} // namespace openui

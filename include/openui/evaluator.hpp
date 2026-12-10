#pragma once

#include "openui/ast.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"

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

// Evaluate an entire parsed OpenUI Program into a materialized Value tree + diagnostics.
EvalResult evaluateProgram(const EvalContext& ctx);

// Evaluate a single expression (used by Runtime for action arguments, Query/Mutation args, etc.).
Value evaluateStandaloneExpr(const ExprPtr& expr, const EvalContext& ctx,
                             const std::unordered_map<std::string, Value>* locals = nullptr);

// Detect query cycles (spec/language.md section 6.1). Returns IDs of queries in or blocked by cycles.
std::set<std::string> detectQueryCycles(const Program& prog, std::vector<OpenUIError>& outErrors);

} // namespace openui

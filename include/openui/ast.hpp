#pragma once

#include "openui/value.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openui {

// Deepest expression tree the parser accepts, and the deepest the evaluator will recurse.
// Real programs stay far below it. It bounds stack use on the 3DS (spec section 10).
constexpr int kMaxExprDepth = 128;

enum class ExprKind : uint8_t {
    Null,
    Bool,
    Number,
    String,
    Ref,           // identifier (plain ref)
    StateRef,      // $name
    Array,
    Object,
    Call,          // ComponentName(args...) or Action([...])
    FuncCall,      // @Name(args...)
    Unary,         // !expr or -expr
    Binary,        // left op right
    Ternary,       // cond ? thenExpr : elseExpr
    Member,        // obj.field
    Index,         // obj[idx]
    BindingAssign  // $name = expr (internal/inline binding)
};

struct Expr {
    ExprKind kind = ExprKind::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal; // string literal, ref name, state name, component/func name, operator, field name
    std::vector<std::shared_ptr<Expr>> args;
    std::vector<std::pair<std::string, std::shared_ptr<Expr>>> entries; // for Object
    std::shared_ptr<Expr> left;
    std::shared_ptr<Expr> right;
    std::shared_ptr<Expr> third; // else branch for Ternary
};

using ExprPtr = std::shared_ptr<Expr>;

enum class StatementKind : uint8_t {
    Value,
    State,
    Query,
    Mutation
};

struct Statement {
    std::string id;
    StatementKind kind = StatementKind::Value;
    ExprPtr expr;
    bool fromPending = false;
    bool tooDeep = false;  // nested deeper than kMaxExprDepth; expr was replaced with null
};

struct OpenUIError {
    std::string source;      // "parser", "runtime", "query", "mutation"
    std::string code;        // e.g. "unknown-component", "missing-required", "null-required", "type-mismatch", "excess-args", "inline-reserved", "unknown-function", "query-cycle", "no-root", "parse-failed", "runtime-error", "tool-not-found"
    std::string statementId;
    std::string component;
    std::string path;
    std::string message;
    std::string hint;
    std::string toolName;
    std::string severity;    // "" or "warning"
};

struct QueryDef {
    std::string id;
    ExprPtr toolExpr;
    ExprPtr argsExpr;
    ExprPtr defaultExpr;
    ExprPtr refreshExpr;
};

struct MutationDef {
    std::string id;
    ExprPtr toolExpr;
    ExprPtr argsExpr;
};

struct Program {
    std::vector<std::string> statementOrder;
    std::unordered_map<std::string, Statement> statements;
    std::vector<QueryDef> queries;
    std::vector<MutationDef> mutations;
    std::string entryId;
    bool hasRootStmt = false;
    bool usedFallbackEntry = false;
    bool incomplete = false;
    std::vector<OpenUIError> parseErrors;
};

} // namespace openui

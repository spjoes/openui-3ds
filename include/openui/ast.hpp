#pragma once

#include "openui/value.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openui {

// Limits that bound stack use on the 3DS (spec section 10). Real programs stay far below both.
// - kMaxExprDepth: how deep expressions may nest, counting each bracket, call, operand or
//   unary operator. A chain such as `a + b + c` counts once: the evaluator walks it in a loop.
//   The evaluator recurses no deeper than this, references included.
// - kMaxTreeDepth: the deepest the syntax tree may be when chains count in full, for the
//   functions that walk every node.
// Anything deeper is cut off at the limit and the rest of the statement is kept.
constexpr int kMaxExprDepth = 256;
constexpr int kMaxTreeDepth = 2048;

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

    Expr() = default;
    Expr(const Expr&) = default;
    Expr& operator=(const Expr&) = default;
    // Frees the subtree with a loop. The default destructor would recurse once per level.
    ~Expr() {
        std::vector<std::shared_ptr<Expr>> pending;
        auto take = [&pending](std::shared_ptr<Expr>& p) {
            if (p && p.use_count() == 1) pending.push_back(std::move(p));
        };
        auto takeChildren = [&take](Expr& e) {
            for (auto& a : e.args) take(a);
            for (auto& kv : e.entries) take(kv.second);
            take(e.left);
            take(e.right);
            take(e.third);
        };
        takeChildren(*this);
        while (!pending.empty()) {
            std::shared_ptr<Expr> e = std::move(pending.back());
            pending.pop_back();
            takeChildren(*e);
        }
    }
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
    // While streaming: a $name that ends exactly where the received text ends. It may be only
    // partly typed ($na on its way to $name), so it isn't declared automatically yet.
    std::string partialStateName;
    bool tooDeep = false;  // nested past kMaxExprDepth or kMaxTreeDepth; the deeper part was cut off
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

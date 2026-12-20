#include "openui/evaluator.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace openui {

namespace {

// Read a dot-separated field path from a Value (e.g. "customer.name")
Value readDotPath(const Value& target, const std::string& path) {
    if (path.empty()) return target;
    Value cur = target;
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t dot = path.find('.', pos);
        std::string part = (dot == std::string::npos) ? path.substr(pos) : path.substr(pos, dot - pos);
        if (cur.isObject()) {
            const Value* f = cur.getField(part);
            cur = f ? *f : Value::makeNull();
        } else if (cur.isArray() && cur.arrVal) {
            Array plucked;
            plucked.reserve(cur.arrVal->size());
            for (const auto& elem : *cur.arrVal) {
                if (elem.isObject()) {
                    const Value* f = elem.getField(part);
                    plucked.push_back(f ? *f : Value::makeNull());
                } else if (elem.isArray() && elem.arrVal) {
                    char* endPtr = nullptr;
                    long idx = std::strtol(part.c_str(), &endPtr, 10);
                    if (endPtr && *endPtr == '\0' && idx >= 0 && static_cast<size_t>(idx) < elem.arrVal->size()) {
                        plucked.push_back((*elem.arrVal)[static_cast<size_t>(idx)]);
                    } else {
                        plucked.push_back(Value::makeNull());
                    }
                } else {
                    plucked.push_back(Value::makeNull());
                }
            }
            cur = Value::makeArray(std::move(plucked));
        } else {
            return Value::makeNull();
        }
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    return cur;
}

// Apply unary math op recursively to numbers or nested arrays (spec 3.4)
template <typename Fn>
Value applyMathOp(const Value& v, Fn fn) {
    if (v.isArray() && v.arrVal) {
        Array out;
        out.reserve(v.arrVal->size());
        for (const auto& item : *v.arrVal) {
            out.push_back(applyMathOp(item, fn));
        }
        return Value::makeArray(std::move(out));
    }
    return Value::makeNumber(fn(v.toNumber()));
}

// JS Math.round (half rounds toward +infinity)
double jsRound(double x, int decimals) {
    if (std::isnan(x) || std::isinf(x)) return 0.0;
    if (decimals <= 0) {
        return std::floor(x + 0.5);
    }
    double factor = std::pow(10.0, decimals);
    return std::floor(x * factor + 0.5) / factor;
}

// Decode next UTF-8 codepoint and return (base ASCII lower char, codepoint) for localeCompare
static std::pair<unsigned int, unsigned int> nextSortKey(const std::string& s, size_t& i) {
    unsigned char b0 = static_cast<unsigned char>(s[i]);
    unsigned int cp = b0;
    if (b0 < 0x80) {
        i += 1;
    } else if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
        cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
        i += 2;
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
        cp = ((b0 & 0x0F) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[i + 2]) & 0x3F);
        i += 3;
    } else {
        i += 1;
    }
    unsigned int base = cp;
    if (cp >= 'A' && cp <= 'Z') base = cp + ('a' - 'A');
    else if ((cp >= 0xC0 && cp <= 0xC5) || (cp >= 0xE0 && cp <= 0xE5)) base = 'a';
    else if (cp == 0xC7 || cp == 0xE7) base = 'c';
    else if ((cp >= 0xC8 && cp <= 0xCB) || (cp >= 0xE8 && cp <= 0xEB)) base = 'e';
    else if ((cp >= 0xCC && cp <= 0xCF) || (cp >= 0xEC && cp <= 0xEF)) base = 'i';
    else if (cp == 0xD1 || cp == 0xF1) base = 'n';
    else if ((cp >= 0xD2 && cp <= 0xD6) || (cp >= 0xF2 && cp <= 0xF6)) base = 'o';
    else if ((cp >= 0xD9 && cp <= 0xDC) || (cp >= 0xF9 && cp <= 0xFC)) base = 'u';
    else if (cp == 0xDD || cp == 0xFD || cp == 0xFF) base = 'y';
    return {base, cp};
}

// Case-insensitive locale-like compare matching JS localeCompare ('a' < 'B', 'é' < 'Z')
int jsLocaleCompare(const std::string& a, const std::string& b) {
    size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size()) {
        auto ka = nextSortKey(a, ia);
        auto kb = nextSortKey(b, ib);
        if (ka.first != kb.first) return (ka.first < kb.first) ? -1 : 1;
    }
    if (ia < a.size() || ib < b.size()) return (ia >= a.size()) ? -1 : 1;

    // Secondary pass: exact codepoint / case tie-break (lowercase before uppercase)
    ia = 0; ib = 0;
    while (ia < a.size() && ib < b.size()) {
        auto ka = nextSortKey(a, ia);
        auto kb = nextSortKey(b, ib);
        if (ka.second != kb.second) {
            bool aLower = (ka.second >= 'a' && ka.second <= 'z');
            bool bLower = (kb.second >= 'a' && kb.second <= 'z');
            if (aLower != bLower) return aLower ? -1 : 1;
            return (ka.second < kb.second) ? -1 : 1;
        }
    }
    return 0;
}

class Evaluator {
public:
    Evaluator(const EvalContext& ctx, EvalResult* result,
              const std::unordered_map<std::string, Value>* initLocals = nullptr)
        : ctx_(ctx), result_(result) {
        if (initLocals) localsStack_.push_back(*initLocals);
    }

    std::unordered_map<std::string, Value> computeStateDefaults() {
        std::unordered_map<std::string, Value> defaults;
        if (!ctx_.program) return defaults;

        // Evaluate state declarations in declaration order (spec 5.1)
        evaluatingDefaults_ = true;
        defaultsSoFar_ = &defaults;
        for (const auto& id : ctx_.program->statementOrder) {
            auto it = ctx_.program->statements.find(id);
            if (it == ctx_.program->statements.end()) continue;
            if (it->second.kind == StatementKind::State) {
                currentStmtId_ = id;
                Value val = evalExpr(it->second.expr, false);
                if (val.isUnresolved()) val = Value::makeNull();
                defaults[id] = std::move(val);
            }
        }
        evaluatingDefaults_ = false;
        defaultsSoFar_ = nullptr;

        // An undeclared $name is declared automatically with the default null (spec 5.1),
        // wherever it appears. While streaming, a $name at the very end of the received text
        // is left out, since it may be only partly typed.
        for (const auto& id : ctx_.program->statementOrder) {
            auto it = ctx_.program->statements.find(id);
            if (it == ctx_.program->statements.end()) continue;
            const std::string& partial = it->second.partialStateName;
            if (ctx_.isStreaming && !partial.empty()) {
                std::unordered_map<std::string, Value> own;
                int uses = 0;
                countStateRef(it->second.expr, partial, uses);
                collectStateRefs(it->second.expr, own);
                if (uses == 1) own.erase(partial);
                for (auto& kv : own) defaults.try_emplace(kv.first, std::move(kv.second));
                continue;
            }
            collectStateRefs(it->second.expr, defaults);
        }
        return defaults;
    }

    static void countStateRef(const ExprPtr& e, const std::string& name, int& uses) {
        if (!e) return;
        if ((e->kind == ExprKind::StateRef || e->kind == ExprKind::BindingAssign) && e->strVal == name) ++uses;
        for (const auto& a : e->args) countStateRef(a, name, uses);
        for (const auto& kv : e->entries) countStateRef(kv.second, name, uses);
        countStateRef(e->left, name, uses);
        countStateRef(e->right, name, uses);
        countStateRef(e->third, name, uses);
    }

    static void collectStateRefs(const ExprPtr& e, std::unordered_map<std::string, Value>& out) {
        if (!e) return;
        if (e->kind == ExprKind::StateRef || e->kind == ExprKind::BindingAssign) out.try_emplace(e->strVal, Value::makeNull());
        for (const auto& a : e->args) collectStateRefs(a, out);
        for (const auto& kv : e->entries) collectStateRefs(kv.second, out);
        collectStateRefs(e->left, out);
        collectStateRefs(e->right, out);
        collectStateRefs(e->third, out);
    }

    Value evalEntry() {
        if (!ctx_.program || ctx_.program->entryId.empty()) return Value::makeNull();
        currentStmtId_ = ctx_.program->entryId;
        Value v = evalRef(ctx_.program->entryId, true);
        if (!v.isComponent()) {
            if (!ctx_.isStreaming && ctx_.program->hasRootStmt) {
                OpenUIError err;
                err.source = "runtime";
                err.code = "no-root";
                err.statementId = ctx_.program->entryId;
                err.message = "root statement did not evaluate to a component";
                addError(std::move(err));
            }
            return Value::makeNull();
        }
        return v;
    }

    // Bounds recursion, including chains of references such as `a = [b]`, `b = [c]`, ... that
    // no single statement shows. Past the limit the expression is a runtime-error and null
    // (spec section 8), so generated content can't overflow the stack (section 10).
    Value evalExpr(const ExprPtr& expr, bool valuePos) {
        if (evalDepth_ >= kMaxExprDepth) {
            if (!depthErrorReported_) {
                depthErrorReported_ = true;
                OpenUIError err;
                err.source = "runtime";
                err.code = "runtime-error";
                err.statementId = currentStmtId_;
                err.message = "Evaluation nests deeper than " + std::to_string(kMaxExprDepth) + " levels";
                addError(std::move(err));
            }
            return Value::makeNull();
        }
        ++evalDepth_;
        Value v = evalExprAtDepth(expr, valuePos);
        --evalDepth_;
        return v;
    }

    Value evalExprAtDepth(const ExprPtr& expr, bool valuePos) {
        if (!expr) return Value::makeNull();

        switch (expr->kind) {
            case ExprKind::Null:
                return Value::makeNull();
            case ExprKind::Bool:
                return Value::makeBool(expr->boolVal);
            case ExprKind::Number:
                return Value::makeNumber(expr->numVal);
            case ExprKind::String:
                return Value::makeString(expr->strVal);

            case ExprKind::StateRef:
                return readState(expr->strVal);

            case ExprKind::Ref:
                return evalRef(expr->strVal, valuePos);

            case ExprKind::BindingAssign: {
                return Value::makeBinding(expr->strVal);
            }

            case ExprKind::Array: {
                Array arr;
                arr.reserve(expr->args.size());
                for (const auto& elem : expr->args) {
                    bool isExplicitNull = (elem && elem->kind == ExprKind::Null);
                    Value ev = evalExpr(elem, true);
                    if (ev.isUnresolved()) {
                        // Spec 2.3 & 4.5: unresolved references in arrays are omitted
                        continue;
                    }
                    if (!isExplicitNull && elem && elem->kind == ExprKind::Call && ev.isNull()) {
                        // Spec 8.4: invalid components inside arrays are omitted
                        continue;
                    }
                    arr.push_back(std::move(ev));
                }
                return Value::makeArray(std::move(arr));
            }

            case ExprKind::Object: {
                Object obj;
                obj.reserve(expr->entries.size());
                for (const auto& kv : expr->entries) {
                    Value v = evalExpr(kv.second, false);
                    if (v.isUnresolved()) v = Value::makeNull();
                    // Overwrite duplicate keys while preserving order
                    bool found = false;
                    for (auto& existing : obj) {
                        if (existing.first == kv.first) {
                            existing.second = std::move(v);
                            found = true;
                            break;
                        }
                    }
                    if (!found) obj.emplace_back(kv.first, std::move(v));
                }
                return Value::makeObject(std::move(obj));
            }

            case ExprKind::Unary: {
                Value rhs = evalExpr(expr->right, false);
                if (expr->strVal == "!") {
                    return Value::makeBool(!rhs.toBoolean());
                }
                if (expr->strVal == "-") {
                    double n = rhs.toNumber();
                    return Value::makeNumber(n == 0.0 ? 0.0 : -n);
                }
                return Value::makeNull();
            }

            case ExprKind::Binary:
                return evalBinary(expr);

            case ExprKind::Ternary: {
                Value cond = evalExpr(expr->left, false);
                return cond.toBoolean() ? evalExpr(expr->right, valuePos)
                                        : evalExpr(expr->third, valuePos);
            }

            case ExprKind::Member: {
                Value obj = evalExpr(expr->left, false);
                if (obj.isNull()) return Value::makeNull();
                if (obj.isArray() && obj.arrVal) {
                    if (expr->strVal == "length") {
                        return Value::makeNumber(static_cast<double>(obj.arrVal->size()));
                    }
                    return readDotPath(obj, expr->strVal);
                }
                if (obj.isObject()) {
                    const Value* f = obj.getField(expr->strVal);
                    return f ? *f : Value::makeNull();
                }
                return Value::makeNull();
            }

            case ExprKind::Index: {
                Value obj = evalExpr(expr->left, false);
                Value idx = evalExpr(expr->right, false);
                if (obj.isNull() || idx.isNull()) return Value::makeNull();
                if (obj.isArray() && obj.arrVal) {
                    double i = std::trunc(idx.toNumber()); // checked before the cast: NaN fails both
                    if (!(i >= 0.0 && i < static_cast<double>(obj.arrVal->size()))) return Value::makeNull();
                    return (*obj.arrVal)[static_cast<size_t>(i)];
                }
                if (obj.isObject()) {
                    const Value* f = obj.getField(idx.toDisplayString());
                    return f ? *f : Value::makeNull();
                }
                return Value::makeNull();
            }

            case ExprKind::Call:
                return evalComponentOrReservedCall(expr, valuePos);

            case ExprKind::FuncCall:
                return evalFuncOrActionCall(expr);
        }
        return Value::makeNull();
    }

    void collectOrphans() {
        if (!ctx_.program || !result_) return;
        if (ctx_.program->entryId.empty()) return; // Spec 2.3: no orphans when no entry

        std::unordered_set<std::string> reachable;
        std::vector<std::string> stack;
        stack.push_back(ctx_.program->entryId);
        // Statements referenced by queries and mutations are also reachable (spec 2.3)
        for (const auto& id : ctx_.program->statementOrder) {
            auto it = ctx_.program->statements.find(id);
            if (it != ctx_.program->statements.end() &&
                (it->second.kind == StatementKind::Query || it->second.kind == StatementKind::Mutation)) {
                stack.push_back(id);
            }
        }

        // A reference to a missing statement is unresolved (spec 2.3), and the list is parse
        // metadata: it counts every reference in every statement the entry reaches, including
        // a ternary branch or a short-circuited operand that evaluation skipped.
        while (!stack.empty()) {
            std::string cur = std::move(stack.back());
            stack.pop_back();
            if (!reachable.insert(cur).second) continue;
            auto it = ctx_.program->statements.find(cur);
            if (it == ctx_.program->statements.end()) {
                result_->unresolved.insert(cur);
                continue;
            }
            std::vector<std::string> loopVars;
            collectFreeRefs(it->second.expr, stack, loopVars);
        }

        for (const auto& id : ctx_.program->statementOrder) {
            auto it = ctx_.program->statements.find(id);
            if (it == ctx_.program->statements.end()) continue;
            if (it->second.kind != StatementKind::Value) continue;
            if (reachable.find(id) == reachable.end()) {
                result_->orphans.insert(id);
            }
        }
    }

private:
    const EvalContext& ctx_;
    EvalResult* result_ = nullptr;
    std::vector<std::unordered_map<std::string, Value>> localsStack_;
    std::unordered_set<std::string> evalStack_;
    int evalDepth_ = 0;
    bool depthErrorReported_ = false;
    std::string currentStmtId_;
    bool evaluatingDefaults_ = false;
    const std::unordered_map<std::string, Value>* defaultsSoFar_ = nullptr;

    void addError(OpenUIError err) {
        if (result_) result_->errors.push_back(std::move(err));
    }

    // An error against the statement being evaluated
    void report(const char* source, const char* code, std::string message, std::string component = {},
                std::string path = {}, std::string hint = {}) {
        OpenUIError err;
        err.source = source;
        err.code = code;
        err.statementId = currentStmtId_;
        err.component = std::move(component);
        err.path = std::move(path);
        err.message = std::move(message);
        err.hint = std::move(hint);
        addError(std::move(err));
    }

    void collectRefsInExpr(const ExprPtr& e, std::vector<std::string>& out) const {
        if (!e) return;
        if (e->kind == ExprKind::Ref) {
            out.push_back(e->strVal);
            return;
        }
        for (const auto& a : e->args) collectRefsInExpr(a, out);
        for (const auto& kv : e->entries) collectRefsInExpr(kv.second, out);
        collectRefsInExpr(e->left, out);
        collectRefsInExpr(e->right, out);
        collectRefsInExpr(e->third, out);
    }

    bool isFunctionOrActionName(const std::string& name) const {
        return isBuiltinFunction(name) || isBuiltinAction(name) ||
               (ctx_.library && (ctx_.library->findFunction(name) || ctx_.library->findAction(name)));
    }

    // Like collectRefsInExpr, but leaves out @Each loop variables inside their templates, and
    // the arguments that never reach the tree: those of an unknown component, and excess ones.
    void collectFreeRefs(const ExprPtr& e, std::vector<std::string>& out, std::vector<std::string>& loopVars) const {
        if (!e) return;
        if (e->kind == ExprKind::Call && e->strVal != "Action" && e->strVal != "Query" && e->strVal != "Mutation") {
            const ComponentSchema* schema = ctx_.library ? ctx_.library->findComponent(e->strVal) : nullptr;
            if (!schema && isFunctionOrActionName(e->strVal)) out.push_back(e->strVal); // Count(x) is the reference Count
            if (!schema) return;
            for (size_t i = 0; i < e->args.size() && i < schema->props.size(); ++i) collectFreeRefs(e->args[i], out, loopVars);
            return;
        }
        if (e->kind == ExprKind::Ref) {
            if (std::find(loopVars.begin(), loopVars.end(), e->strVal) == loopVars.end()) out.push_back(e->strVal);
            return;
        }
        if (e->kind == ExprKind::FuncCall && e->strVal == "Each" && e->args.size() >= 3 && e->args[1] &&
            e->args[1]->kind == ExprKind::String) {
            collectFreeRefs(e->args[0], out, loopVars);
            loopVars.push_back(e->args[1]->strVal);
            for (size_t i = 2; i < e->args.size(); ++i) collectFreeRefs(e->args[i], out, loopVars);
            loopVars.pop_back();
            return;
        }
        for (const auto& a : e->args) collectFreeRefs(a, out, loopVars);
        for (const auto& kv : e->entries) collectFreeRefs(kv.second, out, loopVars);
        collectFreeRefs(e->left, out, loopVars);
        collectFreeRefs(e->right, out, loopVars);
        collectFreeRefs(e->third, out, loopVars);
    }

    Value readState(const std::string& stateName) {
        if (evaluatingDefaults_ && defaultsSoFar_) {
            auto it = defaultsSoFar_->find(stateName);
            return (it != defaultsSoFar_->end()) ? it->second : Value::makeNull();
        }
        if (ctx_.stateStore) {
            auto it = ctx_.stateStore->find(stateName);
            if (it != ctx_.stateStore->end()) return it->second;
        }
        if (result_) {
            auto it = result_->stateDefaults.find(stateName);
            if (it != result_->stateDefaults.end()) return it->second;
        }
        return Value::makeNull();
    }

    Value evalRef(const std::string& name, bool valuePos) {
        // @Each locals, innermost first
        for (int i = static_cast<int>(localsStack_.size()) - 1; i >= 0; --i) {
            auto it = localsStack_[static_cast<size_t>(i)].find(name);
            if (it != localsStack_[static_cast<size_t>(i)].end()) {
                return it->second;
            }
        }

        if (!ctx_.program) return Value::makeUnresolved();
        auto it = ctx_.program->statements.find(name);
        if (it == ctx_.program->statements.end()) {
            if (result_) result_->unresolved.insert(name);
            return Value::makeUnresolved();
        }

        // Cycle detection (spec 2.3)
        if (evalStack_.count(name)) {
            if (result_) result_->unresolved.insert(name);
            return Value::makeUnresolved();
        }

        const Statement& st = it->second;
        if (st.kind == StatementKind::Query) {
            if (evaluatingDefaults_) return Value::makeNull();
            if (ctx_.queryResults) {
                auto qit = ctx_.queryResults->find(name);
                if (qit != ctx_.queryResults->end()) return qit->second;
            }
            // No result yet: the Query's default (3rd argument)
            if (st.expr && st.expr->args.size() >= 3) {
                evalStack_.insert(name);
                Value defVal = evalExpr(st.expr->args[2], false);
                evalStack_.erase(name);
                return defVal.isUnresolved() ? Value::makeNull() : defVal;
            }
            return Value::makeNull();
        }

        if (st.kind == StatementKind::Mutation) {
            if (evaluatingDefaults_) return Value::makeNull();
            if (ctx_.mutationResults) {
                auto mit = ctx_.mutationResults->find(name);
                if (mit != ctx_.mutationResults->end()) return mit->second;
            }
            Value idle = Value::makeObject({
                {"status", Value::makeString("idle")},
                {"data", Value::makeNull()},
                {"error", Value::makeNull()}
            });
            return idle;
        }

        evalStack_.insert(name);
        std::string prevStmt = currentStmtId_;
        currentStmtId_ = name;
        Value v = evalExpr(st.expr, valuePos);
        currentStmtId_ = prevStmt;
        evalStack_.erase(name);
        return v;
    }

    // A chain such as `a + b - c` is left-nested: ((a + b) - c). It's evaluated left to right in
    // a loop, so a long chain doesn't recurse once per operator (see kMaxExprDepth).
    Value evalBinary(const ExprPtr& expr) {
        std::vector<const Expr*> chain;  // outermost first
        const Expr* e = expr.get();
        while (e->kind == ExprKind::Binary && e->left && e->left->kind == ExprKind::Binary) {
            chain.push_back(e);
            e = e->left.get();
        }
        chain.push_back(e);
        Value acc = evalExpr(chain.back()->left, false);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) acc = applyBinary((*it)->strVal, std::move(acc), (*it)->right);
        return acc;
    }

    Value applyBinary(const std::string& op, Value l, const ExprPtr& rightExpr) {
        // Short-circuit && and ||
        if (op == "&&") return l.toBoolean() ? evalExpr(rightExpr, false) : l;
        if (op == "||") return l.toBoolean() ? l : evalExpr(rightExpr, false);

        Value r = evalExpr(rightExpr, false);

        if (op == "==") return Value::makeBool(jsLooseEquals(l, r));
        if (op == "!=") return Value::makeBool(!jsLooseEquals(l, r));

        if (op == "+") {
            if (l.isString() || r.isString()) {
                return Value::makeString(l.toDisplayString() + r.toDisplayString());
            }
            return Value::makeNumber(l.toNumber() + r.toNumber());
        }

        double ln = l.toNumber();
        double rn = r.toNumber();
        if (op == "-") return Value::makeNumber(ln - rn);
        if (op == "*") return Value::makeNumber(ln * rn);
        if (op == "/") return Value::makeNumber(rn == 0.0 ? 0.0 : ln / rn);
        if (op == "%") return Value::makeNumber(rn == 0.0 ? 0.0 : std::fmod(ln, rn));
        if (op == ">") return Value::makeBool(ln > rn);
        if (op == "<") return Value::makeBool(ln < rn);
        if (op == ">=") return Value::makeBool(ln >= rn);
        if (op == "<=") return Value::makeBool(ln <= rn);
        return Value::makeNull();
    }

    bool matchesPropType(const Value& val, const PropSchema& ps, bool isStreaming) const {
        if (val.isNull()) return true; // null handled separately for required
        switch (ps.type) {
            case PropType::Any:
                return true;
            case PropType::String:
                if (!val.isString()) return false;
                if (!isStreaming && !ps.enumValues.empty()) {
                    for (const auto& ev : ps.enumValues) {
                        if (ev == val.strVal) return true;
                    }
                    return false;
                }
                return true;
            case PropType::Number:
                return val.isNumber();
            case PropType::Boolean:
                return val.isBool();
            case PropType::Array:
                return val.isArray();
            case PropType::Object:
                return val.isObject();
            case PropType::Component:
                return val.isComponent();
            case PropType::Action:
                // Spec 6.3: ActionExpression accepts Action or plain list of Actions
                return val.isAction() || val.isArray();
        }
        return true;
    }

    Value evalComponentOrReservedCall(const ExprPtr& expr, bool valuePos) {
        const std::string& name = expr->strVal;

        // Reserved Action([...]) form
        if (name == "Action") {
            ActionList list;
            if (!expr->args.empty()) {
                Value arg0 = evalExpr(expr->args[0], false);
                if (arg0.isArray() && arg0.arrVal) {
                    for (const auto& item : *arg0.arrVal) {
                        if (item.isAction() && item.actVal) {
                            for (const auto& a : item.actVal->actions) {
                                list.actions.push_back(a);
                            }
                        }
                    }
                } else if (arg0.isAction() && arg0.actVal) {
                    list.actions = arg0.actVal->actions;
                }
            }
            return Value::makeAction(std::move(list));
        }

        // Inline Query / Mutation (spec 2.1)
        if (name == "Query" || name == "Mutation") {
            if (valuePos) {
                report("parser", "inline-reserved", name + " must be a top-level statement, not inline", name);
                return Value::makeUnresolved();
            }
            return Value::makeNull();
        }

        const ComponentSchema* schema = ctx_.library ? ctx_.library->findComponent(name) : nullptr;
        if (!schema && isFunctionOrActionName(name)) {
            // Spec 1.5: built-ins, actions and custom functions need the @. Count(x) parses
            // as the reference Count, and the arguments are lost.
            return evalRef(name, valuePos);
        }
        if (!schema) {
            std::string avail;
            if (ctx_.library) {
                avail = "Available components: ";
                for (size_t i = 0; i < ctx_.library->componentOrder.size(); ++i) {
                    if (i > 0) avail += ", ";
                    avail += ctx_.library->componentOrder[i];
                }
            }
            report("parser", "unknown-component", "Unknown component " + name, name, "", std::move(avail));
            return Value::makeUnresolved();
        }

        ComponentInstance ci;
        ci.type = name;
        ci.statementId = currentStmtId_;

        if (expr->args.size() > schema->props.size()) {
            report("parser", "excess-args",
                   name + " takes at most " + std::to_string(schema->props.size()) + " arguments", name, "",
                   schema->buildHint());
        }

        for (size_t i = 0; i < schema->props.size(); ++i) {
            const PropSchema& ps = schema->props[i];
            if (i >= expr->args.size()) {
                if (ps.required) {
                    if (ps.hasDefault) {
                        ci.props.emplace_back(ps.name, ps.defaultValue);
                    } else if (!ctx_.isStreaming) {
                        // Every later prop is missing too. Report each required one without a
                        // default, each with its own path, then drop the component.
                        for (size_t j = i; j < schema->props.size(); ++j) {
                            const PropSchema& m = schema->props[j];
                            if (!m.required || m.hasDefault) continue;
                            report("parser", "missing-required", "missing required field \"/" + m.name + "\"", name,
                                   "/" + m.name, schema->buildHint());
                        }
                        return Value::makeUnresolved(); // drop component
                    } else {
                        return Value::makeUnresolved();
                    }
                } else if (ps.hasDefault) {
                    ci.props.emplace_back(ps.name, ps.defaultValue);
                }
                continue;
            }

            const ExprPtr& argExpr = expr->args[i];

            // Two-way binding for bindable props (spec 5.2)
            if (ps.bindable && argExpr && argExpr->kind == ExprKind::StateRef) {
                ci.props.emplace_back(ps.name, Value::makeBinding(argExpr->strVal));
                continue;
            }

            Value argVal = evalExpr(argExpr, true);

            if (argVal.isUnresolved()) {
                if (ps.required) {
                    if (ps.hasDefault) {
                        ci.props.emplace_back(ps.name, ps.defaultValue);
                    } else if (!ctx_.isStreaming) {
                        report("parser", "null-required", "required field \"/" + ps.name + "\" is unresolved/null",
                               name, "/" + ps.name, schema->buildHint());
                        return Value::makeUnresolved();
                    } else {
                        // Streaming: unresolved required prop suppresses error, drops component for now
                        return Value::makeUnresolved();
                    }
                }
                continue;
            }

            // A value read from state is only known at runtime. The parse-time checks
            // (null-required, type-mismatch; spec section 8) are for literals, so a null leaves
            // the prop out and any other value is passed through.
            const bool fromState = readsState(argExpr);
            // An operator, member access or function call is also only known when it runs. A
            // scalar result in a scalar prop passes through like a state value, so
            // Text(@Count(rows)) shows the count instead of dropping the Text (spec 8.1).
            const bool computedScalar = isComputedExpr(argExpr) &&
                                        (argVal.isString() || argVal.isNumber() || argVal.isBool()) &&
                                        (ps.type == PropType::String || ps.type == PropType::Number ||
                                         ps.type == PropType::Boolean || ps.type == PropType::Any);
            if ((fromState || computedScalar) && !argVal.isNull()) {
                ci.props.emplace_back(ps.name, std::move(argVal));
                continue;
            }

            if (argVal.isNull()) {
                if (fromState) continue;
                if (ps.required) {
                    if (ps.hasDefault) {
                        ci.props.emplace_back(ps.name, ps.defaultValue);
                    } else {
                        if (!ctx_.isStreaming) {
                            report("parser", "null-required", "required field \"/" + ps.name + "\" is null", name,
                                   "/" + ps.name, schema->buildHint());
                        }
                        return Value::makeUnresolved();
                    }
                }
                continue;
            }

            if (!matchesPropType(argVal, ps, ctx_.isStreaming)) {
                report("parser", "type-mismatch", "type mismatch for field \"/" + ps.name + "\"", name, "/" + ps.name,
                       schema->buildHint());

                if (ps.hasDefault) {
                    ci.props.emplace_back(ps.name, ps.defaultValue);
                } else if (ps.required) {
                    return Value::makeUnresolved(); // drop component
                }
                continue;
            }

            // Validate component-only array items (spec 8.4)
            if (ps.type == PropType::Array && ps.itemComponentOnly && argVal.isArray() && argVal.arrVal) {
                Array filtered;
                filtered.reserve(argVal.arrVal->size());
                for (const auto& item : *argVal.arrVal) {
                    if (item.isNull()) {
                        filtered.push_back(item); // explicit null kept
                    } else if (item.isComponent()) {
                        filtered.push_back(item);
                    } else {
                        report("parser", "type-mismatch", "array item in \"/" + ps.name + "\" must be a component",
                               name, "/" + ps.name, schema->buildHint());
                    }
                }
                argVal = Value::makeArray(std::move(filtered));
            }

            ci.props.emplace_back(ps.name, std::move(argVal));
        }

        return Value::makeComponent(std::move(ci));
    }

    // True when the expression's value depends on a $state variable.
    // An operator, member access or function call, directly or through a chain of references
    bool isComputedExpr(const ExprPtr& e, int hops = 0) const {
        if (!e) return false;
        switch (e->kind) {
            case ExprKind::Unary: case ExprKind::Binary: case ExprKind::Ternary:
            case ExprKind::Member: case ExprKind::Index: case ExprKind::FuncCall:
                return true;
            case ExprKind::StateRef:
                return hops > 0; // s = $n, read through the reference s
            case ExprKind::Ref: {
                if (!ctx_.program || hops >= 16) return false;
                auto it = ctx_.program->statements.find(e->strVal);
                return it != ctx_.program->statements.end() && isComputedExpr(it->second.expr, hops + 1);
            }
            default:
                return false;
        }
    }

    static bool readsState(const ExprPtr& e) {
        if (!e) return false;
        if (e->kind == ExprKind::StateRef) return true;
        if (e->kind == ExprKind::Call || e->kind == ExprKind::Array) return false;  // checked item by item
        for (const auto& a : e->args) if (readsState(a)) return true;
        for (const auto& kv : e->entries) if (readsState(kv.second)) return true;
        return readsState(e->left) || readsState(e->right) || readsState(e->third);
    }

    Value evalFuncOrActionCall(const ExprPtr& expr) {
        const std::string& name = expr->strVal;

        // @Action([...]) alias
        if (name == "Action") {
            return evalComponentOrReservedCall(expr, false);
        }

        // Built-in Actions (spec 6.3)
        if (isBuiltinAction(name)) {
            if (evaluatingDefaults_) return Value::makeNull();
            ActionCall ac;
            ac.name = name;
            if (name == "Set") {
                if (expr->args.size() >= 1 && expr->args[0]) {
                    std::string target = expr->args[0]->strVal;
                    ac.args.push_back(Value::makeString(target));
                }
                if (expr->args.size() >= 2) {
                    Value v = evalExpr(expr->args[1], false);
                    ac.args.push_back(v.isUnresolved() ? Value::makeNull() : std::move(v));
                    ac.setValueExpr = expr->args[1];
                    if (!localsStack_.empty()) {
                        auto locals = std::make_shared<std::unordered_map<std::string, Value>>();
                        for (const auto& scope : localsStack_) {
                            for (const auto& kv : scope) (*locals)[kv.first] = kv.second;  // inner wins
                        }
                        ac.setLocals = std::move(locals);
                    }
                }
            } else if (name == "Reset") {
                for (const auto& a : expr->args) {
                    if (a) {
                        ac.args.push_back(Value::makeString(a->strVal));
                    }
                }
            } else if (name == "Run") {
                // The target must name a query or mutation statement. Anything else, such as
                // @Run(newTi) cut off mid-name, can't run, so the step is left out.
                if (!expr->args.empty() && expr->args[0] && expr->args[0]->kind == ExprKind::Ref && ctx_.program) {
                    auto it = ctx_.program->statements.find(expr->args[0]->strVal);
                    if (it != ctx_.program->statements.end() &&
                        (it->second.kind == StatementKind::Query || it->second.kind == StatementKind::Mutation)) {
                        ac.args.push_back(Value::makeString(expr->args[0]->strVal));
                    }
                }
            } else if (name == "ToAssistant") {
                if (expr->args.size() >= 1) {
                    Value msg = evalExpr(expr->args[0], false);
                    ac.args.push_back(msg.isUnresolved() ? Value::makeNull() : std::move(msg));
                }
                if (expr->args.size() >= 2) {
                    Value ctxVal = evalExpr(expr->args[1], false);
                    if (!ctxVal.isNull()) ac.args.push_back(std::move(ctxVal));
                }
            } else if (name == "OpenUrl") {
                if (expr->args.size() >= 1) {
                    Value url = evalExpr(expr->args[0], false);
                    ac.args.push_back(url.isUnresolved() ? Value::makeNull() : std::move(url));
                }
            }
            // Spec 6.3: an action missing a required argument does nothing, so a Set without
            // its target and value, or a Reset, Run or OpenUrl with no target, leaves the list. @ToAssistant() sends an empty message.
            if ((name == "Reset" || name == "Run" || name == "OpenUrl") && ac.args.empty()) return Value::makeAction(ActionList{});
            if (name == "Set" && ac.args.size() < 2) return Value::makeAction(ActionList{});  // target and value
            if (name == "ToAssistant" && ac.args.empty()) ac.args.push_back(Value::makeString(""));
            return Value::makeAction(ActionList{{std::move(ac)}});
        }

        // Built-in Functions (spec 3.4 & 3.5)
        if (isBuiltinFunction(name)) {
            return evalBuiltinFunction(name, expr->args);
        }

        // Custom Actions from library
        if (ctx_.library) {
            if (const ActionSchema* as = ctx_.library->findAction(name)) {
                if (evaluatingDefaults_) return Value::makeNull();
                // Spec 6.3: an invalid argument, or a required one that is missing or null with no
                // default, makes the action do nothing. That is an Action with no steps, not null:
                // a null action would fall back to the component's default action.
                const Value doNothing = Value::makeAction(ActionList{});
                ActionCall ac;
                ac.name = name;
                for (size_t i = 0; i < as->params.size(); ++i) {
                    const PropSchema& ps = as->params[i];
                    if (i < expr->args.size()) {
                        Value v = evalExpr(expr->args[i], false);
                        if (v.isUnresolved()) v = Value::makeNull();
                        if (!v.isNull() && !matchesPropType(v, ps, ctx_.isStreaming)) {
                            report("parser", "type-mismatch", "Invalid argument for action @" + name, "",
                                   "/" + ps.name);
                            return doNothing;
                        }
                        if (v.isNull() && ps.required) {
                            if (!ps.hasDefault) return doNothing; // null when built: no error
                            v = ps.defaultValue;
                        }
                        ac.args.push_back(std::move(v));
                    } else if (ps.hasDefault) {
                        ac.args.push_back(ps.defaultValue);
                    } else if (ps.required) {
                        if (!ctx_.isStreaming)
                            report("parser", "missing-required", "missing required argument \"/" + ps.name +
                                   "\" for action @" + name, "", "/" + ps.name);
                        return doNothing;
                    }
                }
                return Value::makeAction(ActionList{{std::move(ac)}});
            }

            // Custom Functions from library (spec 3.6)
            if (const FunctionSchema* fs = ctx_.library->findFunction(name)) {
                if (evaluatingDefaults_) return Value::makeNull();
                if (expr->args.size() > fs->params.size()) {
                    report("parser", "excess-args", "Too many arguments for @" + name);
                }
                Object paramObj;
                for (size_t i = 0; i < fs->params.size(); ++i) {
                    const PropSchema& ps = fs->params[i];
                    if (i >= expr->args.size()) {
                        if (ps.hasDefault) {
                            paramObj.emplace_back(ps.name, ps.defaultValue);
                        } else if (ps.required) {
                            if (!ctx_.isStreaming) {
                                report("parser", "missing-required",
                                       "Missing required argument " + ps.name + " for @" + name);
                            }
                            return Value::makeNull();
                        }
                        continue;
                    }
                    Value av = evalExpr(expr->args[i], false);
                    if (av.isNull()) {
                        if (ps.hasDefault) {
                            paramObj.emplace_back(ps.name, ps.defaultValue);
                        } else if (ps.required) {
                            if (expr->args[i] && expr->args[i]->kind == ExprKind::Null && !ctx_.isStreaming) {
                                report("parser", "null-required",
                                       "Null required argument " + ps.name + " for @" + name);
                            }
                            return Value::makeNull();
                        }
                        continue;
                    }
                    if (!matchesPropType(av, ps, ctx_.isStreaming)) {
                        if (!ctx_.isStreaming) {
                            report("parser", "type-mismatch",
                                   "Type mismatch for argument " + ps.name + " of @" + name);
                        }
                        if (ps.hasDefault) {
                            paramObj.emplace_back(ps.name, ps.defaultValue);
                        } else if (ps.required) {
                            return Value::makeNull();
                        }
                        continue;
                    }
                    paramObj.emplace_back(ps.name, std::move(av));
                }
                if (fs->impl) {
                    std::string fnErr;
                    Value ret = fs->impl(paramObj, fnErr);
                    if (!fnErr.empty()) {
                        report("runtime", "runtime-error", fnErr);
                        return Value::makeNull();
                    }
                    return ret;
                }
                return Value::makeNull();
            }
        }

        // Unknown @Function (spec 3.6)
        report("parser", "unknown-function", "Unknown function @" + name);
        return Value::makeNull();
    }

    Value evalBuiltinFunction(const std::string& name, const std::vector<ExprPtr>& args) {
        // @Each(array, varName, template) — deferred template evaluation (spec 3.5)
        if (name == "Each") {
            if (args.size() < 3) return Value::makeArray();
            Value arrVal = evalExpr(args[0], false);
            if (!arrVal.isArray() || !arrVal.arrVal) return Value::makeArray();
            Value varNameVal = evalExpr(args[1], false);
            std::string varName = varNameVal.toDisplayString();

            Array out;
            out.reserve(arrVal.arrVal->size());
            for (const auto& elem : *arrVal.arrVal) {
                std::unordered_map<std::string, Value> scope;
                scope[varName] = elem;
                localsStack_.push_back(std::move(scope));
                Value rendered = evalExpr(args[2], true);
                localsStack_.pop_back();
                if (!rendered.isUnresolved()) {
                    out.push_back(std::move(rendered));
                }
            }
            return Value::makeArray(std::move(out));
        }

        // Evaluate arguments eagerly for all other built-ins
        std::vector<Value> ev;
        ev.reserve(args.size());
        for (const auto& a : args) {
            Value v = evalExpr(a, false);
            ev.push_back(v.isUnresolved() ? Value::makeNull() : std::move(v));
        }

        if (name == "Count") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal) return Value::makeNumber(0);
            return Value::makeNumber(static_cast<double>(ev[0].arrVal->size()));
        }
        if (name == "First") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal || ev[0].arrVal->empty()) return Value::makeNull();
            return ev[0].arrVal->front();
        }
        if (name == "Last") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal || ev[0].arrVal->empty()) return Value::makeNull();
            return ev[0].arrVal->back();
        }
        if (name == "Sum") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal) return Value::makeNumber(0);
            double s = 0.0;
            for (const auto& x : *ev[0].arrVal) s += x.toNumber();
            return Value::makeNumber(s);
        }
        if (name == "Avg") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal || ev[0].arrVal->empty()) return Value::makeNumber(0);
            double s = 0.0;
            for (const auto& x : *ev[0].arrVal) s += x.toNumber();
            return Value::makeNumber(s / static_cast<double>(ev[0].arrVal->size()));
        }
        if (name == "Min") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal || ev[0].arrVal->empty()) return Value::makeNumber(0);
            double m = (*ev[0].arrVal)[0].toNumber();
            for (size_t i = 1; i < ev[0].arrVal->size(); ++i) {
                m = std::min(m, (*ev[0].arrVal)[i].toNumber());
            }
            return Value::makeNumber(m);
        }
        if (name == "Max") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal || ev[0].arrVal->empty()) return Value::makeNumber(0);
            double m = (*ev[0].arrVal)[0].toNumber();
            for (size_t i = 1; i < ev[0].arrVal->size(); ++i) {
                m = std::max(m, (*ev[0].arrVal)[i].toNumber());
            }
            return Value::makeNumber(m);
        }
        if (name == "Round") {
            if (ev.empty()) return Value::makeNumber(0);
            // Clamped before the cast; jsRound treats decimals <= 0 alike, and 10^400 is already infinite
            double d = (ev.size() >= 2) ? ev[1].toNumber() : 0.0;
            int dec = std::isnan(d) ? 0 : static_cast<int>(std::clamp(d, 0.0, 400.0));
            return applyMathOp(ev[0], [dec](double x) { return jsRound(x, dec); });
        }
        if (name == "Abs") {
            if (ev.empty()) return Value::makeNumber(0);
            return applyMathOp(ev[0], [](double x) { return std::fabs(x); });
        }
        if (name == "Floor") {
            if (ev.empty()) return Value::makeNumber(0);
            return applyMathOp(ev[0], [](double x) { return std::floor(x); });
        }
        if (name == "Ceil") {
            if (ev.empty()) return Value::makeNumber(0);
            return applyMathOp(ev[0], [](double x) { return std::ceil(x); });
        }
        if (name == "Filter") {
            if (ev.empty() || !ev[0].isArray() || !ev[0].arrVal) return Value::makeArray();
            std::string field = (ev.size() >= 2) ? ev[1].toDisplayString() : "";
            std::string op = (ev.size() >= 3 && !ev[2].isNull()) ? ev[2].toDisplayString() : "==";
            Value target = (ev.size() >= 4) ? ev[3] : Value::makeNull();

            Array out;
            for (const auto& elem : *ev[0].arrVal) {
                Value fv = readDotPath(elem, field);
                bool keep = false;
                if (op == "==") keep = jsLooseEquals(fv, target);
                else if (op == "!=") keep = !jsLooseEquals(fv, target);
                else if (op == ">") keep = fv.toNumber() > target.toNumber();
                else if (op == "<") keep = fv.toNumber() < target.toNumber();
                else if (op == ">=") keep = fv.toNumber() >= target.toNumber();
                else if (op == "<=") keep = fv.toNumber() <= target.toNumber();
                else if (op == "contains") {
                    std::string hay = fv.toDisplayString();
                    std::string needle = target.toDisplayString();
                    keep = (hay.find(needle) != std::string::npos);
                }
                if (keep) out.push_back(elem);
            }
            return Value::makeArray(std::move(out));
        }
        if (name == "Sort") {
            if (ev.empty()) return Value::makeNull();
            if (!ev[0].isArray() || !ev[0].arrVal) return ev[0]; // Spec 3.4: non-array returned unchanged
            std::string field = (ev.size() >= 2) ? ev[1].toDisplayString() : "";
            bool desc = (ev.size() >= 3 && ev[2].isString() && ev[2].strVal == "desc");

            Array out = *ev[0].arrVal;
            std::stable_sort(out.begin(), out.end(), [&](const Value& a, const Value& b) {
                Value va = readDotPath(a, field);
                Value vb = readDotPath(b, field);

                bool aIsNum = va.isNumber();
                bool bIsNum = vb.isNumber();
                double na = 0.0, nb = 0.0;
                if (aIsNum) na = va.numVal;
                else if (va.isString() && !va.strVal.empty()) {
                    bool isNaN = false;
                    na = jsStringToNumber(va.strVal, &isNaN);
                    if (!isNaN) aIsNum = true;
                }
                if (bIsNum) nb = vb.numVal;
                else if (vb.isString() && !vb.strVal.empty()) {
                    bool isNaN = false;
                    nb = jsStringToNumber(vb.strVal, &isNaN);
                    if (!isNaN) bIsNum = true;
                }

                int cmp = 0;
                if (aIsNum && bIsNum) {
                    cmp = (na < nb) ? -1 : ((na > nb) ? 1 : 0);
                } else {
                    cmp = jsLocaleCompare(va.toDisplayString(), vb.toDisplayString());
                }
                return desc ? (cmp > 0) : (cmp < 0);
            });
            return Value::makeArray(std::move(out));
        }

        return Value::makeNull();
    }
};

void collectExprRefs(const ExprPtr& e, std::unordered_set<std::string>& out) {
    if (!e) return;
    if (e->kind == ExprKind::Ref) {
        out.insert(e->strVal);
        return;
    }
    for (const auto& a : e->args) collectExprRefs(a, out);
    for (const auto& kv : e->entries) collectExprRefs(kv.second, out);
    collectExprRefs(e->left, out);
    collectExprRefs(e->right, out);
    collectExprRefs(e->third, out);
}

} // namespace

std::unordered_map<std::string, std::set<std::string>> queryDependencies(const Program& prog) {
    std::unordered_set<std::string> queryIds;
    for (const auto& q : prog.queries) queryIds.insert(q.id);

    std::unordered_map<std::string, std::set<std::string>> deps;
    for (const auto& q : prog.queries) {
        std::unordered_set<std::string> visited;
        std::vector<std::string> work;
        std::unordered_set<std::string> initRefs;
        collectExprRefs(q.toolExpr, initRefs);
        collectExprRefs(q.argsExpr, initRefs);
        for (const auto& r : initRefs) work.push_back(r);

        while (!work.empty()) {
            std::string cur = std::move(work.back());
            work.pop_back();
            if (!visited.insert(cur).second) continue;
            if (queryIds.count(cur)) {
                deps[q.id].insert(cur);
                continue;
            }
            auto it = prog.statements.find(cur);
            if (it != prog.statements.end() && it->second.kind == StatementKind::Value) {
                std::unordered_set<std::string> sub;
                collectExprRefs(it->second.expr, sub);
                for (const auto& s : sub) work.push_back(s);
            }
        }
    }
    return deps;
}

std::set<std::string> detectQueryCycles(const Program& prog, std::vector<OpenUIError>& outErrors) {
    auto deps = queryDependencies(prog);
    std::set<std::string> inCycle;
    std::unordered_map<std::string, int> color; // 0=unvisited, 1=visiting, 2=done

    std::function<bool(const std::string&)> dfs = [&](const std::string& u) -> bool {
        color[u] = 1;
        bool cyc = false;
        for (const auto& v : deps[u]) {
            if (color[v] == 1 || inCycle.count(v)) {
                cyc = true;
            } else if (color[v] == 0) {
                if (dfs(v)) cyc = true;
            }
        }
        color[u] = 2;
        if (cyc) inCycle.insert(u);
        return cyc;
    };

    for (const auto& q : prog.queries) {
        if (color[q.id] == 0) dfs(q.id);
    }

    for (const auto& qid : inCycle) {
        OpenUIError err;
        err.source = "parser";
        err.code = "query-cycle";
        err.statementId = qid;
        err.message = "Query '" + qid + "' participates in or depends on a query cycle";
        outErrors.push_back(std::move(err));
    }

    return inCycle;
}

EvalResult evaluateProgram(const EvalContext& ctx) {
    return evaluateProgram(ctx, nullptr);
}

EvalResult evaluateProgram(const EvalContext& ctx, const std::function<void(const EvalResult&)>& afterDefaults) {
    EvalResult res;
    if (!ctx.program) return res;
    res.incomplete = ctx.program->incomplete;
    res.errors = ctx.program->parseErrors;

    if (!ctx.isStreaming) {
        detectQueryCycles(*ctx.program, res.errors);
    }

    Evaluator ev(ctx, &res);
    res.stateDefaults = ev.computeStateDefaults();
    if (afterDefaults) afterDefaults(res);
    res.root = ev.evalEntry();
    ev.collectOrphans();
    return res;
}

Value evaluateStandaloneExpr(const ExprPtr& expr, const EvalContext& ctx,
                             const std::unordered_map<std::string, Value>* locals) {
    Evaluator ev(ctx, nullptr, locals);
    Value v = ev.evalExpr(expr, false);
    return v.isUnresolved() ? Value::makeNull() : v;
}

} // namespace openui

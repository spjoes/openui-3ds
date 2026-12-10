#include "openui/parser.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <unordered_set>

namespace openui {

namespace {

class ExprParser {
public:
    explicit ExprParser(const std::vector<Token>& tokens) : tokens_(tokens), pos_(0) {}

    ExprPtr parseExpression() {
        return parseTernary();
    }

    bool atEnd() const {
        return pos_ >= tokens_.size() || tokens_[pos_].type == TokenType::Eof;
    }

private:
    const std::vector<Token>& tokens_;
    size_t pos_;

    const Token& peek(size_t offset = 0) const {
        static const Token eofTok{TokenType::Eof, "", 0.0, false, true, 0, 0};
        if (pos_ + offset >= tokens_.size()) return eofTok;
        return tokens_[pos_ + offset];
    }

    const Token& advance() {
        static const Token eofTok{TokenType::Eof, "", 0.0, false, true, 0, 0};
        if (pos_ >= tokens_.size()) return eofTok;
        return tokens_[pos_++];
    }

    bool match(TokenType t) {
        if (peek().type == t) {
            pos_++;
            return true;
        }
        return false;
    }

    ExprPtr makeNode(ExprKind k) {
        auto e = std::make_shared<Expr>();
        e->kind = k;
        return e;
    }

    ExprPtr parseTernary() {
        // Check for inline binding assignment: $var = expr
        if (peek().type == TokenType::StateVar && peek(1).type == TokenType::Equals) {
            std::string name = advance().strVal;
            advance(); // '='
            auto node = makeNode(ExprKind::BindingAssign);
            node->strVal = std::move(name);
            node->right = parseTernary();
            return node;
        }

        ExprPtr cond = parseOr();
        if (match(TokenType::Question)) {
            ExprPtr thenBranch = parseTernary();
            ExprPtr elseBranch;
            if (match(TokenType::Colon)) {
                elseBranch = parseTernary();
            } else {
                elseBranch = makeNode(ExprKind::Null);
            }
            auto node = makeNode(ExprKind::Ternary);
            node->left = std::move(cond);
            node->right = std::move(thenBranch);
            node->third = std::move(elseBranch);
            return node;
        }
        return cond;
    }

    ExprPtr parseOr() {
        ExprPtr left = parseAnd();
        while (match(TokenType::Or)) {
            auto node = makeNode(ExprKind::Binary);
            node->strVal = "||";
            node->left = std::move(left);
            node->right = parseAnd();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseAnd() {
        ExprPtr left = parseEquality();
        while (match(TokenType::And)) {
            auto node = makeNode(ExprKind::Binary);
            node->strVal = "&&";
            node->left = std::move(left);
            node->right = parseEquality();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseEquality() {
        ExprPtr left = parseComparison();
        while (peek().type == TokenType::EqEq || peek().type == TokenType::NotEq) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Binary);
            node->strVal = std::move(op);
            node->left = std::move(left);
            node->right = parseComparison();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseComparison() {
        ExprPtr left = parseAdditive();
        while (peek().type == TokenType::Gt || peek().type == TokenType::Lt ||
               peek().type == TokenType::GtEq || peek().type == TokenType::LtEq) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Binary);
            node->strVal = std::move(op);
            node->left = std::move(left);
            node->right = parseAdditive();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseAdditive() {
        ExprPtr left = parseMultiplicative();
        while (peek().type == TokenType::Plus || peek().type == TokenType::Minus) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Binary);
            node->strVal = std::move(op);
            node->left = std::move(left);
            node->right = parseMultiplicative();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseMultiplicative() {
        ExprPtr left = parseUnary();
        while (peek().type == TokenType::Star || peek().type == TokenType::Slash ||
               peek().type == TokenType::Percent) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Binary);
            node->strVal = std::move(op);
            node->left = std::move(left);
            node->right = parseUnary();
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseUnary() {
        if (peek().type == TokenType::Bang || peek().type == TokenType::Minus) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Unary);
            node->strVal = std::move(op);
            node->right = parseUnary();
            return node;
        }
        return parsePostfix();
    }

    std::string readFieldOrKeyName() {
        const Token& t = advance();
        switch (t.type) {
            case TokenType::Ident:
            case TokenType::Type:
            case TokenType::String:
            case TokenType::Number:
            case TokenType::Bool:
            case TokenType::Null:
                return t.strVal;
            case TokenType::StateVar:
                return (!t.strVal.empty() && t.strVal[0] == '$') ? t.strVal.substr(1) : t.strVal;
            default:
                return "?";
        }
    }

    ExprPtr parsePostfix() {
        ExprPtr expr = parsePrimary();
        while (!atEnd()) {
            if (match(TokenType::Dot)) {
                if (atEnd()) break;
                auto node = makeNode(ExprKind::Member);
                node->left = std::move(expr);
                node->strVal = readFieldOrKeyName();
                expr = std::move(node);
            } else if (match(TokenType::LBrack)) {
                auto node = makeNode(ExprKind::Index);
                node->left = std::move(expr);
                if (peek().type != TokenType::RBrack && !atEnd()) {
                    node->right = parseExpression();
                } else {
                    node->right = makeNode(ExprKind::Null);
                }
                match(TokenType::RBrack);
                expr = std::move(node);
            } else {
                break;
            }
        }
        return expr;
    }

    std::vector<ExprPtr> parseArgList(TokenType closeTok) {
        std::vector<ExprPtr> args;
        while (!atEnd() && peek().type != closeTok) {
            if (match(TokenType::Comma)) continue; // skip stray/trailing comma
            size_t before = pos_;
            ExprPtr arg = parseExpression();
            if (arg) args.push_back(std::move(arg));
            if (pos_ == before) {
                // Prevent infinite loop on unexpected token
                advance();
            }
            match(TokenType::Comma);
        }
        match(closeTok);
        return args;
    }

    ExprPtr parsePrimary() {
        if (atEnd()) return makeNode(ExprKind::Null);
        const Token& t = peek();

        switch (t.type) {
            case TokenType::Null:
                advance();
                return makeNode(ExprKind::Null);

            case TokenType::Bool: {
                bool b = advance().boolVal;
                auto n = makeNode(ExprKind::Bool);
                n->boolVal = b;
                return n;
            }

            case TokenType::Number: {
                Token nt = advance();
                auto n = makeNode(ExprKind::Number);
                n->numVal = nt.numVal;
                n->strVal = nt.strVal;
                return n;
            }

            case TokenType::String: {
                std::string s = advance().strVal;
                auto n = makeNode(ExprKind::String);
                n->strVal = std::move(s);
                return n;
            }

            case TokenType::StateVar: {
                std::string s = advance().strVal;
                auto n = makeNode(ExprKind::StateRef);
                n->strVal = std::move(s);
                return n;
            }

            case TokenType::FuncName: {
                std::string fname = advance().strVal;
                auto n = makeNode(ExprKind::FuncCall);
                n->strVal = std::move(fname);
                if (match(TokenType::LParen)) {
                    n->args = parseArgList(TokenType::RParen);
                }
                return n;
            }

            case TokenType::Type: {
                std::string name = advance().strVal;
                if (match(TokenType::LParen)) {
                    auto n = makeNode(ExprKind::Call);
                    n->strVal = std::move(name);
                    n->args = parseArgList(TokenType::RParen);
                    return n;
                }
                // Bare uppercase identifier in operand position is a reference (spec 1.5)
                auto n = makeNode(ExprKind::Ref);
                n->strVal = std::move(name);
                return n;
            }

            case TokenType::Ident: {
                std::string name = advance().strVal;
                auto n = makeNode(ExprKind::Ref);
                n->strVal = std::move(name);
                return n;
            }

            case TokenType::LParen: {
                advance();
                ExprPtr inner = parseExpression();
                match(TokenType::RParen);
                return inner;
            }

            case TokenType::LBrack: {
                advance();
                auto n = makeNode(ExprKind::Array);
                n->args = parseArgList(TokenType::RBrack);
                return n;
            }

            case TokenType::LBrace: {
                advance();
                auto n = makeNode(ExprKind::Object);
                while (!atEnd() && peek().type != TokenType::RBrace) {
                    if (match(TokenType::Comma)) continue;
                    size_t before = pos_;
                    std::string key = readFieldOrKeyName();
                    if (match(TokenType::Colon)) {
                        ExprPtr val = parseExpression();
                        n->entries.emplace_back(std::move(key), std::move(val));
                    } else {
                        n->entries.emplace_back(std::move(key), makeNode(ExprKind::Null));
                    }
                    if (pos_ == before) advance();
                    match(TokenType::Comma);
                }
                match(TokenType::RBrace);
                return n;
            }

            default:
                advance();
                return makeNode(ExprKind::Null);
        }
    }
};

Statement buildStatement(const RawStatement& raw, bool fromPending) {
    Statement stmt;
    stmt.id = raw.id;
    stmt.fromPending = fromPending;

    ExprParser ep(raw.tokens);
    stmt.expr = ep.parseExpression();

    // Classify statement kind per spec/language.md section 2.1:
    // 1. Query(...) as whole RHS
    // 2. Mutation(...) as whole RHS
    // 3. $name on LHS -> State
    // 4. Else -> Value
    if (stmt.expr && stmt.expr->kind == ExprKind::Call && stmt.expr->strVal == "Query") {
        stmt.kind = StatementKind::Query;
    } else if (stmt.expr && stmt.expr->kind == ExprKind::Call && stmt.expr->strVal == "Mutation") {
        stmt.kind = StatementKind::Mutation;
    } else if (raw.idTokenType == TokenType::StateVar) {
        stmt.kind = StatementKind::State;
    } else {
        stmt.kind = StatementKind::Value;
    }
    return stmt;
}

Program assembleProgram(const std::vector<std::string>& order,
                        const std::unordered_map<std::string, Statement>& stmts,
                        const LibrarySpec& lib,
                        bool incomplete,
                        bool isStreaming,
                        bool hadNonEmptyText) {
    Program prog;
    prog.statementOrder = order;
    prog.statements = stmts;
    prog.incomplete = incomplete;

    // Extract queries & mutations
    for (const auto& id : order) {
        auto it = stmts.find(id);
        if (it == stmts.end()) continue;
        const Statement& st = it->second;
        if (st.kind == StatementKind::Query && st.expr) {
            QueryDef q;
            q.id = st.id;
            if (st.expr->args.size() > 0) q.toolExpr = st.expr->args[0];
            if (st.expr->args.size() > 1) q.argsExpr = st.expr->args[1];
            if (st.expr->args.size() > 2) q.defaultExpr = st.expr->args[2];
            if (st.expr->args.size() > 3) q.refreshExpr = st.expr->args[3];
            prog.queries.push_back(std::move(q));
        } else if (st.kind == StatementKind::Mutation && st.expr) {
            MutationDef m;
            m.id = st.id;
            if (st.expr->args.size() > 0) m.toolExpr = st.expr->args[0];
            if (st.expr->args.size() > 1) m.argsExpr = st.expr->args[1];
            prog.mutations.push_back(std::move(m));
        }
    }

    // Resolve entry statement (spec/language.md section 2.2)
    if (stmts.find("root") != stmts.end()) {
        prog.entryId = "root";
        prog.hasRootStmt = true;
    } else if (!lib.rootComponent.empty()) {
        // First value statement whose value is a call to lib.rootComponent
        for (const auto& id : order) {
            auto it = stmts.find(id);
            if (it == stmts.end()) continue;
            const Statement& st = it->second;
            if (st.kind == StatementKind::Value && st.expr &&
                st.expr->kind == ExprKind::Call && st.expr->strVal == lib.rootComponent) {
                prog.entryId = id;
                prog.usedFallbackEntry = true;
                break;
            }
        }
    }

    if (!isStreaming) {
        if (order.empty() && hadNonEmptyText) {
            OpenUIError err;
            err.source = "parser";
            err.code = "parse-failed";
            err.message = "Response contains text but no valid OpenUI statements";
            prog.parseErrors.push_back(std::move(err));
        } else if (prog.usedFallbackEntry) {
            OpenUIError err;
            err.source = "parser";
            err.code = "no-root";
            err.statementId = prog.entryId;
            err.severity = "warning";
            err.message = "No 'root' statement found; falling back to '" + prog.entryId + "'";
            prog.parseErrors.push_back(std::move(err));
        } else if (prog.entryId.empty() && !order.empty()) {
            OpenUIError err;
            err.source = "parser";
            err.code = "no-root";
            err.message = "No root statement or fallback root component found";
            prog.parseErrors.push_back(std::move(err));
        }
    }

    return prog;
}

// Find byte offset of the last completed statement boundary in prepared source text.
// Respects strings, brackets, and multiline ternary lookahead (spec 1.4 & 4.1).
size_t findLastCompletedBoundary(const std::string& prepared) {
    auto tokens = tokenize(prepared);
    size_t pos = 0;
    size_t lastCompleteOffset = 0;

    while (pos < tokens.size()) {
        while (pos < tokens.size() && tokens[pos].type == TokenType::Newline) {
            lastCompleteOffset = tokens[pos].end;
            pos++;
        }
        if (pos >= tokens.size() || tokens[pos].type == TokenType::Eof) break;

        // Check if this line starts a statement
        const Token& tok = tokens[pos];
        if (tok.type != TokenType::Ident && tok.type != TokenType::Type && tok.type != TokenType::StateVar) {
            while (pos < tokens.size() && tokens[pos].type != TokenType::Newline && tokens[pos].type != TokenType::Eof) pos++;
            if (pos < tokens.size() && tokens[pos].type == TokenType::Newline) {
                lastCompleteOffset = tokens[pos].end;
                pos++;
            }
            continue;
        }
        pos++;
        if (pos >= tokens.size() || tokens[pos].type != TokenType::Equals) {
            while (pos < tokens.size() && tokens[pos].type != TokenType::Newline && tokens[pos].type != TokenType::Eof) pos++;
            if (pos < tokens.size() && tokens[pos].type == TokenType::Newline) {
                lastCompleteOffset = tokens[pos].end;
                pos++;
            }
            continue;
        }
        pos++;

        int depth = 0;
        int ternaryDepth = 0;
        bool completed = false;
        while (pos < tokens.size() && tokens[pos].type != TokenType::Eof) {
            TokenType tt = tokens[pos].type;
            if (tt == TokenType::Newline && depth <= 0 && ternaryDepth <= 0) {
                // Look ahead for '?' on next non-empty line (spec 4.1: next line's first
                // non-whitespace char must have arrived and not be '?')
                size_t peek = pos + 1;
                while (peek < tokens.size() && tokens[peek].type == TokenType::Newline) peek++;
                if (peek >= tokens.size() || tokens[peek].type == TokenType::Eof) {
                    // Provisional boundary — wait for next chunk or finish()
                    completed = false;
                    break;
                }
                if (tokens[peek].type == TokenType::Question) {
                    pos++;
                    continue;
                }
                lastCompleteOffset = tokens[pos].end;
                pos++;
                completed = true;
                break;
            }
            if (tt == TokenType::LParen || tt == TokenType::LBrack || tt == TokenType::LBrace) depth++;
            else if ((tt == TokenType::RParen || tt == TokenType::RBrack || tt == TokenType::RBrace) && depth > 0) depth--;
            else if (tt == TokenType::Question && depth == 0) ternaryDepth++;
            else if (tt == TokenType::Colon && depth == 0 && ternaryDepth > 0) ternaryDepth--;
            pos++;
        }
        if (!completed) break;
    }

    return lastCompleteOffset;
}

void collectReferencedIds(const ExprPtr& expr, std::unordered_set<std::string>& refs) {
    if (!expr) return;
    switch (expr->kind) {
        case ExprKind::Ref:
            refs.insert(expr->strVal);
            break;
        case ExprKind::Array:
        case ExprKind::Call:
        case ExprKind::FuncCall:
            for (const auto& a : expr->args) collectReferencedIds(a, refs);
            break;
        case ExprKind::Object:
            for (const auto& kv : expr->entries) collectReferencedIds(kv.second, refs);
            break;
        case ExprKind::Unary:
        case ExprKind::BindingAssign:
            collectReferencedIds(expr->right, refs);
            break;
        case ExprKind::Binary:
        case ExprKind::Index:
            collectReferencedIds(expr->left, refs);
            collectReferencedIds(expr->right, refs);
            break;
        case ExprKind::Member:
            collectReferencedIds(expr->left, refs);
            break;
        case ExprKind::Ternary:
            collectReferencedIds(expr->left, refs);
            collectReferencedIds(expr->right, refs);
            collectReferencedIds(expr->third, refs);
            break;
        default:
            break;
    }
}

} // namespace

Program parseProgram(const std::string& rawSource, const LibrarySpec& lib, bool isStreaming) {
    std::string prepared = prepareSourceText(rawSource);
    bool hadText = !prepared.empty();
    AutoCloseResult closed = autoClose(prepared);
    auto tokens = tokenize(closed.text);
    auto rawStmts = splitStatements(tokens);

    std::vector<std::string> order;
    std::unordered_map<std::string, Statement> stmts;
    for (const auto& rs : rawStmts) {
        if (stmts.find(rs.id) == stmts.end()) {
            order.push_back(rs.id);
        }
        stmts[rs.id] = buildStatement(rs, false);
    }

    return assembleProgram(order, stmts, lib, closed.wasIncomplete, isStreaming, hadText);
}

StreamingParser::StreamingParser(const LibrarySpec& lib) : lib_(lib) {}

void StreamingParser::reset() {
    rawBuffer_.clear();
    completedPrefix_.clear();
    completedOrder_.clear();
    completedStmts_.clear();
    finished_ = false;
}

Program StreamingParser::buildProgram(const std::vector<std::string>& order,
                                      const std::unordered_map<std::string, Statement>& stmts,
                                      bool incomplete,
                                      bool isStreaming,
                                      bool hadNonEmptyText) const {
    return assembleProgram(order, stmts, lib_, incomplete, isStreaming, hadNonEmptyText);
}

Program StreamingParser::push(const std::string& chunk) {
    if (finished_) {
        reset();
    }
    rawBuffer_ += chunk;
    std::string prepared = prepareSourceText(rawBuffer_);
    bool hadText = !prepared.empty();

    // Rule 4: Reconciliation — if prepared no longer starts with completedPrefix_, reset cache
    if (!completedPrefix_.empty() &&
        (prepared.size() < completedPrefix_.size() ||
         prepared.compare(0, completedPrefix_.size(), completedPrefix_) != 0)) {
        completedPrefix_.clear();
        completedOrder_.clear();
        completedStmts_.clear();
    }

    // Parse newly completed statements from the uncached suffix
    std::string suffix = prepared.substr(completedPrefix_.size());
    size_t newBoundary = findLastCompletedBoundary(suffix);
    if (newBoundary > 0) {
        std::string newlyCompleted = suffix.substr(0, newBoundary);
        auto compTokens = tokenize(newlyCompleted);
        auto compRaws = splitStatements(compTokens);
        for (const auto& rs : compRaws) {
            if (completedStmts_.find(rs.id) == completedStmts_.end()) {
                completedOrder_.push_back(rs.id);
            }
            completedStmts_[rs.id] = buildStatement(rs, false);
        }
        completedPrefix_ += newlyCompleted;
        suffix = prepared.substr(completedPrefix_.size());
    }

    // Parse pending tail with autoClose
    std::vector<std::string> mergedOrder = completedOrder_;
    std::unordered_map<std::string, Statement> mergedStmts = completedStmts_;
    bool incomplete = false;

    if (!suffix.empty()) {
        AutoCloseResult closed = autoClose(suffix);
        incomplete = closed.wasIncomplete;
        auto pendTokens = tokenize(closed.text);
        auto pendRaws = splitStatements(pendTokens);
        for (const auto& rs : pendRaws) {
            // Rule 3: A pending statement that needed implicit closing never overwrites a completed one
            bool existsCompleted = (completedStmts_.find(rs.id) != completedStmts_.end());
            if (closed.wasIncomplete && existsCompleted) {
                continue;
            }
            if (mergedStmts.find(rs.id) == mergedStmts.end()) {
                mergedOrder.push_back(rs.id);
            }
            mergedStmts[rs.id] = buildStatement(rs, closed.wasIncomplete);
        }
    }

    return buildProgram(mergedOrder, mergedStmts, incomplete, true, hadText);
}

Program StreamingParser::finish() {
    finished_ = true;
    // Spec 4: "At stream end, the result MUST equal a batch parse of the full text"
    return parseProgram(rawBuffer_, lib_, false);
}

// ---------------------------------------------------------------------------
// Incremental editing merge (spec/language.md section 7)
// ---------------------------------------------------------------------------
std::string mergeStatements(const std::string& currentSource, const std::string& patchSource) {
    struct SliceStmt {
        std::string id;
        std::string rawText;
        Statement parsed;
    };

    auto extractSlices = [](const std::string& src) {
        std::vector<SliceStmt> out;
        std::string prep = prepareSourceText(src);
        AutoCloseResult closed = autoClose(prep);
        auto toks = tokenize(closed.text);
        auto raws = splitStatements(toks);
        for (const auto& rs : raws) {
            size_t s = std::min(rs.start, closed.text.size());
            size_t e = std::min(rs.end, closed.text.size());
            std::string slice = (e > s) ? closed.text.substr(s, e - s) : "";
            while (!slice.empty() && (slice.back() == '\n' || slice.back() == '\r' || slice.back() == ' ')) {
                slice.pop_back();
            }
            out.push_back({rs.id, std::move(slice), buildStatement(rs, false)});
        }
        return out;
    };

    auto baseStmts = extractSlices(currentSource);
    auto patchStmts = extractSlices(patchSource);

    std::vector<std::string> order;
    std::unordered_map<std::string, SliceStmt> merged;

    for (auto& s : baseStmts) {
        if (merged.find(s.id) == merged.end()) order.push_back(s.id);
        merged[s.id] = std::move(s);
    }

    for (auto& p : patchStmts) {
        // Check for deletion: `name = null`
        if (p.parsed.expr && p.parsed.expr->kind == ExprKind::Null) {
            merged.erase(p.id);
            order.erase(std::remove(order.begin(), order.end(), p.id), order.end());
            continue;
        }
        if (merged.find(p.id) == merged.end()) order.push_back(p.id);
        merged[p.id] = std::move(p);
    }

    // Reachability pruning when `root` exists (keep state declarations and Query/Mutation reachable)
    if (merged.find("root") != merged.end()) {
        std::unordered_set<std::string> reachable;
        std::vector<std::string> queue;
        queue.push_back("root");
        for (const auto& id : order) {
            const auto& st = merged[id].parsed;
            if (st.kind == StatementKind::State || st.kind == StatementKind::Query || st.kind == StatementKind::Mutation) {
                queue.push_back(id);
            }
        }
        while (!queue.empty()) {
            std::string cur = std::move(queue.back());
            queue.pop_back();
            if (!reachable.insert(cur).second) continue;
            auto it = merged.find(cur);
            if (it == merged.end()) continue;
            std::unordered_set<std::string> refs;
            collectReferencedIds(it->second.parsed.expr, refs);
            for (const auto& r : refs) {
                if (merged.find(r) != merged.end() && reachable.find(r) == reachable.end()) {
                    queue.push_back(r);
                }
            }
        }

        std::vector<std::string> prunedOrder;
        for (const auto& id : order) {
            if (reachable.count(id)) prunedOrder.push_back(id);
        }
        order = std::move(prunedOrder);
    }

    std::ostringstream os;
    for (size_t i = 0; i < order.size(); ++i) {
        if (i > 0) os << "\n";
        os << merged[order[i]].rawText;
    }
    return os.str();
}

// ---------------------------------------------------------------------------
// Tree Serialization (spec/language.md section 9.2)
// ---------------------------------------------------------------------------
namespace {

std::string serializeValue(const Value& v, const LibrarySpec& lib,
                           std::vector<std::string>& emittedStmts, int& counter, bool isRoot);

std::string serializeComponentCall(const ComponentInstance& ci, const LibrarySpec& lib,
                                   std::vector<std::string>& emittedStmts, int& counter) {
    const ComponentSchema* schema = lib.findComponent(ci.type);
    std::vector<std::string> argStrs;

    if (schema) {
        for (const auto& ps : schema->props) {
            const Value* pv = nullptr;
            for (const auto& kv : ci.props) {
                if (kv.first == ps.name) { pv = &kv.second; break; }
            }
            if (!pv || pv->isNull()) {
                argStrs.push_back("null");
            } else {
                argStrs.push_back(serializeValue(*pv, lib, emittedStmts, counter, false));
            }
        }
        // Trim trailing nulls for optional props
        while (!argStrs.empty() && argStrs.back() == "null") {
            size_t idx = argStrs.size() - 1;
            if (idx < schema->props.size() && schema->props[idx].required) break;
            argStrs.pop_back();
        }
    } else {
        for (const auto& kv : ci.props) {
            argStrs.push_back(serializeValue(kv.second, lib, emittedStmts, counter, false));
        }
    }

    std::string call = ci.type + "(";
    for (size_t i = 0; i < argStrs.size(); ++i) {
        if (i > 0) call += ", ";
        call += argStrs[i];
    }
    call += ")";
    return call;
}

std::string serializeValue(const Value& v, const LibrarySpec& lib,
                           std::vector<std::string>& emittedStmts, int& counter, bool isRoot) {
    switch (v.kind) {
        case ValueKind::Null:
        case ValueKind::Unresolved:
            return "null";
        case ValueKind::Bool:
            return v.boolVal ? "true" : "false";
        case ValueKind::Number:
            return jsNumberToString(v.numVal);
        case ValueKind::String:
            return escapeJsonString(v.strVal);
        case ValueKind::Binding:
            return v.bindVal ? v.bindVal->stateName : "null";
        case ValueKind::Array: {
            std::string out = "[";
            if (v.arrVal) {
                for (size_t i = 0; i < v.arrVal->size(); ++i) {
                    if (i > 0) out += ", ";
                    out += serializeValue((*v.arrVal)[i], lib, emittedStmts, counter, false);
                }
            }
            out += "]";
            return out;
        }
        case ValueKind::Object: {
            std::string out = "{";
            if (v.objVal) {
                for (size_t i = 0; i < v.objVal->size(); ++i) {
                    if (i > 0) out += ", ";
                    out += (*v.objVal)[i].first + ": " +
                           serializeValue((*v.objVal)[i].second, lib, emittedStmts, counter, false);
                }
            }
            out += "}";
            return out;
        }
        case ValueKind::Action: {
            if (!v.actVal || v.actVal->actions.empty()) return "Action([])";
            auto serOne = [&](const ActionCall& a) {
                std::string s = "@" + a.name + "(";
                for (size_t i = 0; i < a.args.size(); ++i) {
                    if (i > 0) s += ", ";
                    s += serializeValue(a.args[i], lib, emittedStmts, counter, false);
                }
                s += ")";
                return s;
            };
            if (v.actVal->actions.size() == 1) return serOne(v.actVal->actions[0]);
            std::string out = "Action([";
            for (size_t i = 0; i < v.actVal->actions.size(); ++i) {
                if (i > 0) out += ", ";
                out += serOne(v.actVal->actions[i]);
            }
            out += "])";
            return out;
        }
        case ValueKind::Component: {
            if (!v.compVal) return "null";
            std::string call = serializeComponentCall(*v.compVal, lib, emittedStmts, counter);
            if (isRoot) return call;
            std::string refName = "n" + std::to_string(++counter);
            emittedStmts.push_back(refName + " = " + call);
            return refName;
        }
    }
    return "null";
}

} // namespace

std::string serializeTree(const Value& rootComponent, const LibrarySpec& lib,
                          const std::vector<std::pair<std::string, Value>>& stateDefaults) {
    if (!rootComponent.isComponent()) return "";
    std::vector<std::string> childrenStmts;
    int counter = 0;
    std::string rootCall = serializeValue(rootComponent, lib, childrenStmts, counter, true);

    std::ostringstream os;
    os << "root = " << rootCall;
    for (const auto& s : childrenStmts) {
        os << "\n" << s;
    }
    for (const auto& kv : stateDefaults) {
        std::vector<std::string> dummy;
        os << "\n" << kv.first << " = " << serializeValue(kv.second, lib, dummy, counter, false);
    }
    return os.str();
}

} // namespace openui

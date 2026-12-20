#include "openui/parser.hpp"

#include <algorithm>
#include <cctype>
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

    // True when the input nested deeper than kMaxExprDepth and parsing stopped descending.
    bool tooDeep() const { return tooDeep_; }

private:
    const std::vector<Token>& tokens_;
    size_t pos_;
    int depth_ = 0;
    bool tooDeep_ = false;

    // Counts one level per nested expression (parseTernary) and per unary operator. Past the
    // limit the parser returns null without descending, so hostile input can't overflow the
    // stack (spec section 10).
    struct DepthGuard {
        ExprParser& p;
        bool ok;
        explicit DepthGuard(ExprParser& parser) : p(parser), ok(++parser.depth_ <= kMaxExprDepth) {
            if (!ok) p.tooDeep_ = true;
        }
        ~DepthGuard() { --p.depth_; }
    };

    const Token& peek(size_t offset = 0) const {
        static const Token eofTok{};
        if (pos_ + offset >= tokens_.size()) return eofTok;
        return tokens_[pos_ + offset];
    }

    const Token& advance() {
        static const Token eofTok{};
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
        DepthGuard guard(*this);
        if (!guard.ok) return makeNode(ExprKind::Null);
        // Inline binding: $var = expr
        if (peek().type == TokenType::StateVar && peek(1).type == TokenType::Equals) {
            std::string name = advance().strVal;
            advance(); // '='
            auto node = makeNode(ExprKind::BindingAssign);
            node->strVal = std::move(name);
            node->right = parseTernary();
            return node;
        }

        ExprPtr cond = parseBinary();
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

    // Binary operators, loosest-binding level first. All are left-associative, and each level's
    // operands are parsed at the next level down (the last level's by parseUnary).
    ExprPtr parseBinary(size_t level = 0) {
        static const std::vector<std::vector<TokenType>> levels = {
            {TokenType::Or},
            {TokenType::And},
            {TokenType::EqEq, TokenType::NotEq},
            {TokenType::Gt, TokenType::Lt, TokenType::GtEq, TokenType::LtEq},
            {TokenType::Plus, TokenType::Minus},
            {TokenType::Star, TokenType::Slash, TokenType::Percent},
        };
        if (level == levels.size()) return parseUnary();
        const auto& ops = levels[level];
        ExprPtr left = parseBinary(level + 1);
        while (std::find(ops.begin(), ops.end(), peek().type) != ops.end()) {
            std::string op = advance().strVal;
            auto node = makeNode(ExprKind::Binary);
            node->strVal = std::move(op);
            node->left = std::move(left);
            node->right = parseBinary(level + 1);
            left = std::move(node);
        }
        return left;
    }

    ExprPtr parseUnary() {
        if (peek().type == TokenType::Bang || peek().type == TokenType::Minus) {
            DepthGuard guard(*this);
            if (!guard.ok) return makeNode(ExprKind::Null);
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
                if (!match(TokenType::LParen)) {
                    // Without "(" it isn't a call (section 1.6), so @Name reads as the reference
                    // Name, as in lang-core. Mid-stream that is @Se on its way to @Set(...):
                    // unresolved, not an unknown function or an action with no arguments.
                    auto n = makeNode(ExprKind::Ref);
                    n->strVal = std::move(fname);
                    return n;
                }
                auto n = makeNode(ExprKind::FuncCall);
                n->strVal = std::move(fname);
                n->args = parseArgList(TokenType::RParen);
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

// Cuts the tree off past kMaxExprDepth (where an operator chain's left side counts as the
// same level, as the evaluator loops over it) or kMaxTreeDepth (every level counts). A node
// at either limit becomes null. Walks with an explicit stack. Returns true if it cut anything.
bool cutOffDeepParts(Expr& root) {
    struct Item {
        Expr* e;
        int depth;      // every level counts
        int evalDepth;  // a Binary's left operand that is itself a Binary doesn't count
    };
    bool cut = false;
    std::vector<Item> stack{{&root, 1, 1}};
    while (!stack.empty()) {
        Item it = stack.back();
        stack.pop_back();
        Expr& e = *it.e;
        if (it.depth >= kMaxTreeDepth || it.evalDepth >= kMaxExprDepth) {
            bool hasChildren = !e.args.empty() || !e.entries.empty() || e.left || e.right || e.third;
            if (hasChildren) {
                e = Expr{};  // the old children are freed by ~Expr without recursion
                cut = true;
            }
            continue;
        }
        auto push = [&](const ExprPtr& c, bool sameLevel) {
            if (c) stack.push_back({c.get(), it.depth + 1, it.evalDepth + (sameLevel ? 0 : 1)});
        };
        for (const auto& a : e.args) push(a, false);
        for (const auto& kv : e.entries) push(kv.second, false);
        push(e.left, e.kind == ExprKind::Binary && e.left && e.left->kind == ExprKind::Binary);
        push(e.right, false);
        push(e.third, false);
    }
    return cut;
}

Statement buildStatement(const RawStatement& raw, bool fromPending) {
    Statement stmt;
    stmt.id = raw.id;
    stmt.fromPending = fromPending;

    ExprParser ep(raw.tokens);
    stmt.expr = ep.parseExpression();
    // Spec section 8: the parser couldn't take all of this statement (parse-exception). The part
    // past the limit becomes null, and the rest of the statement and program still render.
    bool cut = stmt.expr && cutOffDeepParts(*stmt.expr);
    if (ep.tooDeep() || cut) stmt.tooDeep = true;

    // Statement kind (spec/language.md section 2.1): Query or Mutation when that call is the
    // whole right side, State when the left side is $name, otherwise Value.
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

    for (const auto& id : order) {
        auto it = stmts.find(id);
        if (it == stmts.end()) continue;
        const Statement& st = it->second;
        if (st.tooDeep) {
            OpenUIError err;
            err.source = "parser";
            err.code = "parse-exception";
            err.statementId = st.id;
            err.message = "Expression nests deeper than " + std::to_string(kMaxExprDepth) +
                          " levels; the deeper part was dropped";
            prog.parseErrors.push_back(std::move(err));
        }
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

// Whether the first token past any line breaks is "?"
bool startsWithQuestion(const std::vector<Token>& tokens) {
    for (const auto& t : tokens) {
        if (t.type != TokenType::Newline) return t.type == TokenType::Question;
    }
    return false;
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
    completedScan_ = CloseScan();
    completedSplitDiffers_ = false;
    completedOrder_.clear();
    completedStmts_.clear();
    prep_.reset();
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
    const std::string& prepared =
        reuseWork_ ? prep_.update(rawBuffer_, true) : (fullPrepared_ = prepareSourceText(rawBuffer_, true));
    bool hadText = !prepared.empty();

    // Spec section 4, rule 4: if prepared no longer starts with completedPrefix_, drop the cache
    if (!completedPrefix_.empty() &&
        (prepared.size() < completedPrefix_.size() ||
         prepared.compare(0, completedPrefix_.size(), completedPrefix_) != 0)) {
        completedPrefix_.clear();
        completedScan_ = CloseScan();
        completedSplitDiffers_ = false;
        completedOrder_.clear();
        completedStmts_.clear();
    }

    // Parse newly completed statements from the uncached suffix
    std::string suffix = prepared.substr(completedPrefix_.size());
    size_t newBoundary = findLastCompletedBoundary(suffix);
    if (newBoundary > 0) {
        std::string newlyCompleted = suffix.substr(0, newBoundary);
        auto compTokens = tokenize(newlyCompleted);
        if (!completedPrefix_.empty() && startsWithQuestion(compTokens)) completedSplitDiffers_ = true;
        auto compRaws = splitStatements(compTokens);
        for (const auto& rs : compRaws) {
            if (completedStmts_.find(rs.id) == completedStmts_.end()) {
                completedOrder_.push_back(rs.id);
            }
            completedStmts_[rs.id] = buildStatement(rs, false);
        }
        completedPrefix_ += newlyCompleted;
        completedScan_.feed(newlyCompleted);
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
            // Spec section 4, rule 3: an auto-closed pending statement never replaces a completed one
            bool existsCompleted = (completedStmts_.find(rs.id) != completedStmts_.end());
            if (closed.wasIncomplete && existsCompleted) {
                continue;
            }
            if (mergedStmts.find(rs.id) == mergedStmts.end()) {
                mergedOrder.push_back(rs.id);
            }
            Statement st = buildStatement(rs, closed.wasIncomplete);
            for (auto t = rs.tokens.rbegin(); t != rs.tokens.rend(); ++t) {
                // Skip the brackets that implicit closing added past the received text
                if (t->type == TokenType::Eof || t->start >= suffix.size()) continue;
                // prepareSourceText drops trailing whitespace, so check the raw text: "$u " is complete
                bool rawEndsInSpace = !rawBuffer_.empty() && std::isspace(static_cast<unsigned char>(rawBuffer_.back()));
                if (t->type == TokenType::StateVar && t->end == suffix.size() && !rawEndsInSpace)
                    st.partialStateName = t->strVal;
                break;
            }
            mergedStmts[rs.id] = std::move(st);
        }
    }

    return buildProgram(mergedOrder, mergedStmts, incomplete, true, hadText);
}

Program StreamingParser::finish() {
    finished_ = true;
    // Spec 4: "At stream end, the result MUST equal a batch parse of the full text"
    if (!reuseWork_) return parseProgram(rawBuffer_, lib_, false);
    const std::string& prepared = prep_.update(rawBuffer_, false);
    // When the final text still starts with the cached statements, a batch parse splits it at
    // the same place, and only the rest needs parsing. Three things can break that:
    // - the text no longer starts with them (a content marker or a fence rewrote it)
    // - the cached part leaves a string or bracket open, which autoClose closes at the very end
    // - a "?" line follows a cached statement, which a batch parse reads as part of it. That
    //   happens when the token that ended it was a "/" that a second "/" later turned into a
    //   comment.
    if (completedPrefix_.empty() || !completedScan_.balanced() || completedSplitDiffers_ ||
        prepared.size() < completedPrefix_.size() ||
        prepared.compare(0, completedPrefix_.size(), completedPrefix_) != 0) {
        return parseProgram(rawBuffer_, lib_, false);
    }
    AutoCloseResult closed = autoClose(prepared.substr(completedPrefix_.size()));
    auto tokens = tokenize(closed.text);
    if (startsWithQuestion(tokens)) return parseProgram(rawBuffer_, lib_, false);
    std::vector<std::string> order = completedOrder_;
    std::unordered_map<std::string, Statement> stmts = completedStmts_;
    for (const auto& rs : splitStatements(tokens)) {
        if (stmts.find(rs.id) == stmts.end()) order.push_back(rs.id);
        stmts[rs.id] = buildStatement(rs, false);
    }
    return assembleProgram(order, stmts, lib_, closed.wasIncomplete, false, !prepared.empty());
}

// Edit merge (spec/language.md section 7)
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
        // `name = null` deletes the statement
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

} // namespace openui

namespace openui {

// spec/language.md section 9.2
namespace {

struct TreeWriter {
    const LibrarySpec& lib;
    std::vector<std::string> statements; // children before parents
    std::set<std::string> emitted;

    std::string value(const Value& v, const std::string& enclosingId) {
        switch (v.kind) {
            case ValueKind::Null:
            case ValueKind::Unresolved: return "null";
            case ValueKind::Bool: return v.boolVal ? "true" : "false";
            case ValueKind::Number: return jsNumberToString(v.numVal);
            case ValueKind::String: return escapeJsonString(v.strVal);
            case ValueKind::Binding: return v.bindVal ? v.bindVal->stateName : "null";
            case ValueKind::Array: {
                std::string out = "[";
                for (size_t i = 0; v.arrVal && i < v.arrVal->size(); ++i)
                    out += (i ? ", " : "") + value((*v.arrVal)[i], enclosingId);
                return out + "]";
            }
            case ValueKind::Object: {
                std::string out = "{";
                for (size_t i = 0; v.objVal && i < v.objVal->size(); ++i)
                    out += (i ? ", " : "") + (*v.objVal)[i].first + ": " + value((*v.objVal)[i].second, enclosingId);
                return out + "}";
            }
            case ValueKind::Action: {
                if (!v.actVal) return "null";
                auto one = [&](const ActionCall& a) {
                    std::string s = "@" + a.name + "(";
                    for (size_t i = 0; i < a.args.size(); ++i) s += (i ? ", " : "") + value(a.args[i], enclosingId);
                    return s + ")";
                };
                if (v.actVal->actions.size() == 1) return one(v.actVal->actions[0]);
                std::string out = "Action([";
                for (size_t i = 0; i < v.actVal->actions.size(); ++i) out += (i ? ", " : "") + one(v.actVal->actions[i]);
                return out + "])";
            }
            case ValueKind::Component: {
                if (!v.compVal) return "null";
                const ComponentInstance& ci = *v.compVal;
                // A component from another statement is written as that statement and referenced
                // by name; one written inline in the enclosing statement stays inline.
                if (ci.statementId.empty() || ci.statementId == enclosingId) return call(ci, enclosingId);
                if (emitted.insert(ci.statementId).second)
                    statements.push_back(ci.statementId + " = " + call(ci, ci.statementId));
                return ci.statementId;
            }
        }
        return "null";
    }

    std::string call(const ComponentInstance& ci, const std::string& id) {
        std::vector<std::string> args;
        if (const ComponentSchema* schema = lib.findComponent(ci.type)) {
            for (const auto& ps : schema->props) {
                auto it = std::find_if(ci.props.begin(), ci.props.end(), [&](const auto& kv) { return kv.first == ps.name; });
                args.push_back(it == ci.props.end() ? "null" : value(it->second, id));
            }
            while (!args.empty() && args.back() == "null" && !schema->props[args.size() - 1].required) args.pop_back();
        } else {
            for (const auto& kv : ci.props) args.push_back(value(kv.second, id));
        }
        std::string out = ci.type + "(";
        for (size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + args[i];
        return out + ")";
    }
};

} // namespace

std::string serializeTree(const Value& root, const LibrarySpec& lib,
                          const std::vector<std::pair<std::string, Value>>& stateDefaults) {
    if (!root.isComponent()) return "";
    TreeWriter w{lib, {}, {}};
    std::string rootId = root.compVal->statementId.empty() ? "root" : root.compVal->statementId;
    w.emitted.insert(rootId);
    std::string out = rootId + " = " + w.call(*root.compVal, rootId);
    for (const auto& s : w.statements) out += "\n" + s;
    for (const auto& kv : stateDefaults) out += "\n" + kv.first + " = " + w.value(kv.second, "");
    return out;
}

} // namespace openui

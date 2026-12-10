#include "openui/lexer.hpp"

#include <cctype>
#include <cstdlib>

namespace openui {

namespace {

bool isIdentStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentChar(char c) {
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

std::string trimStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

// Check if a trimmed line looks like a statement start: `ident = ...` or `$ident = ...`
bool looksLikeStatementLine(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i >= line.size()) return false;
    if (line[i] == '$') i++;
    if (i >= line.size() || !isIdentStart(line[i])) return false;
    while (i < line.size() && isIdentChar(line[i])) i++;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i >= line.size() || line[i] != '=') return false;
    // Make sure it's not `==`
    if (i + 1 < line.size() && line[i + 1] == '=') return false;
    return true;
}

bool isCommentLine(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i >= line.size()) return true;
    if (line[i] == '#') return true;
    if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') return true;
    return false;
}

// Step 0: Strip ]]>openui: protocol lines (spec/overview.md section 4)
std::string stripProtocolMarkers(const std::string& raw) {
    if (raw.find("]]>openui:") == std::string::npos) return raw;
    std::string out;
    out.reserve(raw.size());
    bool inContent = true;
    bool sawAnyMarker = false;
    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t nl = raw.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? raw.size() : nl;
        std::string line = raw.substr(pos, lineEnd - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (line.rfind("]]>openui:", 0) == 0) {
            sawAnyMarker = true;
            std::string rest = line.substr(10);
            if (rest.rfind("content", 0) == 0) {
                inContent = true;
            } else {
                inContent = false; // context, end, etc.
            }
        } else if (inContent || !sawAnyMarker) {
            out += line;
            if (nl != std::string::npos) out.push_back('\n');
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

// Track double-quoted string state across a line
void updateDoubleQuoteState(const std::string& line, bool& inDoubleQuote) {
    bool esc = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (esc) {
            esc = false;
            continue;
        }
        if (c == '\\' && inDoubleQuote) {
            esc = true;
            continue;
        }
        if (c == '"') {
            inDoubleQuote = !inDoubleQuote;
        }
    }
}

// Step 1: Fence extraction (spec/language.md section 1.2)
std::string extractFences(const std::string& src) {
    if (src.find("```") == std::string::npos) return src;

    struct Block {
        std::string tag;
        std::vector<std::string> lines;
    };
    std::vector<Block> blocks;
    std::vector<std::string> outsideLines;

    bool inBlock = false;
    bool inDoubleQuote = false;
    Block current;

    size_t pos = 0;
    while (pos <= src.size()) {
        size_t nl = src.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? src.size() : nl;
        std::string line = src.substr(pos, lineEnd - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        size_t ws = 0;
        while (ws < line.size() && (line[ws] == ' ' || line[ws] == '\t')) ws++;
        bool startsWithTicks = (line.size() >= ws + 3 && line[ws] == '`' && line[ws + 1] == '`' && line[ws + 2] == '`');

        // Inline code: three backticks that close again on the same line
        bool isInlineCode = false;
        if (startsWithTicks && !inBlock) {
            size_t restPos = line.find("```", ws + 3);
            if (restPos != std::string::npos) {
                isInlineCode = true;
            }
        }

        if (startsWithTicks && !inDoubleQuote && !isInlineCode) {
            if (!inBlock) {
                inBlock = true;
                current = Block{};
                std::string after = line.substr(ws + 3);
                // Extract optional language tag and possible trailing code on same line
                size_t tStart = 0;
                while (tStart < after.size() && (after[tStart] == ' ' || after[tStart] == '\t')) tStart++;
                size_t tEnd = tStart;
                while (tEnd < after.size() && after[tEnd] != ' ' && after[tEnd] != '\t') tEnd++;
                std::string firstWord = after.substr(tStart, tEnd - tStart);
                std::string restCode = (tEnd < after.size()) ? trimStr(after.substr(tEnd)) : "";

                // If the opening line is e.g. ```root = Stack(...) (no tag, directly code)
                if (looksLikeStatementLine(after)) {
                    current.tag = "";
                    current.lines.push_back(after);
                    updateDoubleQuoteState(after, inDoubleQuote);
                } else {
                    current.tag = firstWord;
                    if (!restCode.empty()) {
                        current.lines.push_back(restCode);
                        updateDoubleQuoteState(restCode, inDoubleQuote);
                    }
                }
            } else {
                // Closing fence
                blocks.push_back(std::move(current));
                current = Block{};
                inBlock = false;
            }
        } else {
            if (inBlock) {
                current.lines.push_back(line);
                updateDoubleQuoteState(line, inDoubleQuote);
            } else {
                outsideLines.push_back(line);
                if (inDoubleQuote || looksLikeStatementLine(line)) {
                    updateDoubleQuoteState(line, inDoubleQuote);
                }
            }
        }

        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    if (inBlock) {
        // Unterminated block runs to end of text
        blocks.push_back(std::move(current));
    }

    // Filter out openui-js blocks and check if any block starts with a statement
    std::vector<Block> usableBlocks;
    bool anyBlockStartsWithStmt = false;
    for (auto& b : blocks) {
        if (b.tag == "openui-js") continue;
        bool firstIsStmt = false;
        for (const auto& l : b.lines) {
            if (isCommentLine(l)) continue;
            firstIsStmt = looksLikeStatementLine(l);
            break;
        }
        if (firstIsStmt) anyBlockStartsWithStmt = true;
        usableBlocks.push_back(std::move(b));
    }

    if (anyBlockStartsWithStmt) {
        std::string joined;
        for (size_t i = 0; i < usableBlocks.size(); ++i) {
            if (i > 0) joined.push_back('\n');
            for (size_t j = 0; j < usableBlocks[i].lines.size(); ++j) {
                if (j > 0) joined.push_back('\n');
                joined += usableBlocks[i].lines[j];
            }
        }
        return joined;
    }

    // Check if outside lines contain a statement
    bool outsideHasStmt = false;
    for (const auto& l : outsideLines) {
        if (looksLikeStatementLine(l)) {
            outsideHasStmt = true;
            break;
        }
    }
    if (outsideHasStmt) {
        std::string joined;
        for (size_t i = 0; i < outsideLines.size(); ++i) {
            if (i > 0) joined.push_back('\n');
            joined += outsideLines[i];
        }
        return joined;
    }

    return src;
}

// Step 2: Strip // and # comments outside strings (spec/language.md section 1.2)
std::string stripComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    char inStr = 0;
    bool esc = false;

    for (size_t i = 0; i < src.size(); ++i) {
        char c = src[i];
        if (esc) {
            out.push_back(c);
            esc = false;
            continue;
        }
        if (inStr) {
            if (c == '\\') {
                esc = true;
            } else if (c == inStr) {
                inStr = 0;
            }
            out.push_back(c);
            continue;
        }
        if (c == '"' || c == '\'') {
            inStr = c;
            out.push_back(c);
            continue;
        }
        if (c == '#' || (c == '/' && i + 1 < src.size() && src[i + 1] == '/')) {
            // Skip until newline
            while (i < src.size() && src[i] != '\n') i++;
            if (i < src.size() && src[i] == '\n') out.push_back('\n');
            continue;
        }
        out.push_back(c);
    }
    return out;
}

} // namespace

std::string prepareSourceText(const std::string& raw) {
    std::string s = stripProtocolMarkers(raw);
    s = extractFences(s);
    s = stripComments(s);
    return trimStr(s);
}

AutoCloseResult autoClose(const std::string& input) {
    std::vector<char> stack;
    char inStr = 0;
    bool esc = false;

    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (esc) {
            esc = false;
            continue;
        }
        if (c == '\\' && inStr) {
            esc = true;
            continue;
        }
        if (inStr) {
            if (c == inStr) inStr = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            inStr = c;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') {
            stack.push_back(c);
        } else if (c == ')' && !stack.empty() && stack.back() == '(') {
            stack.pop_back();
        } else if (c == ']' && !stack.empty() && stack.back() == '[') {
            stack.pop_back();
        } else if (c == '}' && !stack.empty() && stack.back() == '{') {
            stack.pop_back();
        }
    }

    bool incomplete = (inStr != 0) || !stack.empty();
    if (!incomplete) return {input, false};

    std::string out = input;
    if (inStr) {
        if (esc) out.push_back('\\');
        out.push_back(inStr);
    }
    for (int j = static_cast<int>(stack.size()) - 1; j >= 0; --j) {
        out.push_back(stack[j] == '(' ? ')' : (stack[j] == '[' ? ']' : '}'));
    }
    return {std::move(out), true};
}

static bool isValuePrevToken(TokenType t) {
    switch (t) {
        case TokenType::Ident:
        case TokenType::Type:
        case TokenType::StateVar:
        case TokenType::FuncName:
        case TokenType::String:
        case TokenType::Number:
        case TokenType::Bool:
        case TokenType::Null:
        case TokenType::RParen:
        case TokenType::RBrack:
            return true;
        default:
            return false; // Note: RBrace is explicitly NOT a value token per spec 1.3
    }
}

std::vector<Token> tokenize(const std::string& input) {
    std::vector<Token> tokens;
    size_t i = 0;
    const size_t n = input.size();

    while (i < n) {
        char c = input[i];

        // Spaces and tabs
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }

        // Newline (\r\n or \n)
        if (c == '\r') {
            size_t start = i;
            if (i + 1 < n && input[i + 1] == '\n') i += 2;
            else i++;
            tokens.push_back({TokenType::Newline, "\n", 0.0, false, true, start, i});
            continue;
        }
        if (c == '\n') {
            tokens.push_back({TokenType::Newline, "\n", 0.0, false, true, i, i + 1});
            i++;
            continue;
        }

        // String literals (double or single quoted)
        if (c == '"' || c == '\'') {
            char quote = c;
            size_t start = i++;
            std::string val;
            while (i < n && input[i] != quote) {
                if (input[i] == '\\' && i + 1 < n) {
                    i++;
                    char e = input[i++];
                    if (quote == '"') {
                        switch (e) {
                            case 'n': val.push_back('\n'); break;
                            case 't': val.push_back('\t'); break;
                            case 'r': val.push_back('\r'); break;
                            case '"': val.push_back('"'); break;
                            case '\\': val.push_back('\\'); break;
                            case '/': val.push_back('/'); break;
                            case 'b': val.push_back('\b'); break;
                            case 'f': val.push_back('\f'); break;
                            case 'u': {
                                if (i + 4 <= n) {
                                    unsigned int cp = 0;
                                    bool ok = true;
                                    for (int k = 0; k < 4; ++k) {
                                        char h = input[i + k];
                                        cp <<= 4;
                                        if (h >= '0' && h <= '9') cp |= (h - '0');
                                        else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                                        else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                                        else { ok = false; break; }
                                    }
                                    if (ok) {
                                        i += 4;
                                        if (cp < 0x80) {
                                            val.push_back(static_cast<char>(cp));
                                        } else if (cp < 0x800) {
                                            val.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                            val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                        } else {
                                            val.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                            val.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                            val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                        }
                                    } else {
                                        val.push_back('u');
                                    }
                                } else {
                                    val.push_back('u');
                                }
                                break;
                            }
                            default:
                                val.push_back(e);
                                break;
                        }
                    } else {
                        // Single-quoted strings support only \', \\, \n, \t
                        switch (e) {
                            case '\'': val.push_back('\''); break;
                            case '\\': val.push_back('\\'); break;
                            case 'n': val.push_back('\n'); break;
                            case 't': val.push_back('\t'); break;
                            default: val.push_back(e); break;
                        }
                    }
                } else {
                    val.push_back(input[i++]);
                }
            }
            if (i < n && input[i] == quote) i++;
            tokens.push_back({TokenType::String, std::move(val), 0.0, false, true, start, i});
            continue;
        }

        // State variable: $identifier
        if (c == '$' && i + 1 < n && isIdentStart(input[i + 1])) {
            size_t start = i++;
            while (i < n && isIdentChar(input[i])) i++;
            tokens.push_back({TokenType::StateVar, input.substr(start, i - start), 0.0, false, true, start, i});
            continue;
        }

        // Function / action name: @identifier
        if (c == '@' && i + 1 < n && isIdentStart(input[i + 1])) {
            size_t start = i++;
            size_t nameStart = i;
            while (i < n && isIdentChar(input[i])) i++;
            tokens.push_back({TokenType::FuncName, input.substr(nameStart, i - nameStart), 0.0, false, true, start, i});
            continue;
        }

        // Numbers (including negative numbers when prev token is not a value)
        bool negNum = (c == '-' && i + 1 < n && isDigit(input[i + 1]) &&
                       (tokens.empty() || !isValuePrevToken(tokens.back().type)));
        if (isDigit(c) || negNum) {
            size_t start = i;
            if (c == '-') i++;
            while (i < n && isDigit(input[i])) i++;
            // Dot is part of number ONLY when a digit follows
            if (i + 1 < n && input[i] == '.' && isDigit(input[i + 1])) {
                i++;
                while (i < n && isDigit(input[i])) i++;
            }
            bool validNum = true;
            if (i < n && (input[i] == 'e' || input[i] == 'E')) {
                i++;
                if (i < n && (input[i] == '+' || input[i] == '-')) i++;
                size_t expDigitsStart = i;
                while (i < n && isDigit(input[i])) i++;
                if (i == expDigitsStart) validNum = false; // dangling exponent
            }
            std::string rawNum = input.substr(start, i - start);
            double d = validNum ? std::strtod(rawNum.c_str(), nullptr) : 0.0;
            tokens.push_back({TokenType::Number, rawNum, d, false, validNum, start, i});
            continue;
        }

        // Identifiers, component names, keywords
        if (isIdentStart(c)) {
            size_t start = i;
            while (i < n && isIdentChar(input[i])) i++;
            std::string word = input.substr(start, i - start);
            if (word == "true") {
                tokens.push_back({TokenType::Bool, word, 0.0, true, true, start, i});
            } else if (word == "false") {
                tokens.push_back({TokenType::Bool, word, 0.0, false, true, start, i});
            } else if (word == "null") {
                tokens.push_back({TokenType::Null, word, 0.0, false, true, start, i});
            } else if (word[0] >= 'A' && word[0] <= 'Z') {
                tokens.push_back({TokenType::Type, std::move(word), 0.0, false, true, start, i});
            } else {
                tokens.push_back({TokenType::Ident, std::move(word), 0.0, false, true, start, i});
            }
            continue;
        }

        // Two-character operators
        size_t start = i;
        if (i + 1 < n) {
            char c2 = input[i + 1];
            if (c == '=' && c2 == '=') { i += 2; tokens.push_back({TokenType::EqEq, "==", 0, false, true, start, i}); continue; }
            if (c == '!' && c2 == '=') { i += 2; tokens.push_back({TokenType::NotEq, "!=", 0, false, true, start, i}); continue; }
            if (c == '>' && c2 == '=') { i += 2; tokens.push_back({TokenType::GtEq, ">=", 0, false, true, start, i}); continue; }
            if (c == '<' && c2 == '=') { i += 2; tokens.push_back({TokenType::LtEq, "<=", 0, false, true, start, i}); continue; }
            if (c == '&' && c2 == '&') { i += 2; tokens.push_back({TokenType::And, "&&", 0, false, true, start, i}); continue; }
            if (c == '|' && c2 == '|') { i += 2; tokens.push_back({TokenType::Or, "||", 0, false, true, start, i}); continue; }
        }

        // Single-character operators and punctuation
        i++;
        switch (c) {
            case '=': tokens.push_back({TokenType::Equals, "=", 0, false, true, start, i}); break;
            case '>': tokens.push_back({TokenType::Gt, ">", 0, false, true, start, i}); break;
            case '<': tokens.push_back({TokenType::Lt, "<", 0, false, true, start, i}); break;
            case '+': tokens.push_back({TokenType::Plus, "+", 0, false, true, start, i}); break;
            case '-': tokens.push_back({TokenType::Minus, "-", 0, false, true, start, i}); break;
            case '*': tokens.push_back({TokenType::Star, "*", 0, false, true, start, i}); break;
            case '/': tokens.push_back({TokenType::Slash, "/", 0, false, true, start, i}); break;
            case '%': tokens.push_back({TokenType::Percent, "%", 0, false, true, start, i}); break;
            case '&': tokens.push_back({TokenType::And, "&&", 0, false, true, start, i}); break;
            case '|': tokens.push_back({TokenType::Or, "||", 0, false, true, start, i}); break;
            case '!': tokens.push_back({TokenType::Bang, "!", 0, false, true, start, i}); break;
            case '?': tokens.push_back({TokenType::Question, "?", 0, false, true, start, i}); break;
            case ':': tokens.push_back({TokenType::Colon, ":", 0, false, true, start, i}); break;
            case '.': tokens.push_back({TokenType::Dot, ".", 0, false, true, start, i}); break;
            case ',': tokens.push_back({TokenType::Comma, ",", 0, false, true, start, i}); break;
            case '(': tokens.push_back({TokenType::LParen, "(", 0, false, true, start, i}); break;
            case ')': tokens.push_back({TokenType::RParen, ")", 0, false, true, start, i}); break;
            case '[': tokens.push_back({TokenType::LBrack, "[", 0, false, true, start, i}); break;
            case ']': tokens.push_back({TokenType::RBrack, "]", 0, false, true, start, i}); break;
            case '{': tokens.push_back({TokenType::LBrace, "{", 0, false, true, start, i}); break;
            case '}': tokens.push_back({TokenType::RBrace, "}", 0, false, true, start, i}); break;
            default:
                // Unknown characters are silently skipped (spec 1.3: lexing never fails)
                break;
        }
    }

    tokens.push_back({TokenType::Eof, "", 0.0, false, true, n, n});
    return tokens;
}

std::vector<RawStatement> splitStatements(const std::vector<Token>& tokens) {
    std::vector<RawStatement> stmts;
    size_t pos = 0;

    while (pos < tokens.size()) {
        while (pos < tokens.size() && tokens[pos].type == TokenType::Newline) pos++;
        if (pos >= tokens.size() || tokens[pos].type == TokenType::Eof) break;

        const Token& tok = tokens[pos];
        if (tok.type != TokenType::Ident && tok.type != TokenType::Type && tok.type != TokenType::StateVar) {
            while (pos < tokens.size() && tokens[pos].type != TokenType::Newline && tokens[pos].type != TokenType::Eof) pos++;
            continue;
        }

        std::string id = tok.strVal;
        TokenType idTokType = tok.type;
        size_t stmtStart = tok.start;
        pos++;

        if (pos >= tokens.size() || tokens[pos].type != TokenType::Equals) {
            while (pos < tokens.size() && tokens[pos].type != TokenType::Newline && tokens[pos].type != TokenType::Eof) pos++;
            continue;
        }
        pos++;

        std::vector<Token> expr;
        int depth = 0;
        int ternaryDepth = 0;
        while (pos < tokens.size() && tokens[pos].type != TokenType::Eof) {
            TokenType tt = tokens[pos].type;
            if (tt == TokenType::Newline && depth <= 0 && ternaryDepth <= 0) {
                size_t peek = pos + 1;
                while (peek < tokens.size() && tokens[peek].type == TokenType::Newline) peek++;
                TokenType nextT = (peek < tokens.size()) ? tokens[peek].type : TokenType::Eof;
                if (nextT == TokenType::Question) {
                    pos++;
                    continue;
                }
                break;
            }
            if (tt == TokenType::Newline) {
                pos++;
                continue;
            }
            if (tt == TokenType::LParen || tt == TokenType::LBrack || tt == TokenType::LBrace) {
                depth++;
            } else if ((tt == TokenType::RParen || tt == TokenType::RBrack || tt == TokenType::RBrace) && depth > 0) {
                depth--;
            } else if (tt == TokenType::Question && depth == 0) {
                ternaryDepth++;
            } else if (tt == TokenType::Colon && depth == 0 && ternaryDepth > 0) {
                ternaryDepth--;
            }
            expr.push_back(tokens[pos++]);
        }

        if (!expr.empty()) {
            size_t stmtEnd = (pos < tokens.size()) ? tokens[pos].start : tokens.back().end;
            stmts.push_back({std::move(id), idTokType, std::move(expr), stmtStart, stmtEnd});
        }
    }

    return stmts;
}

} // namespace openui

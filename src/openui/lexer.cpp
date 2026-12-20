#include "openui/lexer.hpp"
#include "openui/value.hpp"

#include <algorithm>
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

// Whether a trimmed line starts like a statement: `ident = ...` or `$ident = ...`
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

const std::string kMarker = "]]>openui:";
const std::string kContent = "]]>openui:content";

// 7.3: while streaming, an unfinished last line that starts with, or is a prefix of, the marker
// is held back, and so is an unfinished content marker at the end of a line. Like lang-core, a
// cut in the middle of a line counts only from `]]>` on, so a line ending in `]]` still renders.
// Returns how much of text to keep.
size_t heldBackLength(const std::string& text) {
    size_t lineStart = text.rfind('\n');
    lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;
    size_t lastSize = text.size() - lineStart;
    if (lastSize > 0 && (text.compare(lineStart, kMarker.size(), kMarker) == 0 ||
                         kMarker.compare(0, lastSize, text, lineStart, lastSize) == 0)) {
        return lineStart;
    }
    if (lastSize > 3) {
        for (size_t n = std::min(lastSize - 1, kContent.size()); n >= 3; --n) {
            if (text.compare(text.size() - n, n, kContent, 0, n) == 0) return text.size() - n;
        }
    }
    return text.size();
}

// Reads a stored message (spec/prompt.md section 7) and returns the program text of its last
// content section. While streaming, a last line that may still become a marker is held back.
std::string stripProtocolMarkers(const std::string& raw, bool streaming) {
    std::string text = raw;
    if (streaming) text.resize(heldBackLength(text));
    if (text.find(kMarker) == std::string::npos) return text;

    // 7.1: a content marker in the middle of a line starts a new line there, when `?`, a line
    // end, or the end of the message follows it.
    for (size_t at = text.find(kContent); at != std::string::npos; at = text.find(kContent, at + 1)) {
        if (at == 0 || text[at - 1] == '\n') continue;
        size_t after = at + kContent.size();
        bool ends = after == text.size() || text[after] == '?' || text[after] == '\n' ||
                    text.compare(after, 2, "\r\n") == 0;
        if (ends) text.insert(at++, 1, '\n');
    }

    // 7.2: split into sections. Text before the first marker is section 0. `end` opens nothing,
    // so text after it stays with the section it interrupted (7.3 rule 5).
    struct Section { bool content; std::string body; bool hasLine = false; };
    std::vector<Section> sections{{false, "", false}};
    size_t lastContent = std::string::npos;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
        std::string line = text.substr(pos, lineEnd - pos);
        bool crlf = !line.empty() && line.back() == '\r';
        if (crlf) line.pop_back();
        // 7.1: a marker is the prefix, a lowercase kind, then `?` or the line end
        size_t kindEnd = kMarker.size();
        while (kindEnd < line.size() && line[kindEnd] >= 'a' && line[kindEnd] <= 'z') ++kindEnd;
        bool isMarker = line.compare(0, kMarker.size(), kMarker) == 0 && kindEnd > kMarker.size() &&
                        (kindEnd == line.size() || line[kindEnd] == '?');
        if (isMarker) {
            std::string& prev = sections.back().body;  // its line end belongs to the marker
            if (!prev.empty() && prev.back() == '\r') prev.pop_back();
            std::string kind = line.substr(kMarker.size(), kindEnd - kMarker.size());
            if (kind != "end") {
                sections.push_back({kind == "content", "", false});
                if (kind == "content") lastContent = sections.size() - 1;
            }
        } else {
            Section& cur = sections.back();
            if (cur.hasLine) cur.body += '\n';
            cur.body += line;
            if (crlf) cur.body += '\r';
            cur.hasLine = true;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    // 7.3 rules 1 and 2: the last content section wins. With none, the text before the first
    // marker is the content.
    return sections[lastContent == std::string::npos ? 0 : lastContent].body;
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

// Fence extraction (spec/language.md section 1.2)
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

// Strips // and # comments outside strings (spec/language.md section 1.2). Appends the result
// for src[from, to) to out. inStr and esc carry the string state from one call to the next, so
// text can be fed in pieces that end just after a line break.
void stripCommentsInto(const std::string& src, size_t from, size_t to, char& inStr, bool& esc,
                       std::string& out) {
    for (size_t i = from; i < to; ++i) {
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
        if (c == '#' || (c == '/' && i + 1 < to && src[i + 1] == '/')) {
            while (i < to && src[i] != '\n') i++;
            if (i < to && src[i] == '\n') out.push_back('\n');
            continue;
        }
        out.push_back(c);
    }
}

std::string stripComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    char inStr = 0;
    bool esc = false;
    stripCommentsInto(src, 0, src.size(), inStr, esc, out);
    return out;
}

bool isTrimSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

} // namespace

std::string prepareSourceText(const std::string& raw, bool streaming) {
    std::string s = stripProtocolMarkers(raw, streaming);
    s = extractFences(s);
    s = stripComments(s);
    return trimStr(s);
}

void StreamingSourcePrep::reset() {
    *this = StreamingSourcePrep();
}

const std::string& StreamingSourcePrep::update(const std::string& raw, bool streaming) {
    if (raw.size() < scanned_) reset();  // not the same stream: start over
    // A marker or a fence anywhere switches to prepareSourceText for good. Each search starts
    // early enough to catch one cut across two chunks.
    if (!slow_) {
        size_t from = scanned_ > kMarker.size() ? scanned_ - kMarker.size() : 0;
        size_t fence = scanned_ > 3 ? scanned_ - 3 : 0;
        slow_ = raw.find(kMarker, from) != std::string::npos || raw.find("```", fence) != std::string::npos;
    }
    scanned_ = raw.size();
    if (slow_) {
        prepared_ = prepareSourceText(raw, streaming);
        return prepared_;
    }

    // With neither, prepareSourceText is the comment stripper and a trim over the text minus
    // what the marker check holds back, and that only ever touches the last line. Whole lines
    // go through the stripper once, and only the last line is redone per call.
    size_t lastNl = raw.rfind('\n');
    size_t lineStart = lastNl == std::string::npos ? 0 : lastNl + 1;
    if (lineStart > committed_) {
        stripCommentsInto(raw, committed_, lineStart, inStr_, esc_, stripped_);
        committed_ = lineStart;
        while (lead_ < stripped_.size() && isTrimSpace(stripped_[lead_])) lead_++;
    }
    size_t keep = streaming ? heldBackLength(raw) : raw.size();
    if (keep < committed_) keep = committed_;  // heldBackLength never cuts before the last line
    prepared_.assign(stripped_, lead_, std::string::npos);
    char inStr = inStr_;
    bool esc = esc_;
    stripCommentsInto(raw, committed_, keep, inStr, esc, prepared_);
    size_t a = 0;
    if (lead_ == stripped_.size()) {
        while (a < prepared_.size() && isTrimSpace(prepared_[a])) a++;
    }
    size_t b = prepared_.size();
    while (b > a && isTrimSpace(prepared_[b - 1])) b--;
    prepared_.resize(b);
    if (a > 0) prepared_.erase(0, a);
    return prepared_;
}

void CloseScan::feed(const std::string& input) {
    for (char c : input) {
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
}

AutoCloseResult autoClose(const std::string& input) {
    CloseScan scan;
    scan.feed(input);
    if (scan.balanced()) return {input, false};

    std::string out = input;
    if (scan.inStr) {
        if (scan.esc) out.push_back('\\');
        out.push_back(scan.inStr);
    }
    for (int j = static_cast<int>(scan.stack.size()) - 1; j >= 0; --j) {
        out.push_back(scan.stack[j] == '(' ? ')' : (scan.stack[j] == '[' ? ']' : '}'));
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
            return false; // RBrace is not a value token (spec 1.3)
    }
}

std::vector<Token> tokenize(const std::string& input) {
    std::vector<Token> tokens;
    size_t i = 0;
    const size_t n = input.size();

    while (i < n) {
        char c = input[i];

        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }

        // Newline (\r\n or \n)
        if (c == '\r') {
            size_t start = i;
            if (i + 1 < n && input[i + 1] == '\n') i += 2;
            else i++;
            tokens.push_back({TokenType::Newline, "\n", 0.0, false, start, i});
            continue;
        }
        if (c == '\n') {
            tokens.push_back({TokenType::Newline, "\n", 0.0, false, i, i + 1});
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
                                size_t used = decodeUnicodeEscape(input, i, val);
                                if (used) i += used;
                                else val.push_back('u');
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
            tokens.push_back({TokenType::String, std::move(val), 0.0, false, start, i});
            continue;
        }

        // State variable: $identifier
        if (c == '$' && i + 1 < n && isIdentStart(input[i + 1])) {
            size_t start = i++;
            while (i < n && isIdentChar(input[i])) i++;
            tokens.push_back({TokenType::StateVar, input.substr(start, i - start), 0.0, false, start, i});
            continue;
        }

        // Function / action name: @identifier
        if (c == '@' && i + 1 < n && isIdentStart(input[i + 1])) {
            size_t start = i++;
            size_t nameStart = i;
            while (i < n && isIdentChar(input[i])) i++;
            tokens.push_back({TokenType::FuncName, input.substr(nameStart, i - nameStart), 0.0, false, start, i});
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
            tokens.push_back({TokenType::Number, rawNum, d, false, start, i});
            continue;
        }

        // Identifiers, component names, keywords
        if (isIdentStart(c)) {
            size_t start = i;
            while (i < n && isIdentChar(input[i])) i++;
            std::string word = input.substr(start, i - start);
            if (word == "true") {
                tokens.push_back({TokenType::Bool, word, 0.0, true, start, i});
            } else if (word == "false") {
                tokens.push_back({TokenType::Bool, word, 0.0, false, start, i});
            } else if (word == "null") {
                tokens.push_back({TokenType::Null, word, 0.0, false, start, i});
            } else if (word[0] >= 'A' && word[0] <= 'Z') {
                tokens.push_back({TokenType::Type, std::move(word), 0.0, false, start, i});
            } else {
                tokens.push_back({TokenType::Ident, std::move(word), 0.0, false, start, i});
            }
            continue;
        }

        // Two-character operators
        size_t start = i;
        if (i + 1 < n) {
            char c2 = input[i + 1];
            if (c == '=' && c2 == '=') { i += 2; tokens.push_back({TokenType::EqEq, "==", 0, false, start, i}); continue; }
            if (c == '!' && c2 == '=') { i += 2; tokens.push_back({TokenType::NotEq, "!=", 0, false, start, i}); continue; }
            if (c == '>' && c2 == '=') { i += 2; tokens.push_back({TokenType::GtEq, ">=", 0, false, start, i}); continue; }
            if (c == '<' && c2 == '=') { i += 2; tokens.push_back({TokenType::LtEq, "<=", 0, false, start, i}); continue; }
            if (c == '&' && c2 == '&') { i += 2; tokens.push_back({TokenType::And, "&&", 0, false, start, i}); continue; }
            if (c == '|' && c2 == '|') { i += 2; tokens.push_back({TokenType::Or, "||", 0, false, start, i}); continue; }
        }

        // Single-character operators and punctuation
        i++;
        switch (c) {
            case '=': tokens.push_back({TokenType::Equals, "=", 0, false, start, i}); break;
            case '>': tokens.push_back({TokenType::Gt, ">", 0, false, start, i}); break;
            case '<': tokens.push_back({TokenType::Lt, "<", 0, false, start, i}); break;
            case '+': tokens.push_back({TokenType::Plus, "+", 0, false, start, i}); break;
            case '-': tokens.push_back({TokenType::Minus, "-", 0, false, start, i}); break;
            case '*': tokens.push_back({TokenType::Star, "*", 0, false, start, i}); break;
            case '/': tokens.push_back({TokenType::Slash, "/", 0, false, start, i}); break;
            case '%': tokens.push_back({TokenType::Percent, "%", 0, false, start, i}); break;
            case '&': tokens.push_back({TokenType::And, "&&", 0, false, start, i}); break;
            case '|': tokens.push_back({TokenType::Or, "||", 0, false, start, i}); break;
            case '!': tokens.push_back({TokenType::Bang, "!", 0, false, start, i}); break;
            case '?': tokens.push_back({TokenType::Question, "?", 0, false, start, i}); break;
            case ':': tokens.push_back({TokenType::Colon, ":", 0, false, start, i}); break;
            case '.': tokens.push_back({TokenType::Dot, ".", 0, false, start, i}); break;
            case ',': tokens.push_back({TokenType::Comma, ",", 0, false, start, i}); break;
            case '(': tokens.push_back({TokenType::LParen, "(", 0, false, start, i}); break;
            case ')': tokens.push_back({TokenType::RParen, ")", 0, false, start, i}); break;
            case '[': tokens.push_back({TokenType::LBrack, "[", 0, false, start, i}); break;
            case ']': tokens.push_back({TokenType::RBrack, "]", 0, false, start, i}); break;
            case '{': tokens.push_back({TokenType::LBrace, "{", 0, false, start, i}); break;
            case '}': tokens.push_back({TokenType::RBrace, "}", 0, false, start, i}); break;
            default:
                // Unknown characters are silently skipped (spec 1.3: lexing never fails)
                break;
        }
    }

    tokens.push_back({TokenType::Eof, "", 0.0, false, n, n});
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

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace openui {

enum class TokenType : uint8_t {
    Ident,      // lowercase or '_' start: [a-z_][a-zA-Z0-9_]*
    Type,       // uppercase start: [A-Z][a-zA-Z0-9_]*
    StateVar,   // $identifier
    FuncName,   // @identifier (value omits '@')
    String,
    Number,
    Bool,
    Null,
    Equals,
    EqEq,
    NotEq,
    Gt,
    Lt,
    GtEq,
    LtEq,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    And,        // && or &
    Or,         // || or |
    Bang,
    Question,
    Colon,
    Dot,
    Comma,
    LParen,
    RParen,
    LBrack,
    RBrack,
    LBrace,
    RBrace,
    Newline,
    Eof
};

struct Token {
    TokenType type = TokenType::Eof;
    std::string strVal;
    double numVal = 0.0;
    bool boolVal = false;
    size_t start = 0;
    size_t end = 0;
};

struct AutoCloseResult {
    std::string text;
    bool wasIncomplete = false;
};

// Keeps the last content section of a stored message (spec/prompt.md section 7), extracts
// markdown code fences, strips // and # comments, and trims. While streaming, an unfinished
// last line that may become a marker is held back.
std::string prepareSourceText(const std::string& raw, bool streaming = false);

// prepareSourceText for a buffer that only grows. update(raw) returns
// prepareSourceText(raw, streaming), where raw is the last raw passed in plus new text. Until a
// content marker or a code fence turns up it reuses the work done on the complete lines, and
// after that it calls prepareSourceText.
class StreamingSourcePrep {
public:
    void reset();
    const std::string& update(const std::string& raw, bool streaming = true);

private:
    size_t scanned_ = 0;      // raw bytes searched for markers and fences
    bool slow_ = false;       // one was found
    size_t committed_ = 0;    // raw bytes (whole lines) run through the comment stripper
    std::string stripped_;    // what the stripper made of them
    size_t lead_ = 0;         // leading whitespace in stripped_
    char inStr_ = 0;          // the stripper's string state at committed_
    bool esc_ = false;
    std::string prepared_;
};

// The string and bracket state autoClose works out, for text fed in pieces.
struct CloseScan {
    std::vector<char> stack;  // open brackets
    char inStr = 0;           // the quote of an open string
    bool esc = false;         // a backslash ends the text inside a string
    void feed(const std::string& text);
    bool balanced() const { return inStr == 0 && stack.empty(); }
};

// Auto-closes unclosed strings and brackets for progressive streaming (spec/language.md section 4).
AutoCloseResult autoClose(const std::string& input);

// spec/language.md section 1.3. Never fails.
std::vector<Token> tokenize(const std::string& input);

// Raw statement split respecting bracket depth and multiline ternaries (spec/language.md section 1.4).
struct RawStatement {
    std::string id;
    TokenType idTokenType = TokenType::Ident;
    std::vector<Token> tokens;
    size_t start = 0;
    size_t end = 0;
};

std::vector<RawStatement> splitStatements(const std::vector<Token>& tokens);

} // namespace openui

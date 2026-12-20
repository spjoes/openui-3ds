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

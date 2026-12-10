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
    Bool,       // true | false
    Null,       // null
    Equals,     // =
    EqEq,       // ==
    NotEq,      // !=
    Gt,         // >
    Lt,         // <
    GtEq,       // >=
    LtEq,       // <=
    Plus,       // +
    Minus,      // -
    Star,       // *
    Slash,      // /
    Percent,    // %
    And,        // && or &
    Or,         // || or |
    Bang,       // !
    Question,   // ?
    Colon,      // :
    Dot,        // .
    Comma,      // ,
    LParen,     // (
    RParen,     // )
    LBrack,     // [
    RBrack,     // ]
    LBrace,     // {
    RBrace,     // }
    Newline,
    Eof
};

struct Token {
    TokenType type = TokenType::Eof;
    std::string strVal;
    double numVal = 0.0;
    bool boolVal = false;
    bool validNumber = true;
    size_t start = 0;
    size_t end = 0;
};

struct AutoCloseResult {
    std::string text;
    bool wasIncomplete = false;
};

// Strips ]]>openui: protocol markers, extracts markdown code fences, strips // and # comments, trims.
std::string prepareSourceText(const std::string& raw);

// Auto-closes unclosed strings and brackets for progressive streaming (spec/language.md section 4).
AutoCloseResult autoClose(const std::string& input);

// Single-pass hand-rolled lexer (spec/language.md section 1.3). Never fails.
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

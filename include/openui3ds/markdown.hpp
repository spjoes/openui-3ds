#pragma once

// A small Markdown parser for TextContent, MarkDownRenderer and Callout text. It covers what
// models actually write: headings, paragraphs, bullet and numbered lists, block quotes, fenced
// code, horizontal rules, pipe tables, and inline bold, italic, strikethrough, code and links.

#include <cstdint>
#include <string>
#include <vector>

namespace openui3ds {
namespace md {

enum Style : uint8_t {
    Plain  = 0,
    Bold   = 1 << 0,
    Italic = 1 << 1,
    Code   = 1 << 2,
    Link   = 1 << 3,
    Strike = 1 << 4
};

struct Span {
    std::string text;
    uint8_t style = Plain;
    std::string url; // for Link
};

enum class BlockType : uint8_t {
    Paragraph,
    Heading,   // level 1..6
    Bullet,    // level = nesting depth (0 = top)
    Numbered,  // level = nesting depth, number = list number
    Quote,
    CodeBlock, // code = raw text, language = info string
    Rule,
    Table      // rows of cells; row 0 is the header
};

struct Block {
    BlockType type = BlockType::Paragraph;
    int level = 0;
    int number = 0;
    std::vector<Span> spans;                     // Paragraph, Heading, Bullet, Numbered, Quote
    std::string code;                            // CodeBlock
    std::string language;                        // CodeBlock
    std::vector<std::vector<std::vector<Span>>> rows; // Table: rows -> cells -> spans
};

std::vector<Span> parseInline(const std::string& text);
std::vector<Block> parse(const std::string& text);

// Plain text of a span list (styles dropped), e.g. for measuring or fallbacks.
std::string plainText(const std::vector<Span>& spans);

} // namespace md
} // namespace openui3ds

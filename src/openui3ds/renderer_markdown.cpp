// Markdown text (TextContent, MarkDownRenderer, Callout descriptions): headings, lists, quotes,
// code, tables and inline bold / italic / code / links, laid out word by word.
#include "openui3ds/markdown.hpp"
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>

namespace openui3ds {

using namespace detail;

namespace {

struct Piece {
    std::string text;
    uint8_t style = md::Plain;
    std::string url;
    bool spaceBefore = false;
    bool breakBefore = false; // forced line break (a newline inside a paragraph)
    float width = 0.0f;
};

// The system font has no bold face, so bold text is drawn twice, a fraction of a pixel apart.
constexpr float BOLD_OFFSET = 1.0f;
constexpr float CODE_PAD = 3.0f;

std::vector<Piece> splitIntoPieces(const std::vector<md::Span>& spans) {
    std::vector<Piece> pieces;
    bool pendingSpace = false;
    bool pendingBreak = false;
    for (const auto& span : spans) {
        std::string word;
        auto emit = [&]() {
            if (word.empty()) return;
            Piece p;
            p.text = word;
            p.style = span.style;
            p.url = span.url;
            p.spaceBefore = pendingSpace && !pieces.empty();
            p.breakBefore = pendingBreak && !pieces.empty();
            pieces.push_back(std::move(p));
            word.clear();
            pendingSpace = false;
            pendingBreak = false;
        };
        for (char c : span.text) {
            if (c == '\n') {
                emit();
                pendingBreak = true;
            } else if (c == ' ' || c == '\t') {
                emit();
                pendingSpace = true;
            } else {
                word += c;
            }
        }
        emit();
    }
    return pieces;
}

} // namespace

float Renderer::drawSpans(Canvas& canvas, const std::vector<md::Span>& spans, float x, float y, float maxW,
                          float scale, Color color, float depth, bool isTopScreen, uint8_t extraStyle) {
    std::vector<Piece> pieces = splitIntoPieces(spans);
    if (pieces.empty()) return 0.0f;

    float lh = canvas.measureTextHeight(scale) + 2.0f;
    float spaceW = std::max(2.0f, canvas.measureTextWidth("a a", scale) - canvas.measureTextWidth("aa", scale));

    // Split words that are wider than a line on their own
    std::vector<Piece> fitted;
    for (auto& p : pieces) {
        float pad = (p.style & md::Code) ? CODE_PAD * 2.0f : 0.0f;
        p.width = canvas.measureTextWidth(p.text, scale) + pad;
        if (p.width <= maxW) {
            fitted.push_back(std::move(p));
            continue;
        }
        std::string chunk;
        bool first = true;
        for (char ch : p.text) {
            std::string next = chunk + ch;
            if (!chunk.empty() && canvas.measureTextWidth(next, scale) + pad > maxW) {
                Piece q = p;
                q.text = chunk;
                q.width = canvas.measureTextWidth(chunk, scale) + pad;
                if (!first) { q.spaceBefore = false; q.breakBefore = true; }
                fitted.push_back(std::move(q));
                first = false;
                chunk = std::string(1, ch);
            } else {
                chunk = std::move(next);
            }
        }
        Piece q = p;
        q.text = chunk;
        q.width = canvas.measureTextWidth(chunk, scale) + pad;
        if (!first) { q.spaceBefore = false; q.breakBefore = true; }
        fitted.push_back(std::move(q));
    }

    float cx = x, cy = y;
    bool lineStart = true;
    for (const auto& p : fitted) {
        float gap = (p.spaceBefore && !lineStart) ? spaceW : 0.0f;
        if (p.breakBefore || (!lineStart && cx + gap + p.width > x + maxW)) {
            cx = x;
            cy += lh;
            lineStart = true;
            gap = 0.0f;
        }
        cx += gap;
        uint8_t style = static_cast<uint8_t>(p.style | extraStyle);
        Color col = color;
        if (style & md::Link) col = theme_.info;
        else if (style & md::Code) col = theme_.warning;
        else if (style & md::Strike) col = theme_.textMuted;
        else if (style & md::Bold) col = theme_.textPrimary;
        else if (style & md::Italic) col = Color{196, 181, 253, 255}; // soft violet stands in for italics

        float tx = cx;
        if (style & md::Code) {
            canvas.drawRoundedRect(cx, cy - 1.0f, p.width, lh - 1.0f, 3.0f, theme_.surfaceAlt, depth);
            tx += CODE_PAD;
        }
        canvas.drawText(tx, cy, scale, col, p.text, depth);
        if (style & md::Bold) canvas.drawText(tx + BOLD_OFFSET, cy, scale, col, p.text, depth);
        float textW = p.width - ((style & md::Code) ? CODE_PAD * 2.0f : 0.0f);
        if (style & md::Link) {
            canvas.drawRect(tx, cy + lh - 3.0f, textW, 1.0f, theme_.info.withAlpha(160), depth);
            if (isTopScreen && !p.url.empty() &&
                (p.url.rfind("http://", 0) == 0 || p.url.rfind("https://", 0) == 0)) {
                bool exists = false;
                for (const auto& kv : extractedLinks_) exists = exists || kv.second == p.url;
                if (!exists && extractedLinks_.size() < 6) {
                    // Label is the whole link text, not just this word
                    std::string label;
                    for (const auto& s : spans) if (s.url == p.url) label += s.text;
                    extractedLinks_.emplace_back(label.empty() ? "Open Link" : label, p.url);
                }
            }
        }
        if (style & md::Strike) {
            canvas.drawRect(tx, cy + lh * 0.45f, textW, 1.0f, theme_.textMuted, depth);
        }
        cx += p.width;
        lineStart = false;
    }
    return (cy - y) + lh;
}

std::shared_ptr<const std::vector<md::Block>> Renderer::parsedMarkdown(const std::string& text) {
    auto it = markdownCache_.find(text);
    if (it != markdownCache_.end()) return it->second;
    if (markdownCache_.size() >= 64) markdownCache_.clear(); // a stream grows its text every chunk
    auto blocks = std::make_shared<const std::vector<md::Block>>(md::parse(text));
    markdownCache_.emplace(text, blocks);
    return blocks;
}

float Renderer::renderMarkdown(Canvas& canvas, const std::string& text, float x, float y, float maxW,
                               float depth, float scale, Color color, bool isTopScreen) {
    std::shared_ptr<const std::vector<md::Block>> blocks = parsedMarkdown(text);
    float cy = y;
    bool first = true;
    for (const auto& b : *blocks) {
        if (!first) cy += 4.0f;
        first = false;
        switch (b.type) {
            case md::BlockType::Paragraph:
                cy += drawSpans(canvas, b.spans, x, cy, maxW, scale, color, depth, isTopScreen);
                break;
            case md::BlockType::Heading: {
                float hs = (b.level == 1) ? scale + 0.16f : (b.level == 2) ? scale + 0.10f : scale + 0.04f;
                if (cy > y) cy += 2.0f;
                cy += drawSpans(canvas, b.spans, x, cy, maxW, hs, theme_.textPrimary, depth + 0.5f, isTopScreen, md::Bold);
                if (b.level <= 2) {
                    canvas.drawRect(x, cy + 1.0f, maxW, 1.0f, theme_.border, depth);
                    cy += 3.0f;
                }
                break;
            }
            case md::BlockType::Bullet:
            case md::BlockType::Numbered: {
                float indent = 4.0f + static_cast<float>(b.level) * 12.0f;
                float lh = canvas.measureTextHeight(scale) + 2.0f;
                float markerW;
                if (b.type == md::BlockType::Bullet) {
                    markerW = 10.0f;
                    float r = (b.level == 0) ? 2.2f : 1.8f;
                    Color mc = (b.level == 0) ? theme_.info : theme_.textSecondary;
                    canvas.drawCircle(x + indent + 2.5f, cy + lh * 0.45f, r, mc, depth + 0.3f);
                } else {
                    std::string num = std::to_string(b.number) + ".";
                    markerW = std::max(14.0f, canvas.measureTextWidth(num, scale) + 4.0f);
                    canvas.drawText(x + indent, cy, scale, theme_.info, num, depth + 0.3f);
                }
                float tx = x + indent + markerW;
                cy += drawSpans(canvas, b.spans, tx, cy, maxW - (tx - x), scale, color, depth, isTopScreen);
                break;
            }
            case md::BlockType::Quote: {
                float h = drawSpans(canvas, b.spans, x + 10.0f, cy, maxW - 10.0f, scale, theme_.textSecondary, depth, isTopScreen);
                canvas.drawRect(x + 2.0f, cy - 1.0f, 3.0f, h, theme_.info.withAlpha(180), depth);
                cy += h;
                break;
            }
            case md::BlockType::CodeBlock: {
                float cs = std::max(0.34f, scale - 0.06f);
                float lh = canvas.measureTextHeight(cs) + 1.0f;
                std::vector<std::string> lines;
                size_t start = 0;
                while (start <= b.code.size()) {
                    size_t nl = b.code.find('\n', start);
                    if (nl == std::string::npos) nl = b.code.size();
                    lines.push_back(b.code.substr(start, nl - start));
                    start = nl + 1;
                }
                float h = 8.0f + static_cast<float>(lines.size()) * lh;
                drawPanel(canvas, x, cy, maxW, h, 4.0f, Color{10, 13, 22, 255}, theme_.border, depth);
                float ly = cy + 4.0f;
                for (const auto& l : lines) {
                    canvas.drawText(x + 6.0f, ly, cs, theme_.success, truncateText(canvas, l, cs, maxW - 12.0f), depth + 0.3f);
                    ly += lh;
                }
                cy += h;
                break;
            }
            case md::BlockType::Rule:
                canvas.drawRect(x, cy + 3.0f, maxW, 1.0f, theme_.border, depth);
                cy += 7.0f;
                break;
            case md::BlockType::Table: {
                size_t cols = 0;
                for (const auto& r : b.rows) cols = std::max(cols, r.size());
                if (cols == 0) break;
                float ts = std::max(0.34f, scale - 0.06f);
                float colW = maxW / static_cast<float>(cols);
                for (size_t ri = 0; ri < b.rows.size(); ++ri) {
                    const auto& row = b.rows[ri];
                    MeasureCanvas dry(canvas);
                    float rowH = 0.0f;
                    for (size_t ci = 0; ci < row.size(); ++ci) {
                        rowH = std::max(rowH, drawSpans(dry, row[ci], 0.0f, 0.0f, colW - 8.0f, ts, color, depth, false));
                    }
                    rowH += 6.0f;
                    if (ri == 0) canvas.drawRect(x, cy, maxW, rowH, theme_.surfaceAlt, depth);
                    for (size_t ci = 0; ci < row.size(); ++ci) {
                        drawSpans(canvas, row[ci], x + static_cast<float>(ci) * colW + 4.0f, cy + 3.0f, colW - 8.0f, ts,
                                  ri == 0 ? theme_.textPrimary : color, depth + (ri == 0 ? 0.3f : 0.0f),
                                  isTopScreen, ri == 0 ? md::Bold : md::Plain);
                    }
                    cy += rowH;
                    canvas.drawRect(x, cy, maxW, 1.0f, theme_.border, depth);
                }
                cy += 1.0f;
                break;
            }
        }
    }
    return cy - y;
}

} // namespace openui3ds

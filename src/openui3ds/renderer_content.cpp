// Display content: Image, Markdown, Header, Separator, Text, Tag, TagBlock, Callout, Metric, ProgressBar, CodeBlock, Table, Steps.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"
#include "openui3ds/markdown.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

using namespace detail;

std::optional<float> Renderer::renderContentNode(Canvas& canvas, [[maybe_unused]] openui::Session& session, const openui::Value& node,
        float x, float y, float maxW, float baseDepth,
        [[maybe_unused]] const std::string& enclosingForm, [[maybe_unused]] bool collectHits,
        [[maybe_unused]] bool isTopScreen, [[maybe_unused]] bool insideExplicitBranch) {
    const auto& c = *node.compVal;
    const std::string& t = c.type;
    (void)c;

    // --- Image: decoded texture once loaded, a labelled placeholder while loading or on failure ---
    if (t == "Image") {
        std::string alt = node.getPropString("alt", "Image");
        std::string src = node.getPropString("src");
        const ImageCache::Image* img = src.empty() ? nullptr : &images_.request(src);
        float maxH = isTopScreen ? 150.0f : 110.0f;

        if (img && img->state == ImageCache::State::Ready && img->width > 0 && img->height > 0) {
            float aspect = static_cast<float>(img->height) / static_cast<float>(img->width);
            float dw = maxW, dh = maxW * aspect;
            if (dh > maxH) {
                dh = maxH;
                dw = dh / aspect;
            }
            float dx = x + (maxW - dw) * 0.5f;
            canvas.drawRect(dx - 1.0f, y - 1.0f, dw + 2.0f, dh + 2.0f, theme_.border, baseDepth);
            canvas.drawTexture(img->texture, dx, y, dw, dh, baseDepth + 0.5f);
            return dh;
        }

        bool loading = img && img->state == ImageCache::State::Loading;
        float h = std::clamp(maxW * 0.42f, 58.0f, maxH);
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        float tx = x + 8.0f;
        if (maxW >= 110.0f) {
            float ix = x + 8.0f, iy = y + (h - 46.0f) * 0.5f;
            canvas.drawCircle(ix + 30.0f, iy + 7.0f, 5.0f, theme_.warning, baseDepth + 0.5f);
            canvas.drawTriangle(ix, iy + 34.0f, ix + 15.0f, iy + 12.0f, ix + 30.0f, iy + 34.0f, theme_.success, baseDepth + 0.5f);
            canvas.drawTriangle(ix + 14.0f, iy + 34.0f, ix + 28.0f, iy + 18.0f, ix + 42.0f, iy + 34.0f, theme_.info, baseDepth + 0.5f);
            tx = x + 58.0f;
        }
        float textW = x + maxW - tx - 6.0f;
        auto lines = wrapText(canvas, alt, 0.38f, textW);
        float lh = canvas.measureTextHeight(0.38f) + 2.0f;
        float ty = y + 8.0f;
        for (size_t i = 0; i < lines.size() && i < 3; ++i) {
            canvas.drawText(tx, ty, 0.38f, theme_.textPrimary, lines[i], baseDepth + 0.5f);
            ty += lh;
        }
        std::string status = !img ? "image" : loading ? "Loading" : img->error;
        if (loading) { // three dots that fill in turn
            int phase = static_cast<int>((canvas.nowMs() / 250) % 4);
            status += std::string(static_cast<size_t>(phase), '.');
        }
        canvas.drawText(tx, y + h - 14.0f, 0.32f, loading ? theme_.info : theme_.textMuted,
                        truncateText(canvas, status, 0.32f, textW), baseDepth);
        return h;
    }

    // --- Header / CardHeader ---
    if (t == "Header" || t == "CardHeader") {
        std::string title = node.getPropString("title");
        std::string sub = node.getPropString("subtitle");
        float cy = y;
        float tlh = canvas.measureTextHeight(0.56f) + 2.0f;
        for (const auto& l : wrapText(canvas, title, 0.56f, maxW)) {
            canvas.drawText(x, cy, 0.56f, theme_.textPrimary, l, baseDepth + 0.5f);
            cy += tlh;
        }
        if (!sub.empty()) {
            cy += 2.0f;
            float slh = canvas.measureTextHeight(0.40f) + 2.0f;
            for (const auto& l : wrapText(canvas, sub, 0.40f, maxW)) {
                canvas.drawText(x, cy, 0.40f, theme_.textSecondary, l, baseDepth);
                cy += slh;
            }
        }
        return std::max(16.0f, cy - y);
    }

    // --- Separator ---
    if (t == "Separator") {
        canvas.drawRect(x, y + 5.0f, maxW, 1.0f, theme_.border, baseDepth);
        return 11.0f;
    }

    // --- Markdown (TextContent and MarkDownRenderer) ---
    if (t == "Markdown") {
        std::string size = node.getPropString("size");
        float sc = 0.44f;
        Color col = theme_.textPrimary;
        if (size == "large" || size == "large-heavy") sc = (size == "large") ? 0.52f : 0.56f;
        else if (size == "small" || size == "small-heavy") { sc = 0.38f; col = theme_.textSecondary; }
        std::string text = node.getPropString("text");
        if (size == "large-heavy" || size == "small-heavy") {
            // Heavy sizes are bold throughout; a single span keeps the rest of the markup intact.
            return std::max(canvas.measureTextHeight(sc) + 2.0f,
                            drawSpans(canvas, md::parseInline(text), x, y, maxW, sc, col, baseDepth, isTopScreen, md::Bold));
        }
        return std::max(canvas.measureTextHeight(sc) + 2.0f,
                        renderMarkdown(canvas, text, x, y, maxW, baseDepth, sc, col, isTopScreen));
    }

    // --- Text / TextContent ---
    if (t == "Text" || t == "TextContent") {
        std::string txt = stripAndExtractMarkdownLinks(node.getPropString("text"),
                                                       isTopScreen ? &extractedLinks_ : nullptr);
        std::string var = node.getPropString("variant", node.getPropString("size"));
        float sc = 0.44f;
        Color col = theme_.textPrimary;
        if (var == "heading" || var == "large" || var == "large-heavy") { sc = 0.56f; }
        else if (var == "caption" || var == "small") { sc = 0.38f; col = theme_.textSecondary; }
        else if (var == "muted") { col = theme_.textMuted; }
        else if (var == "bold" || var == "small-heavy") { col = theme_.info; }

        auto lines = wrapText(canvas, txt, sc, maxW);
        float lh = canvas.measureTextHeight(sc) + 2.0f;
        float cy = y;
        for (const auto& l : lines) {
            canvas.drawText(x, cy, sc, col, l, baseDepth);
            cy += lh;
        }
        return std::max(lh, cy - y);
    }

    // --- Tag ---
    if (t == "Tag") {
        std::string txt = node.getPropString("text");
        Color bg = theme_.tagColor(node.getPropString("color", "gray"));
        float tw = canvas.measureTextWidth(txt, 0.38f) + 12.0f;
        float w = std::min(maxW, tw);
        canvas.drawRoundedRect(x, y, w, 16.0f, 4.0f, bg.withAlpha(60), baseDepth + 0.5f);
        canvas.drawRectOutline(x, y, w, 16.0f, 1.0f, bg, baseDepth + 0.5f);
        canvas.drawText(x + 6.0f, y + 3.0f, 0.38f, theme_.textPrimary, truncateText(canvas, txt, 0.38f, w - 10.0f), baseDepth + 0.5f);
        return 18.0f;
    }

    // --- TagBlock ---
    if (t == "TagBlock") {
        const openui::Value* tags = node.getProp("tags");
        if (!tags || !tags->isArray() || !tags->arrVal) return 0.0f;
        float cx = x, cy = y;
        for (const auto& tag : *tags->arrVal) {
            std::string txt = tag.getPropString("text");
            float tw = canvas.measureTextWidth(txt, 0.38f) + 14.0f;
            if (cx + tw > x + maxW && cx > x) {
                cx = x;
                cy += 20.0f;
            }
            renderNode(canvas, session, tag, cx, cy, tw, baseDepth, enclosingForm, collectHits, isTopScreen, true);
            cx += tw + 4.0f;
        }
        return (cy - y) + 18.0f;
    }

    // --- Callout (word-wrapped!) ---
    if (t == "Callout") {
        std::string var = node.getPropString("variant", "info");
        std::string title = node.getPropString("title");
        std::string desc = node.getPropString("description");
        Color accent = theme_.tagColor(var);

        float innerW = maxW - 16.0f;
        auto titleLines = wrapText(canvas, title, 0.44f, innerW);
        float tlh = canvas.measureTextHeight(0.44f) + 2.0f;
        float descH = 0.0f;
        if (!desc.empty()) {
            MeasureCanvas dry(canvas);
            descH = renderMarkdown(dry, desc, 0.0f, 0.0f, innerW, 0.0f, 0.38f, theme_.textSecondary, false);
        }

        float h = 10.0f + std::max(1, static_cast<int>(titleLines.size())) * tlh;
        if (descH > 0.0f) h += 2.0f + descH;
        h = std::max(26.0f, h);

        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRect(x, y, 3.5f, h, accent, baseDepth + 0.5f);

        float cy = y + 5.0f;
        for (const auto& l : titleLines) {
            canvas.drawText(x + 9.0f, cy, 0.44f, accent, l, baseDepth + 0.5f);
            cy += tlh;
        }
        if (descH > 0.0f) {
            renderMarkdown(canvas, desc, x + 9.0f, cy + 2.0f, innerW, baseDepth + 0.5f, 0.38f,
                           theme_.textSecondary, isTopScreen);
        }
        return h;
    }

    // --- Metric (Stereoscopic 3D elevated KPI tile) ---
    if (t == "Metric") {
        std::string label = node.getPropString("label");
        std::string valStr = node.getPropString("value");
        std::string delta = node.getPropString("delta");
        std::string trend = node.getPropString("trend");
        float d = isTopScreen ? theme_.depthElevated : 0.0f;
        float h = 42.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surfaceAlt, d);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, d);
        canvas.drawText(x + 6.0f, y + 4.0f, 0.38f, theme_.textSecondary,
                        truncateText(canvas, label, 0.38f, maxW - 12.0f), d + 0.5f);
        canvas.drawText(x + 6.0f, y + 18.0f, 0.60f, theme_.textPrimary,
                        truncateText(canvas, valStr, 0.60f, maxW - 12.0f), d + 1.2f);
        if (!delta.empty()) {
            Color dc = (trend == "up") ? theme_.success : (trend == "down" ? theme_.danger : theme_.info);
            float dw = canvas.measureTextWidth(delta, 0.38f);
            canvas.drawText(x + maxW - dw - 6.0f, y + 22.0f, 0.38f, dc, delta, d + 1.0f);
        }
        return h;
    }

    // --- ProgressBar ---
    if (t == "ProgressBar") {
        std::string label = node.getPropString("label");
        double val = node.getPropNumber("value", 0.0);
        double maxV = node.getPropNumber("max", 100.0);
        if (maxV <= 0.0) maxV = 100.0;
        float pct = std::clamp(static_cast<float>(val / maxV), 0.0f, 1.0f);
        Color col = theme_.tagColor(node.getPropString("color", "blue"));

        canvas.drawText(x, y, 0.40f, theme_.textPrimary, truncateText(canvas, label, 0.40f, maxW - 36.0f), baseDepth);
        char pbuf[16];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int>(pct * 100.0f));
        float pw = canvas.measureTextWidth(pbuf, 0.38f);
        canvas.drawText(x + maxW - pw, y, 0.38f, theme_.textSecondary, pbuf, baseDepth);

        float barY = y + 14.0f;
        canvas.drawRoundedRect(x, barY, maxW, 8.0f, 3.0f, theme_.surfaceAlt, baseDepth);
        if (pct > 0.01f) {
            canvas.drawRoundedRect(x, barY, std::max(6.0f, maxW * pct), 8.0f, 3.0f, col, baseDepth + 1.0f);
        }
        return 26.0f;
    }

    // --- CodeBlock ---
    if (t == "CodeBlock") {
        std::string code = node.getPropString("code");
        std::string lang = node.getPropString("language");
        std::vector<std::string> lines;
        std::istringstream ss(code);
        std::string l;
        while (std::getline(ss, l) && lines.size() < 8) lines.push_back(l);
        float h = 14.0f + static_cast<float>(lines.size()) * 11.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, {10, 14, 22, 255}, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        if (!lang.empty()) {
            canvas.drawText(x + maxW - canvas.measureTextWidth(lang, 0.34f) - 6.0f, y + 3.0f, 0.34f, theme_.textMuted, lang, baseDepth);
        }
        float cy = y + 6.0f;
        for (const auto& cl : lines) {
            canvas.drawText(x + 6.0f, cy, 0.38f, {147, 197, 253, 255}, truncateText(canvas, cl, 0.38f, maxW - 12.0f), baseDepth);
            cy += 11.0f;
        }
        return h;
    }

    // --- Table / Col ---
    if (t == "Table") {
        const openui::Value* cols = node.getProp("columns");
        if (!cols || !cols->isArray() || !cols->arrVal || cols->arrVal->empty()) return 0.0f;
        size_t nCols = cols->arrVal->size();
        size_t nRows = 0;
        for (const auto& col : *cols->arrVal) {
            const openui::Value* d = col.getProp("data");
            if (d && d->isArray() && d->arrVal) nRows = std::max(nRows, d->arrVal->size());
        }
        float rowH = 16.0f;
        float colW = maxW / static_cast<float>(nCols);
        std::string tableTitle = node.getPropString("title");
        float titleH = 0.0f;
        if (!tableTitle.empty()) {
            canvas.drawText(x, y, 0.42f, theme_.textPrimary, truncateText(canvas, tableTitle, 0.42f, maxW), baseDepth);
            titleH = 16.0f;
            y += titleH;
        }
        float totalH = rowH * static_cast<float>(nRows + 1);

        canvas.drawRoundedRect(x, y, maxW, totalH, 4.0f, theme_.surface, baseDepth);
        canvas.drawRect(x, y, maxW, rowH, theme_.surfaceAlt, baseDepth);

        for (size_t ci = 0; ci < nCols; ++ci) {
            const auto& col = (*cols->arrVal)[ci];
            float cx = x + static_cast<float>(ci) * colW;
            canvas.drawText(cx + 4.0f, y + 3.0f, 0.38f, theme_.info,
                            truncateText(canvas, col.getPropString("label"), 0.38f, colW - 8.0f), baseDepth + 0.5f);
            const openui::Value* d = col.getProp("data");
            for (size_t ri = 0; ri < nRows; ++ri) {
                float ry = y + rowH * static_cast<float>(ri + 1);
                if (ci == 0 && (ri % 2 == 1)) {
                    canvas.drawRect(x, ry, maxW, rowH, theme_.surfaceAlt.withAlpha(90), baseDepth);
                }
                if (d && d->isArray() && d->arrVal && ri < d->arrVal->size()) {
                    std::string cell = (*d->arrVal)[ri].toDisplayString();
                    canvas.drawText(cx + 4.0f, ry + 3.0f, 0.36f, theme_.textPrimary,
                                    truncateText(canvas, cell, 0.36f, colW - 8.0f), baseDepth);
                }
            }
        }
        canvas.drawRectOutline(x, y, maxW, totalH, 1.0f, theme_.border, baseDepth);
        return totalH + titleH;
    }

    // --- Steps (numbered markers joined by a line, title and details beside each) ---
    if (t == "Steps") {
        const openui::Value* items = node.getProp("items");
        if (!items || !items->isArray() || !items->arrVal || items->arrVal->empty()) return 0.0f;
        float tlh = canvas.measureTextHeight(0.42f) + 2.0f;
        float dlh = canvas.measureTextHeight(0.36f) + 2.0f;
        float numH = canvas.measureTextHeight(0.36f);
        float textX = x + 26.0f;
        float textW = maxW - 28.0f;
        float cy = y;
        size_t count = items->arrVal->size();
        for (size_t i = 0; i < count; ++i) {
            const auto& item = (*items->arrVal)[i];
            std::string title = item.isComponent() ? item.getPropString("title") : item.toDisplayString();
            std::string details = item.isComponent() ? item.getPropString("subtitle") : "";
            auto tLines = wrapText(canvas, title, 0.42f, textW);
            auto dLines = details.empty() ? std::vector<std::string>{} : wrapText(canvas, details, 0.36f, textW);
            float rowH = std::max(20.0f, static_cast<float>(tLines.size()) * tlh + static_cast<float>(dLines.size()) * dlh + 4.0f);

            if (i + 1 < count) {
                canvas.drawLine(x + 9.0f, cy + 18.0f, x + 9.0f, cy + rowH + 6.0f, 2.0f, theme_.border, baseDepth);
            }
            canvas.drawCircle(x + 9.0f, cy + 9.0f, 8.0f, theme_.primary, baseDepth + 0.5f);
            std::string num = std::to_string(i + 1);
            float nw = canvas.measureTextWidth(num, 0.36f);
            canvas.drawText(x + 9.0f - nw * 0.5f, cy + 9.0f - numH * 0.5f, 0.36f, theme_.textPrimary, num, baseDepth + 0.8f);

            float ty = cy + 1.0f;
            for (const auto& l : tLines) {
                canvas.drawText(textX, ty, 0.42f, theme_.textPrimary, l, baseDepth + 0.3f);
                ty += tlh;
            }
            for (const auto& l : dLines) {
                canvas.drawText(textX, ty, 0.36f, theme_.textMuted, l, baseDepth);
                ty += dlh;
            }
            cy += rowH + 6.0f;
        }
        return std::max(0.0f, cy - y - 6.0f);
    }

    return std::nullopt;
}

} // namespace openui3ds

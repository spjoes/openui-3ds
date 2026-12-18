// Display content: Image, Markdown, Header, Separator, Text, Tag, TagBlock, Callout, Metric, ProgressBar, CodeBlock, Table, Steps,
// and the card building blocks Icon, MediaText (IconText / ImageText / ImageTextLarge), TextBlock (Text / BoldText), MetricIndicator.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"
#include "openui3ds/markdown.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

using namespace detail;

namespace detail {

std::vector<float> tableColumnWidths(const std::vector<float>& hints, float totalW) {
    float known = 0.0f;
    size_t nKnown = 0;
    for (float h : hints) if (h > 0.0f) { known += h; ++nKnown; }
    float avg = nKnown ? known / static_cast<float>(nKnown) : 1.0f;
    std::vector<float> w;
    float sum = 0.0f;
    for (float h : hints) { w.push_back(h > 0.0f ? h : avg); sum += w.back(); }
    for (float& v : w) v *= totalW / std::max(1e-3f, sum);
    return w;
}

float drawTableGrid(Canvas& canvas, const Theme& theme, float x, float y, const std::vector<float>& colW,
                    const std::vector<std::string>& headers, size_t nRows, float rowH, float depth,
                    const std::function<GridCell(size_t row, size_t col)>& cell) {
    float w = 0.0f;
    for (float cw : colW) w += cw;
    float totalH = rowH * static_cast<float>(nRows + 1);
    float ty = 3.0f + (rowH - 16.0f) * 0.5f;
    canvas.drawRoundedRect(x, y, w, totalH, 4.0f, theme.surface, depth);
    canvas.drawRect(x, y, w, rowH, theme.surfaceAlt, depth);
    for (size_t ri = 1; ri < nRows; ri += 2) {
        canvas.drawRect(x, y + rowH * static_cast<float>(ri + 1), w, rowH, theme.surfaceAlt.withAlpha(90), depth);
    }
    float cx = x;
    for (size_t ci = 0; ci < colW.size(); ++ci) {
        float cw = colW[ci];
        if (ci < headers.size()) {
            canvas.drawText(cx + 4.0f, y + ty, 0.38f, theme.info, truncateText(canvas, headers[ci], 0.38f, cw - 8.0f), depth + 0.5f);
        }
        for (size_t ri = 0; ri < nRows; ++ri) {
            float ry = y + rowH * static_cast<float>(ri + 1);
            GridCell gc = cell(ri, ci);
            canvas.drawText(cx + 4.0f, ry + ty, 0.36f, gc.color, truncateText(canvas, gc.text, 0.36f, cw - 8.0f), depth);
            if (gc.highlight) canvas.drawRectOutline(cx + 1.0f, ry + 1.0f, cw - 2.0f, rowH - 2.0f, 1.5f, theme.focusRing, depth + 0.5f);
        }
        cx += cw;
    }
    canvas.drawRectOutline(x, y, w, totalH, 1.0f, theme.border, depth);
    return totalH;
}

} // namespace detail

float Renderer::drawWrapped(Canvas& canvas, const std::string& text, float x, float y, float maxW, float scale,
                            Color color, float depth, bool bold, size_t maxLines, bool alignRight) {
    auto lines = wrapText(canvas, text, scale, maxW - (bold ? 1.0f : 0.0f));
    if (maxLines > 0 && lines.size() > maxLines) {
        lines.resize(maxLines);
        lines.back() = truncateText(canvas, lines.back() + " ...", scale, maxW);
    }
    float lh = canvas.measureTextHeight(scale) + 2.0f;
    float cy = y;
    for (const auto& l : lines) {
        float lx = alignRight ? x + maxW - canvas.measureTextWidth(l, scale) - (bold ? 1.0f : 0.0f) : x;
        drawText2(canvas, lx, cy, scale, color, l, depth, bold);
        cy += lh;
    }
    return cy - y;
}

void Renderer::drawImageFit(Canvas& canvas, const std::string& src, float x, float y, float w, float h, float depth) {
    const ImageCache::Image* img = src.empty() ? nullptr : &images_.request(src);
    canvas.drawRoundedRect(x, y, w, h, 4.0f, theme_.surfaceAlt, depth);
    if (img && img->state == ImageCache::State::Ready && img->width > 0 && img->height > 0) {
        float aspect = static_cast<float>(img->height) / static_cast<float>(img->width);
        float dw = w, dh = w * aspect;
        if (dh > h) { dh = h; dw = h / aspect; }
        canvas.drawTexture(img->texture, x + (w - dw) * 0.5f, y + (h - dh) * 0.5f, dw, dh, depth + 0.3f);
        return;
    }
    drawIcon(canvas, "image", "", x + w * 0.5f, y + h * 0.5f, std::min({w, h, 30.0f}) * 0.7f, theme_.textMuted, depth + 0.3f);
}

void Renderer::drawIconBadge(Canvas& canvas, const std::string& icon, const std::string& category,
                             const std::string& variant, float x, float y, float size, float depth) {
    Color bg = theme_.surfaceAlt, fg = theme_.textPrimary;
    if (variant == "inverted") { bg = theme_.textPrimary; fg = theme_.bgTop; }
    else if (variant == "filled") { bg = theme_.primary; }
    else if (variant == "soft") { bg = theme_.primary.withAlpha(60); fg = theme_.primaryHover; }
    else if (variant == "info" || variant == "success" || variant == "warning" || variant == "danger") {
        fg = theme_.tagColor(variant);
        bg = fg.withAlpha(50);
    }
    canvas.drawRoundedRect(x, y, size, size, size * 0.3f, bg, depth);
    drawIcon(canvas, icon, category, x + size * 0.5f, y + size * 0.5f, size * 0.62f, fg, depth + 0.3f);
}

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
        std::vector<std::string> headers;
        size_t nRows = 0;
        for (const auto& col : *cols->arrVal) {
            headers.push_back(col.getPropString("label"));
            const openui::Value* d = col.getProp("data");
            if (d && d->isArray() && d->arrVal) nRows = std::max(nRows, d->arrVal->size());
        }
        std::string tableTitle = node.getPropString("title");
        float titleH = 0.0f;
        if (!tableTitle.empty()) {
            canvas.drawText(x, y, 0.42f, theme_.textPrimary, truncateText(canvas, tableTitle, 0.42f, maxW), baseDepth);
            titleH = 16.0f;
        }
        auto colW = tableColumnWidths(std::vector<float>(headers.size(), 0.0f), maxW);
        return titleH + drawTableGrid(canvas, theme_, x, y + titleH, colW, headers, nRows, 16.0f, baseDepth,
                                      [&](size_t ri, size_t ci) {
            const openui::Value* d = (*cols->arrVal)[ci].getProp("data");
            bool has = d && d->isArray() && d->arrVal && ri < d->arrVal->size();
            return GridCell{has ? (*d->arrVal)[ri].toDisplayString() : "", theme_.textPrimary};
        });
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

    // --- Icon: a vector glyph standing in for the lucide icon ---
    if (t == "Icon") {
        drawIcon(canvas, node.getPropString("name"), node.getPropString("category"), x + 9.0f, y + 9.0f, 16.0f,
                 theme_.textPrimary, baseDepth + 0.5f);
        return 18.0f;
    }

    // --- MediaText: IconText (icon badge), ImageText (thumbnail) or ImageTextLarge (banner) with a title ---
    if (t == "MediaText") {
        std::string src = node.getPropString("src");
        std::string title = node.getPropString("title");
        std::string sub = node.getPropString("subtitle");
        std::string layout = node.getPropString("layout");
        bool bold = node.getPropBool("bold");
        float d = baseDepth + 0.5f;
        auto drawTitles = [&](Canvas& cv, float tx, float ty, float tw) {
            float h = drawWrapped(cv, title, tx, ty, tw, 0.42f, theme_.textPrimary, d, bold, 2);
            if (!sub.empty()) h += drawWrapped(cv, sub, tx, ty + h, tw, 0.34f, theme_.textSecondary, d, false, 2);
            return h;
        };
        if (layout == "banner") {
            float bh = std::min(maxW * 0.5f, isTopScreen ? 96.0f : 72.0f);
            drawImageFit(canvas, src, x, y, maxW, bh, baseDepth);
            return bh + 4.0f + drawTitles(canvas, x, y + bh + 4.0f, maxW);
        }
        std::string sz = node.getPropString("size");
        float side = !src.empty() ? std::clamp(static_cast<float>(node.getPropNumber("imageSize", 28.0)), 16.0f, 64.0f)
                   : (sz == "xs") ? 14.0f : (sz == "s" || sz == "sm") ? 18.0f : (sz == "l" || sz == "lg") ? 28.0f
                   : (sz == "xl") ? 34.0f : 22.0f;
        if (!src.empty()) drawImageFit(canvas, src, x, y, side, side, d);
        else drawIconBadge(canvas, node.getPropString("icon"), node.getPropString("category"),
                           node.getPropString("variant"), x, y, side, d);
        if (layout == "vertical") return side + 4.0f + drawTitles(canvas, x, y + side + 4.0f, maxW);
        float tw = maxW - side - 6.0f;
        MeasureCanvas dry(canvas);
        float ty = y + std::max(0.0f, (side - drawTitles(dry, 0.0f, 0.0f, tw)) * 0.5f); // centre short titles on the badge
        return std::max(side, (ty - y) + drawTitles(canvas, x + side + 6.0f, ty, tw));
    }

    // --- TextBlock: official Text / BoldText, a line with optional subtext (green/red for metrics) ---
    if (t == "TextBlock") {
        std::string size = node.getPropString("size");
        float sc = (size == "xs") ? 0.36f : (size == "md") ? 0.50f : (size == "lg") ? 0.58f : 0.42f;
        std::string tone = node.getPropString("tone");
        Color subCol = (tone == "positive") ? theme_.success : (tone == "negative") ? theme_.danger : theme_.textSecondary;
        bool right = (node.getPropString("align") == "right");
        float h = drawWrapped(canvas, node.getPropString("text"), x, y, maxW, sc, theme_.textPrimary, baseDepth,
                              node.getPropBool("bold"), 0, right);
        std::string sub = node.getPropString("subtext");
        if (!sub.empty()) h += drawWrapped(canvas, sub, x, y + h, maxW, 0.34f, subCol, baseDepth, false, 0, right);
        return std::max(h, canvas.measureTextHeight(sc) + 2.0f);
    }

    // --- MetricIndicator: big value, struck-through previous value, +/- trend arrow, subtext ---
    if (t == "MetricIndicator") {
        bool isInline = node.getPropBool("inline");
        float vs = isInline ? 0.52f : 0.60f;
        float d = baseDepth + (isTopScreen ? 0.8f : 0.0f);
        std::string value = truncateText(canvas, node.getPropString("value"), vs, maxW - 2.0f);
        float vh = canvas.measureTextHeight(vs);
        float sy = y + vh - canvas.measureTextHeight(0.38f) - 1.0f; // small text sits on the value's baseline
        drawText2(canvas, x, y, vs, theme_.textPrimary, value, d, true);
        float cx = x + canvas.measureTextWidth(value, vs) + 7.0f;
        std::string prev = node.getPropString("previous");
        if (!prev.empty()) {
            float pw = canvas.measureTextWidth(prev, 0.38f);
            canvas.drawText(cx, sy, 0.38f, theme_.textMuted, prev, baseDepth);
            canvas.drawRect(cx, sy + canvas.measureTextHeight(0.38f) * 0.5f, pw, 1.0f, theme_.textMuted, baseDepth);
            cx += pw + 6.0f;
        }
        std::string trend = node.getPropString("trend");
        const openui::Value* tv = node.getProp("trendValue");
        if (!trend.empty() || tv) {
            bool down = (trend == "down");
            Color tc = down ? theme_.danger : theme_.success;
            float ay = sy + canvas.measureTextHeight(0.38f) * 0.5f;
            if (down) canvas.drawTriangle(cx, ay - 3.0f, cx + 8.0f, ay - 3.0f, cx + 4.0f, ay + 3.0f, tc, d);
            else canvas.drawTriangle(cx, ay + 3.0f, cx + 8.0f, ay + 3.0f, cx + 4.0f, ay - 3.0f, tc, d);
            cx += 10.0f;
            if (tv) {
                std::string pct = std::string(down ? "-" : "+") + openui::jsNumberToString(std::fabs(tv->toNumber())) + "%";
                canvas.drawText(cx, sy, 0.38f, tc, pct, d);
                cx += canvas.measureTextWidth(pct, 0.38f) + 6.0f;
            }
        }
        float h = vh + 2.0f;
        std::string sub = node.getPropString("subtext");
        if (!sub.empty()) {
            if (isInline && cx + canvas.measureTextWidth(sub, 0.36f) <= x + maxW) {
                canvas.drawText(cx, sy, 0.36f, theme_.textSecondary, sub, baseDepth);
            } else {
                h += drawWrapped(canvas, sub, x, y + h, maxW, 0.36f, theme_.textSecondary, baseDepth);
            }
        }
        return h;
    }

    return std::nullopt;
}

} // namespace openui3ds

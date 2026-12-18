// Charts: BarChart, LineChart, PieChart (pie, donut, stacked bar, radial), RadarChart. Bars, lines and slices sit at stereoscopic depth on the top screen.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

using namespace detail;

std::optional<float> Renderer::renderChartsNode(Canvas& canvas, [[maybe_unused]] openui::Session& session, const openui::Value& node,
        float x, float y, float maxW, float baseDepth,
        [[maybe_unused]] const std::string& enclosingForm, [[maybe_unused]] bool collectHits,
        [[maybe_unused]] bool isTopScreen, [[maybe_unused]] bool insideExplicitBranch) {
    const auto& c = *node.compVal;
    const std::string& t = c.type;
    (void)c;

    // --- BarChart (vertical / horizontal, grouped / stacked; bars float in 3D by height) ---
    if (t == "BarChart") {
        std::string title = node.getPropString("title");
        const openui::Value* labels = node.getProp("labels");
        const openui::Value* series = node.getProp("series");
        bool stacked = node.getPropBool("stacked");
        bool horizontal = node.getPropBool("horizontal");
        bool ready = labels && labels->isArray() && labels->arrVal && !labels->arrVal->empty() &&
                     series && series->isArray() && series->arrVal && !series->arrVal->empty();
        size_t nLabels = ready ? labels->arrVal->size() : 0;
        size_t nSeries = ready ? series->arrVal->size() : 0;
        float headH = (title.empty() && nSeries < 2) ? 8.0f : 22.0f;
        float rowH = 15.0f;
        float h = (horizontal && ready) ? headH + rowH * static_cast<float>(nLabels) + 6.0f : 112.0f;
        float cd = isTopScreen ? theme_.depthChart : 0.0f;

        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        float legendX = x + maxW - 6.0f;
        if (ready && nSeries > 1) { // right-aligned legend in the title row
            for (size_t si = nSeries; si-- > 0;) {
                std::string nm = truncateText(canvas, (*series->arrVal)[si].getPropString("name"), 0.32f, 60.0f);
                float nw = canvas.measureTextWidth(nm, 0.32f);
                legendX -= nw;
                canvas.drawText(legendX, y + 5.0f, 0.32f, theme_.textSecondary, nm, baseDepth + 0.5f);
                legendX -= 9.0f;
                canvas.drawRect(legendX, y + 7.0f, 6.0f, 6.0f, theme_.chartColors[si % 6], baseDepth + 0.5f);
                legendX -= 6.0f;
            }
        }
        if (!title.empty()) {
            canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary,
                            truncateText(canvas, title, 0.42f, legendX - x - 10.0f), baseDepth + 0.5f);
        }
        if (!ready) {
            canvas.drawText(x + 8.0f, y + 48.0f, 0.40f, theme_.textMuted, "Streaming chart data...", baseDepth);
            return h;
        }

        auto valueAt = [&](size_t si, size_t i) -> double {
            const openui::Value* vals = (*series->arrVal)[si].getProp("values");
            if (!vals || !vals->isArray() || !vals->arrVal || i >= vals->arrVal->size()) return 0.0;
            return std::max(0.0, (*vals->arrVal)[i].toNumber());
        };
        double maxVal = 1e-9;
        for (size_t i = 0; i < nLabels; ++i) {
            double sum = 0.0;
            for (size_t si = 0; si < nSeries; ++si) {
                double v = valueAt(si, i);
                sum += v;
                if (!stacked) maxVal = std::max(maxVal, v);
            }
            if (stacked) maxVal = std::max(maxVal, sum);
        }

        if (horizontal) {
            float labelW = std::min(maxW * 0.34f, 110.0f);
            float plotX = x + 8.0f + labelW;
            float plotW = maxW - labelW - 52.0f;
            for (size_t i = 0; i < nLabels; ++i) {
                float ry = y + headH + rowH * static_cast<float>(i);
                canvas.drawText(x + 7.0f, ry + 2.0f, 0.34f, theme_.textSecondary,
                                truncateText(canvas, (*labels->arrVal)[i].toDisplayString(), 0.34f, labelW - 4.0f), baseDepth);
                float bx = plotX;
                float barH = stacked ? 10.0f : std::max(3.0f, 10.0f / static_cast<float>(nSeries));
                double total = 0.0;
                for (size_t si = 0; si < nSeries; ++si) {
                    double v = valueAt(si, i);
                    total += v;
                    float bw = std::max(2.0f, static_cast<float>(v / maxVal) * plotW);
                    float by = stacked ? ry + 2.0f : ry + 2.0f + barH * static_cast<float>(si);
                    float depth = cd * (0.5f + 0.5f * static_cast<float>(v / maxVal));
                    canvas.drawRect(bx, by, bw, barH - (stacked ? 0.0f : 1.0f), theme_.chartColors[si % 6], depth);
                    if (stacked) bx += bw;
                }
                std::string vs = openui::jsNumberToString(std::round((stacked ? total : valueAt(0, i)) * 10.0) / 10.0);
                float endX = stacked ? bx : plotX + static_cast<float>(valueAt(0, i) / maxVal) * plotW;
                canvas.drawText(endX + 4.0f, ry + 2.0f, 0.32f, theme_.textPrimary, vs, baseDepth + 0.5f);
            }
            return h;
        }

        float plotX = x + 10.0f;
        float plotY = y + headH + 6.0f;
        float plotW = maxW - 20.0f;
        float plotH = h - (plotY - y) - 20.0f;
        for (int g = 0; g <= 2; ++g) {
            float gy = plotY + plotH * (static_cast<float>(g) / 2.0f);
            canvas.drawLine(plotX, gy, plotX + plotW, gy, 1.0f, theme_.border.withAlpha(110), baseDepth);
        }
        float groupW = plotW / static_cast<float>(nLabels);
        float barW = stacked ? std::max(4.0f, groupW - 6.0f)
                             : std::max(4.0f, (groupW - 6.0f) / static_cast<float>(nSeries));
        for (size_t i = 0; i < nLabels; ++i) {
            float gx = plotX + static_cast<float>(i) * groupW + 3.0f;
            float stackTop = plotY + plotH;
            for (size_t si = 0; si < nSeries; ++si) {
                double v = valueAt(si, i);
                float bh = std::max(stacked ? 0.0f : 2.0f, static_cast<float>(v / maxVal) * plotH);
                float bx = stacked ? gx : gx + static_cast<float>(si) * barW;
                float by = stacked ? stackTop - bh : plotY + plotH - bh;
                float barDepth = cd * (0.5f + 0.5f * (bh / plotH));
                canvas.drawRect(bx, by, std::max(3.0f, barW - 2.0f), bh, theme_.chartColors[si % 6], barDepth);
                if (stacked) stackTop -= bh;
            }
            std::string lbl = (*labels->arrVal)[i].toDisplayString();
            canvas.drawText(gx, plotY + plotH + 4.0f, 0.34f, theme_.textSecondary,
                            truncateText(canvas, lbl, 0.34f, groupW - 2.0f), baseDepth);
        }
        return h;
    }

    // --- LineChart (Stereoscopic 3D depth polyline!) ---
    if (t == "LineChart") {
        std::string title = node.getPropString("title");
        const openui::Value* labels = node.getProp("labels");
        const openui::Value* series = node.getProp("series");
        float h = 112.0f;
        float cd = isTopScreen ? theme_.depthChart : 0.0f;

        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        if (!title.empty()) {
            canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary, title, baseDepth + 0.5f);
        }

        if (!labels || !labels->isArray() || !labels->arrVal || labels->arrVal->size() < 2 ||
            !series || !series->isArray() || !series->arrVal || series->arrVal->empty()) {
            canvas.drawText(x + 8.0f, y + 48.0f, 0.40f, theme_.textMuted, "Streaming line data...", baseDepth);
            return h;
        }

        double maxVal = 1.0;
        for (const auto& s : *series->arrVal) {
            const openui::Value* vals = s.getProp("values");
            if (vals && vals->isArray() && vals->arrVal) {
                for (const auto& v : *vals->arrVal) maxVal = std::max(maxVal, v.toNumber());
            }
        }

        float plotX = x + 12.0f;
        float plotY = y + (title.empty() ? 14.0f : 22.0f);
        float plotW = maxW - 24.0f;
        float plotH = h - (plotY - y) - 20.0f;

        for (int g = 0; g <= 2; ++g) {
            float gy = plotY + plotH * (static_cast<float>(g) / 2.0f);
            canvas.drawLine(plotX, gy, plotX + plotW, gy, 1.0f, theme_.border.withAlpha(110), baseDepth);
        }

        size_t n = labels->arrVal->size();
        for (size_t si = 0; si < series->arrVal->size(); ++si) {
            const openui::Value* vals = (*series->arrVal)[si].getProp("values");
            if (!vals || !vals->isArray() || !vals->arrVal) continue;
            Color col = theme_.chartColors[si % 6];
            float lineDepth = cd + static_cast<float>(si) * 0.6f;
            if (node.getPropBool("area")) {
                float baseY = plotY + plotH;
                for (size_t i = 1; i < std::min(n, vals->arrVal->size()); ++i) {
                    float x0 = plotX + (static_cast<float>(i - 1) / static_cast<float>(n - 1)) * plotW;
                    float x1 = plotX + (static_cast<float>(i) / static_cast<float>(n - 1)) * plotW;
                    float y0 = plotY + plotH - static_cast<float>((*vals->arrVal)[i - 1].toNumber() / maxVal) * plotH;
                    float y1 = plotY + plotH - static_cast<float>((*vals->arrVal)[i].toNumber() / maxVal) * plotH;
                    Color fill = col.withAlpha(70);
                    canvas.drawTriangle(x0, y0, x1, y1, x1, baseY, fill, lineDepth - 0.5f);
                    canvas.drawTriangle(x0, y0, x1, baseY, x0, baseY, fill, lineDepth - 0.5f);
                }
            }

            for (size_t i = 0; i < std::min(n, vals->arrVal->size()); ++i) {
                float px = plotX + (static_cast<float>(i) / static_cast<float>(n - 1)) * plotW;
                float py = plotY + plotH - static_cast<float>((*vals->arrVal)[i].toNumber() / maxVal) * plotH;
                if (i > 0) {
                    float prevX = plotX + (static_cast<float>(i - 1) / static_cast<float>(n - 1)) * plotW;
                    float prevY = plotY + plotH - static_cast<float>((*vals->arrVal)[i - 1].toNumber() / maxVal) * plotH;
                    canvas.drawLine(prevX, prevY, px, py, 2.0f, col, lineDepth);
                }
                canvas.drawCircle(px, py, 2.5f, col, lineDepth + 0.5f);
            }
        }

        size_t labelStep = std::max<size_t>(1, (n + 6) / 7); // at most ~7 x-axis labels
        for (size_t i = 0; i < n; i += labelStep) {
            float px = plotX + (static_cast<float>(i) / static_cast<float>(n - 1)) * plotW;
            std::string lbl = truncateText(canvas, (*labels->arrVal)[i].toDisplayString(), 0.34f,
                                           plotW / static_cast<float>((n + labelStep - 1) / labelStep));
            canvas.drawText(px - 6.0f, plotY + plotH + 4.0f, 0.34f, theme_.textSecondary, lbl, baseDepth);
        }
        return h;
    }

    // --- PieChart (pie / donut floating in 3D, or a single stacked bar) ---
    if (t == "PieChart") {
        std::string title = node.getPropString("title");
        std::string variant = node.getPropString("variant");
        const openui::Value* slices = node.getProp("slices");
        size_t nSlices = (slices && slices->isArray() && slices->arrVal) ? slices->arrVal->size() : 0;
        float cd = isTopScreen ? theme_.depthChart : 0.0f;
        float headH = title.empty() ? 8.0f : 22.0f;

        double total = 0.0;
        for (size_t i = 0; i < nSlices; ++i) total += std::max(0.0, (*slices->arrVal)[i].getPropNumber("value", 0.0));
        if (total <= 0.0) total = 1.0;
        auto legendText = [&](size_t i, double v) {
            char lbuf[96];
            std::snprintf(lbuf, sizeof(lbuf), "%s (%d%%)",
                          (*slices->arrVal)[i].getPropString("label").c_str(),
                          static_cast<int>(std::round((v / total) * 100.0)));
            return std::string(lbuf);
        };

        if (variant == "bar") {
            size_t rows = (nSlices + 1) / 2;
            float h = headH + 16.0f + 6.0f + static_cast<float>(rows) * 13.0f + 6.0f;
            canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
            canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
            if (!title.empty()) canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary, title, baseDepth + 0.5f);
            float bx = x + 8.0f, bw = maxW - 16.0f, by = y + headH;
            for (size_t i = 0; i < nSlices; ++i) {
                double v = std::max(0.0, (*slices->arrVal)[i].getPropNumber("value", 0.0));
                float w = static_cast<float>(v / total) * bw;
                canvas.drawRect(bx, by, w, 14.0f, theme_.chartColors[i % 6], cd);
                bx += w;
                float lx = x + 8.0f + (i % 2) * (maxW * 0.5f);
                float ly = by + 20.0f + static_cast<float>(i / 2) * 13.0f;
                canvas.drawRect(lx, ly + 2.0f, 7.0f, 7.0f, theme_.chartColors[i % 6], baseDepth + 0.5f);
                canvas.drawText(lx + 11.0f, ly, 0.34f, theme_.textPrimary,
                                truncateText(canvas, legendText(i, v), 0.34f, maxW * 0.5f - 24.0f), baseDepth + 0.5f);
            }
            return h;
        }

        if (variant == "radial") { // concentric arcs, longest value sweeps 270 degrees
            float h = std::max(96.0f, headH + static_cast<float>(nSlices) * 14.0f + 6.0f);
            canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
            canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
            if (!title.empty()) canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary, title, baseDepth + 0.5f);
            if (nSlices == 0) return h;
            double maxV = 1e-9;
            for (size_t i = 0; i < nSlices; ++i) maxV = std::max(maxV, (*slices->arrVal)[i].getPropNumber("value", 0.0));
            float cx = x + 48.0f;
            float cy = y + std::max(54.0f, h * 0.5f + 4.0f);
            float outer = 38.0f;
            float ring = std::min(8.0f, (outer - 8.0f) / static_cast<float>(nSlices));
            auto arc = [&](float rIn, float rOut, float a0, float a1, Color col, float d) {
                int steps = std::max(2, static_cast<int>(std::ceil((a1 - a0) / 0.12f)));
                float st = (a1 - a0) / static_cast<float>(steps);
                for (int k = 0; k < steps; ++k) {
                    float b0 = a0 + st * static_cast<float>(k), b1 = b0 + st;
                    float ix0 = cx + std::cos(b0) * rIn, iy0 = cy + std::sin(b0) * rIn;
                    float ox0 = cx + std::cos(b0) * rOut, oy0 = cy + std::sin(b0) * rOut;
                    float ix1 = cx + std::cos(b1) * rIn, iy1 = cy + std::sin(b1) * rIn;
                    float ox1 = cx + std::cos(b1) * rOut, oy1 = cy + std::sin(b1) * rOut;
                    canvas.drawTriangle(ix0, iy0, ox0, oy0, ox1, oy1, col, d);
                    canvas.drawTriangle(ix0, iy0, ox1, oy1, ix1, iy1, col, d);
                }
            };
            float legY = y + headH;
            for (size_t i = 0; i < nSlices; ++i) {
                double v = std::max(0.0, (*slices->arrVal)[i].getPropNumber("value", 0.0));
                Color col = theme_.chartColors[i % 6];
                float rOut = outer - static_cast<float>(i) * ring;
                float rIn = rOut - ring + 2.0f;
                float start = -PI_F * 0.5f;
                arc(rIn, rOut, start, start + PI_F * 1.5f, theme_.surfaceAlt, baseDepth + 0.2f);
                float sweep = static_cast<float>(v / maxV) * PI_F * 1.5f;
                if (sweep > 0.01f) arc(rIn, rOut, start, start + sweep, col, cd + static_cast<float>(i) * 0.3f);
                char vbuf[96];
                std::snprintf(vbuf, sizeof(vbuf), "%s (%g)",
                              (*slices->arrVal)[i].getPropString("label").c_str(), v);
                float lx = x + 98.0f;
                canvas.drawRect(lx, legY + 2.0f, 7.0f, 7.0f, col, baseDepth + 0.5f);
                canvas.drawText(lx + 11.0f, legY, 0.38f, theme_.textPrimary,
                                truncateText(canvas, vbuf, 0.38f, maxW - 114.0f), baseDepth + 0.5f);
                legY += 14.0f;
            }
            return h;
        }

        float h = std::max(104.0f, headH + static_cast<float>(nSlices) * 14.0f + 6.0f);
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        if (!title.empty()) canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary, title, baseDepth + 0.5f);
        if (nSlices == 0) return h;

        float cx = x + 48.0f;
        float cy = y + std::max(58.0f, h * 0.5f + 4.0f);
        float r = 34.0f;
        float angle = -PI_F * 0.5f;
        float legY = y + headH;
        for (size_t i = 0; i < nSlices; ++i) {
            double v = std::max(0.0, (*slices->arrVal)[i].getPropNumber("value", 0.0));
            float span = static_cast<float>(v / total) * 2.0f * PI_F;
            Color col = theme_.chartColors[i % 6];
            canvas.drawPieSlice(cx, cy, r, angle, angle + span, col, cd);
            angle += span;
            float lx = x + 98.0f;
            canvas.drawRect(lx, legY + 2.0f, 7.0f, 7.0f, col, baseDepth + 0.5f);
            canvas.drawText(lx + 11.0f, legY, 0.38f, theme_.textPrimary,
                            truncateText(canvas, legendText(i, v), 0.38f, maxW - 114.0f), baseDepth + 0.5f);
            legY += 14.0f;
        }
        if (variant != "pie") canvas.drawCircle(cx, cy, 13.0f, theme_.surface, cd + 0.3f);
        return h;
    }

    // --- RadarChart (one spoke per label, one filled polygon per series) ---
    if (t == "RadarChart") {
        std::string title = node.getPropString("title");
        const openui::Value* labels = node.getProp("labels");
        const openui::Value* series = node.getProp("series");
        float h = 128.0f;
        float cd = isTopScreen ? theme_.depthChart : 0.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surface, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        if (!title.empty()) {
            canvas.drawText(x + 7.0f, y + 4.0f, 0.42f, theme_.textPrimary,
                            truncateText(canvas, title, 0.42f, maxW * 0.6f), baseDepth + 0.5f);
        }
        size_t nAxes = (labels && labels->isArray() && labels->arrVal) ? labels->arrVal->size() : 0;
        size_t nSeries = (series && series->isArray() && series->arrVal) ? series->arrVal->size() : 0;
        if (nAxes < 3 || nSeries == 0) {
            canvas.drawText(x + 8.0f, y + 52.0f, 0.40f, theme_.textMuted, "Streaming radar data...", baseDepth);
            return h;
        }

        auto valueAt = [&](size_t si, size_t i) -> double {
            const openui::Value* vals = (*series->arrVal)[si].getProp("values");
            if (!vals || !vals->isArray() || !vals->arrVal || i >= vals->arrVal->size()) return 0.0;
            return std::max(0.0, (*vals->arrVal)[i].toNumber());
        };
        double maxVal = 1e-9;
        for (size_t si = 0; si < nSeries; ++si)
            for (size_t i = 0; i < nAxes; ++i) maxVal = std::max(maxVal, valueAt(si, i));

        float headH = title.empty() ? 6.0f : 18.0f;
        float r = (h - headH - 24.0f) * 0.5f;
        float cx = x + maxW * 0.5f;
        float cy = y + headH + 12.0f + r;
        auto pointAt = [&](size_t i, float radius) {
            float a = -PI_F * 0.5f + 2.0f * PI_F * static_cast<float>(i) / static_cast<float>(nAxes);
            return std::pair<float, float>{cx + std::cos(a) * radius, cy + std::sin(a) * radius};
        };

        // Grid rings and spokes
        for (int ring = 1; ring <= 3; ++ring) {
            float rr = r * static_cast<float>(ring) / 3.0f;
            for (size_t i = 0; i < nAxes; ++i) {
                auto p0 = pointAt(i, rr);
                auto p1 = pointAt((i + 1) % nAxes, rr);
                canvas.drawLine(p0.first, p0.second, p1.first, p1.second, 1.0f, theme_.border.withAlpha(140), baseDepth);
            }
        }
        for (size_t i = 0; i < nAxes; ++i) {
            auto p = pointAt(i, r);
            canvas.drawLine(cx, cy, p.first, p.second, 1.0f, theme_.border.withAlpha(110), baseDepth);
            auto lp = pointAt(i, r + 7.0f);
            std::string lbl = truncateText(canvas, (*labels->arrVal)[i].toDisplayString(), 0.32f, maxW * 0.3f);
            float lw = canvas.measureTextWidth(lbl, 0.32f);
            float lh = canvas.measureTextHeight(0.32f);
            float dx = lp.first - cx;
            float lx = (dx > 4.0f) ? lp.first : (dx < -4.0f) ? lp.first - lw : lp.first - lw * 0.5f;
            canvas.drawText(lx, lp.second - lh * 0.5f, 0.32f, theme_.textSecondary, lbl, baseDepth + 0.5f);
        }

        // Series polygons, each one a little closer to the viewer in 3D
        for (size_t si = 0; si < nSeries; ++si) {
            Color col = theme_.chartColors[si % 6];
            float d = cd + static_cast<float>(si) * 0.6f;
            for (size_t i = 0; i < nAxes; ++i) {
                size_t j = (i + 1) % nAxes;
                auto p0 = pointAt(i, r * static_cast<float>(valueAt(si, i) / maxVal));
                auto p1 = pointAt(j, r * static_cast<float>(valueAt(si, j) / maxVal));
                canvas.drawTriangle(cx, cy, p0.first, p0.second, p1.first, p1.second, col.withAlpha(60), d - 0.3f);
                canvas.drawLine(p0.first, p0.second, p1.first, p1.second, 1.5f, col, d);
                canvas.drawCircle(p0.first, p0.second, 2.0f, col, d + 0.3f);
            }
        }

        if (nSeries > 1) { // legend down the right edge
            float ly = y + 6.0f;
            for (size_t si = 0; si < nSeries; ++si) {
                std::string nm = truncateText(canvas, (*series->arrVal)[si].getPropString("name"), 0.32f, 70.0f);
                float nw = canvas.measureTextWidth(nm, 0.32f);
                canvas.drawRect(x + maxW - nw - 18.0f, ly + 2.0f, 6.0f, 6.0f, theme_.chartColors[si % 6], baseDepth + 0.5f);
                canvas.drawText(x + maxW - nw - 8.0f, ly, 0.32f, theme_.textSecondary, nm, baseDepth + 0.5f);
                ly += 11.0f;
            }
        }
        return h;
    }

    return std::nullopt;
}

} // namespace openui3ds

// Layout containers: DualScreen, Stack, Card, ListBlock, ListItem/Row, Tabs, Accordion, Carousel, and the card
// blocks (CardGrid of CardItems: Snippet, Overview, Context, Composite and Visual cards).
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

using namespace detail;

bool Renderer::cardItemHasControls(const openui::Value& item) const {
    const openui::Value* act = item.getProp("action");
    const openui::Value* button = item.getProp("button");
    return (act && act->isAction() && act->actVal && !act->actVal->actions.empty()) ||
           (button && button->isComponent());
}

// Top screen: the card itself. Touchscreen: a tappable row when the block has an action,
// and the footer button.
float Renderer::renderCardItem(Canvas& canvas, openui::Session& session, const openui::Value& item,
                               float x, float y, float w, float minH, float depth,
                               const std::string& enclosingForm, bool collectHits, bool isTopScreen) {
    const openui::Value* act = item.getProp("action");
    bool hasAction = act && act->isAction() && act->actVal && !act->actVal->actions.empty();
    const openui::Value* button = item.getProp("button");
    std::string title = item.getPropString("title", "Card");

    if (!isTopScreen) {
        float cy = y;
        if (hasAction) {
            float h = 24.0f;
            canvas.drawRoundedRect(x, cy, w, h, 4.0f, theme_.surface, depth);
            canvas.drawRectOutline(x, cy, w, h, 1.0f, theme_.border, depth);
            canvas.drawText(x + 7.0f, cy + 6.0f, 0.42f, theme_.textPrimary, truncateText(canvas, title, 0.42f, w - 30.0f), depth + 0.5f);
            drawIcon(canvas, "chevron-right", "", x + w - 12.0f, cy + h * 0.5f, 10.0f, theme_.info, depth + 0.5f);
            if (collectHits) {
                InteractiveWidget wd;
                wd.kind = InteractiveWidget::Kind::ListItem;
                wd.bounds = {x, cy, w, h};
                wd.label = title;
                wd.formName = enclosingForm;
                wd.actions = *act->actVal;
                widgets_.push_back(std::move(wd));
            }
            cy += h + 4.0f;
        }
        if (button && button->isComponent()) {
            if (!hasAction) {
                canvas.drawText(x, cy, 0.36f, theme_.textSecondary, truncateText(canvas, title, 0.36f, w), depth);
                cy += 12.0f;
            }
            cy += renderNode(canvas, session, *button, x, cy, w, depth, enclosingForm, collectHits, false, true) + 4.0f;
        }
        return std::max(0.0f, cy - y - 4.0f);
    }

    std::string kind = item.getPropString("kind");
    std::string src = item.getPropString("src");
    const openui::Value* parts = item.getProp("parts");
    const openui::Value* tag = item.getProp("tag");
    const openui::Value* price = item.getProp("price");
    const float pad = 6.0f, innerW = w - pad * 2.0f, d = depth + 0.5f;
    auto part = [&](Canvas& cv, const openui::Value& p, float px, float py, float pw) {
        return renderNode(cv, session, p, px, py, pw, d, enclosingForm, false, true, false);
    };
    auto body = [&](Canvas& cv) -> float {
        float cy = y + pad;
        if (!src.empty()) { // full-bleed image across the top, the tag floating on it
            float bh = (kind == "visual") ? std::min(innerW * 0.75f, 84.0f) : std::min(innerW * 0.45f, 54.0f);
            drawImageFit(cv, src, x + 1.0f, y + 1.0f, w - 2.0f, bh, d);
            if (tag) part(cv, *tag, x + pad, y + pad, innerW);
            cy = y + bh + 6.0f;
        } else if (tag) {
            cy += part(cv, *tag, x + pad, cy, innerW) + 4.0f;
        }
        if (parts && parts->isArray() && parts->arrVal) {
            const auto& ps = *parts->arrVal;
            if (kind == "snippet" && !ps.empty()) { // label left, value right
                float lw = innerW * 0.62f;
                float h = part(cv, ps[0], x + pad, cy, lw);
                if (ps.size() > 1) h = std::max(h, part(cv, ps[1], x + pad + lw + 4.0f, cy, innerW - lw - 4.0f));
                cy += h + 4.0f;
            } else {
                for (const auto& p : ps) {
                    float h = part(cv, p, x + pad, cy, innerW);
                    if (h > 0.0f) cy += h + 4.0f;
                }
            }
        }
        if (price || (button && button->isComponent())) { // footer: price left, button (tapped below) right
            float fh = 0.0f, bw = 0.0f;
            if (button && button->isComponent()) {
                std::string label = button->getPropString("label");
                bw = std::min(innerW * 0.5f, cv.measureTextWidth(label, 0.38f) + 16.0f);
                fh = 18.0f;
                cv.drawRoundedRect(x + pad + innerW - bw, cy, bw, fh, 4.0f, theme_.primary, d);
                cv.drawText(x + pad + innerW - bw + 8.0f, cy + 4.0f, 0.38f, theme_.textPrimary,
                            truncateText(cv, label, 0.38f, bw - 12.0f), d + 0.3f);
            }
            if (price) fh = std::max(fh, part(cv, *price, x + pad, cy, innerW - bw - 4.0f));
            cy += fh + 4.0f;
        }
        return cy - 4.0f + pad - y;
    };

    MeasureCanvas dry(canvas);
    int savedNodes = metrics_.nodeCount;
    float h = std::max(minH, body(dry));
    metrics_.nodeCount = savedNodes;
    bool tint = (item.getPropString("tint") == "gray");
    canvas.drawRoundedRect(x, y, w, h, 5.0f, tint ? theme_.surfaceAlt : theme_.surface, depth);
    canvas.drawRectOutline(x, y, w, h, 1.0f, hasAction ? theme_.info.withAlpha(150) : theme_.border, depth);
    body(canvas);
    return h;
}

std::optional<float> Renderer::renderLayoutNode(Canvas& canvas, [[maybe_unused]] openui::Session& session, const openui::Value& node,
        float x, float y, float maxW, float baseDepth,
        [[maybe_unused]] const std::string& enclosingForm, [[maybe_unused]] bool collectHits,
        [[maybe_unused]] bool isTopScreen, [[maybe_unused]] bool insideExplicitBranch) {
    const auto& c = *node.compVal;
    const std::string& t = c.type;
    (void)c;

    // --- Explicit DualScreen(top, bottom) ---
    if (t == "DualScreen") {
        const openui::Value* branch = node.getProp(isTopScreen ? "top" : "bottom");
        if (!branch || !branch->isArray() || !branch->arrVal) return 0.0f;
        float cy = y;
        for (const auto& child : *branch->arrVal) {
            float h = renderNode(canvas, session, child, x, cy, maxW, baseDepth,
                                 enclosingForm, collectHits, isTopScreen, true);
            if (h > 0.0f) cy += h + 6.0f;
        }
        return std::max(0.0f, cy - y - 6.0f);
    }

    // --- Stack ---
    if (t == "Stack") {
        const openui::Value* ch = node.getProp("children");
        if (!ch || !ch->isArray() || !ch->arrVal || ch->arrVal->empty()) return 0.0f;

        std::vector<const openui::Value*> visible;
        for (const auto& child : *ch->arrVal) {
            if (hasContentForScreen(child, session, isTopScreen, insideExplicitBranch)) {
                visible.push_back(&child);
            }
        }
        if (visible.empty()) return 0.0f;

        bool isRow = (node.getPropString("direction") == "row");
        float gap = static_cast<float>(node.getPropNumber("gap", 6.0));
        if (isRow) {
            float itemW = (maxW - gap * static_cast<float>(visible.size() - 1)) / static_cast<float>(visible.size());
            float maxH = 0.0f;
            float cx = x;
            for (const auto* child : visible) {
                float h = renderNode(canvas, session, *child, cx, y, itemW, baseDepth,
                                     enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
                maxH = std::max(maxH, h);
                cx += itemW + gap;
            }
            return maxH;
        } else {
            float cy = y;
            for (const auto* child : visible) {
                float h = renderNode(canvas, session, *child, x, cy, maxW, baseDepth,
                                     enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
                if (h > 0.0f) cy += h + gap;
            }
            return std::max(0.0f, cy - y - gap);
        }
    }

    // --- Carousel: one slide at a time on the top screen, arrows and dots on the touchscreen ---
    if (t == "Carousel") {
        const openui::Value* slides = node.getProp("slides");
        if (!slides || !slides->isArray() || !slides->arrVal || slides->arrVal->empty()) return 0.0f;
        size_t count = slides->arrVal->size();
        size_t idx = resolveCarouselIndex(node);
        const openui::Value& slide = (*slides->arrVal)[idx];
        std::string key = "carousel:" + c.statementId;
        bool sunk = (node.getPropString("variant") == "sunk");

        if (isTopScreen) {
            float pad = 8.0f, dotsH = 14.0f;
            float innerW = maxW - pad * 2.0f;
            float slideH = measureNodeHeight(canvas, session, slide, innerW, enclosingForm, true, false);
            float h = slideH + pad * 2.0f + dotsH;
            canvas.drawRoundedRect(x, y, maxW, h, 6.0f, sunk ? theme_.bgTop : theme_.surface, baseDepth);
            canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
            renderNode(canvas, session, slide, x + pad, y + pad, innerW, baseDepth + 0.5f,
                       enclosingForm, false, true, false);
            float dy = y + h - dotsH * 0.5f - 2.0f;
            float dotsW = static_cast<float>(count) * 10.0f;
            float dx = x + (maxW - dotsW) * 0.5f + 5.0f;
            for (size_t i = 0; i < count; ++i) {
                bool on = (i == idx);
                canvas.drawCircle(dx + static_cast<float>(i) * 10.0f, dy, on ? 3.0f : 2.0f,
                                  on ? theme_.info : theme_.border, baseDepth + 0.5f);
            }
            return h;
        }

        // Bottom: [<]  2 / 5  [>]  then the slide's own controls, if any
        float h = 24.0f;
        float bw = 44.0f;
        auto navButton = [&](float bx, int delta) {
            bool left = delta < 0;
            canvas.drawRoundedRect(bx, y, bw, h, 5.0f, theme_.surfaceAlt, baseDepth);
            float cx = bx + bw * 0.5f, cy = y + h * 0.5f;
            if (left) canvas.drawTriangle(cx + 4.0f, cy - 6.0f, cx + 4.0f, cy + 6.0f, cx - 5.0f, cy, theme_.textPrimary, baseDepth + 0.3f);
            else canvas.drawTriangle(cx - 4.0f, cy - 6.0f, cx - 4.0f, cy + 6.0f, cx + 5.0f, cy, theme_.textPrimary, baseDepth + 0.3f);
            if (collectHits) {
                InteractiveWidget w;
                w.kind = InteractiveWidget::Kind::CarouselNav;
                w.bounds = {bx, y, bw, h};
                w.id = key;
                w.label = left ? "Previous slide" : "Next slide";
                w.extraData = openui::Value::makeObject({{"delta", openui::Value::makeNumber(delta)},
                                                         {"count", openui::Value::makeNumber(static_cast<double>(count))}});
                widgets_.push_back(std::move(w));
            }
        };
        navButton(x, -1);
        navButton(x + maxW - bw, 1);
        std::string pos = "Slide " + std::to_string(idx + 1) + " of " + std::to_string(count);
        float pw = canvas.measureTextWidth(pos, 0.40f);
        canvas.drawText(x + (maxW - pw) * 0.5f, y + 2.0f, 0.40f, theme_.textSecondary, pos, baseDepth);
        float dotsW = static_cast<float>(count) * 10.0f;
        float dx = x + (maxW - dotsW) * 0.5f + 5.0f;
        for (size_t i = 0; i < count; ++i) {
            bool on = (i == idx);
            canvas.drawCircle(dx + static_cast<float>(i) * 10.0f, y + 18.0f, on ? 3.0f : 2.0f, on ? theme_.info : theme_.border, baseDepth);
        }
        float cy = y + h;
        if (hasContentForScreen(slide, session, false, false)) {
            cy += 6.0f;
            cy += renderNode(canvas, session, slide, x, cy, maxW, baseDepth, enclosingForm, collectHits, false, false);
        }
        return cy - y;
    }

    // --- CardItem on its own (a Carousel slide) ---
    if (t == "CardItem") {
        return renderCardItem(canvas, session, node, x, y, maxW, 0.0f, baseDepth, enclosingForm, collectHits, isTopScreen);
    }

    // --- CardGrid: card block items in rows of equal height; their controls listed on the touchscreen ---
    if (t == "CardGrid") {
        const openui::Value* items = node.getProp("items");
        if (!items || !items->isArray() || !items->arrVal || items->arrVal->empty()) return 0.0f;
        const auto& list = *items->arrVal;
        float gap = static_cast<float>(node.getPropNumber("gap", 6.0));
        float cy = y;
        if (!isTopScreen) {
            for (const auto& it : list) {
                if (!cardItemHasControls(it)) continue;
                cy += renderCardItem(canvas, session, it, x, cy, maxW, 0.0f, baseDepth, enclosingForm, collectHits, false) + 6.0f;
            }
            return std::max(0.0f, cy - y - 6.0f);
        }
        size_t cols = static_cast<size_t>(std::clamp(node.getPropNumber("columns", 2.0), 1.0, 4.0));
        float colW = (maxW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        for (size_t r = 0; r < list.size(); r += cols) {
            size_t end = std::min(list.size(), r + cols);
            float rowH = 0.0f;
            MeasureCanvas dry(canvas);
            for (size_t i = r; i < end; ++i) {
                rowH = std::max(rowH, renderCardItem(dry, session, list[i], 0.0f, 0.0f, colW, 0.0f, baseDepth, enclosingForm, false, true));
            }
            for (size_t i = r; i < end; ++i) {
                float cx = x + static_cast<float>(i - r) * (colW + gap);
                renderCardItem(canvas, session, list[i], cx, cy, colW, rowH, baseDepth, enclosingForm, false, true);
            }
            cy += rowH + gap;
        }
        return cy - y - gap;
    }

    // --- Card ---
    if (t == "Card") {
        std::string title = node.getPropString("title");
        std::string subtitle = node.getPropString("subtitle");
        std::string variant = node.getPropString("variant", "default");
        const openui::Value* ch = node.getProp("children");
        bool clear = (variant == "clear");
        float cardDepth = (variant == "elevated") ? theme_.depthElevated : baseDepth;
        float pad = clear ? 0.0f : 7.0f;
        float innerW = maxW - pad * 2.0f;

        std::vector<const openui::Value*> visible;
        if (ch && ch->isArray() && ch->arrVal) {
            for (const auto& child : *ch->arrVal) {
                if (hasContentForScreen(child, session, isTopScreen, insideExplicitBranch)) {
                    visible.push_back(&child);
                }
            }
        }
        if (visible.empty() && !insideExplicitBranch && routingMode_ == RoutingMode::SmartDualScreen) return 0.0f;

        auto titleLines = title.empty() ? std::vector<std::string>{} : wrapText(canvas, title, 0.50f, innerW);
        auto subLines = subtitle.empty() ? std::vector<std::string>{} : wrapText(canvas, subtitle, 0.38f, innerW);
        float titleLh = canvas.measureTextHeight(0.50f) + 2.0f;
        float subLh = canvas.measureTextHeight(0.38f) + 2.0f;
        float headH = static_cast<float>(titleLines.size()) * titleLh + static_cast<float>(subLines.size()) * subLh;
        if (headH > 0.0f) headH += 4.0f;

        float innerH = headH;
        for (size_t i = 0; i < visible.size(); ++i) {
            if (i > 0) innerH += 6.0f;
            innerH += measureNodeHeight(canvas, session, *visible[i], innerW, enclosingForm, isTopScreen, insideExplicitBranch);
        }
        float totalH = std::max(clear ? 0.0f : 28.0f, innerH + pad * 2.0f);

        if (!clear) {
            Color bg = (variant == "accent") ? Color{30, 44, 72, 255}
                     : (variant == "sunk") ? theme_.bgTop : theme_.surface;
            Color brd = (variant == "accent") ? theme_.primary : theme_.border;
            canvas.drawRoundedRect(x, y, maxW, totalH, 5.0f, bg, cardDepth);
            canvas.drawRectOutline(x, y, maxW, totalH, 1.0f, brd, cardDepth);
        }

        float cy = y + pad;
        for (const auto& tl : titleLines) {
            canvas.drawText(x + pad, cy, 0.50f, theme_.textPrimary, tl, cardDepth + 0.5f);
            cy += titleLh;
        }
        for (const auto& sl : subLines) {
            canvas.drawText(x + pad, cy, 0.38f, theme_.textSecondary, sl, cardDepth + 0.5f);
            cy += subLh;
        }
        if (headH > 0.0f) cy += 4.0f;
        for (const auto* child : visible) {
            float h = renderNode(canvas, session, *child, x + pad, cy, innerW,
                                 cardDepth + 0.5f, enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
            if (h > 0.0f) cy += h + 6.0f;
        }
        return std::max(totalH, (cy - y) + pad);
    }

    // --- ListBlock ---
    if (t == "ListBlock") {
        std::string title = node.getPropString("title");
        const openui::Value* items = node.getProp("items");
        float cy = y;
        if (!title.empty()) {
            canvas.drawText(x, cy, 0.44f, theme_.textSecondary, title, baseDepth);
            cy += 15.0f;
        }
        bool numbered = node.getPropBool("numbered");
        if (items && items->isArray() && items->arrVal) {
            int num = 0;
            for (const auto& item : *items->arrVal) {
                const openui::Value* drawn = &item;
                openui::Value prefixed;
                if (numbered && item.isComponent() && item.compVal && item.compVal->type == "ListItem") {
                    ++num;
                    openui::ComponentInstance ci = *item.compVal;
                    for (auto& kv : ci.props) {
                        if (kv.first == "title") kv.second = openui::Value::makeString(std::to_string(num) + ". " + kv.second.toDisplayString());
                    }
                    prefixed = openui::Value::makeComponent(std::move(ci));
                    drawn = &prefixed;
                }
                float h = renderNode(canvas, session, *drawn, x, cy, maxW, baseDepth,
                                     enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
                if (h > 0.0f) cy += h + 4.0f;
            }
        }
        return cy - y;
    }

    // --- ListItem / Row (word-wrapped!) ---
    if (t == "ListItem" || t == "Row") {
        std::string title = node.getPropString("title");
        std::string sub = node.getPropString("subtitle");
        const openui::Value* trailing = node.getProp(t == "Row" ? "badge" : "trailing");
        const openui::Value* act = node.getProp("action");

        float textW = (trailing && !trailing->isNull()) ? std::max(80.0f, maxW - 80.0f) : (maxW - 14.0f);
        auto tLines = wrapText(canvas, title, 0.42f, textW);
        auto sLines = sub.empty() ? std::vector<std::string>{} : wrapText(canvas, sub, 0.36f, textW);
        float tlh = canvas.measureTextHeight(0.42f) + 2.0f;
        float slh = canvas.measureTextHeight(0.36f) + 2.0f;
        float h = 10.0f + std::max(1, static_cast<int>(tLines.size())) * tlh +
                  static_cast<float>(sLines.size()) * slh;
        h = std::max(24.0f, h);

        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, theme_.surface, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);

        float cy = y + 5.0f;
        for (const auto& l : tLines) {
            canvas.drawText(x + 7.0f, cy, 0.42f, theme_.textPrimary, l, baseDepth + 0.5f);
            cy += tlh;
        }
        for (const auto& l : sLines) {
            canvas.drawText(x + 7.0f, cy, 0.36f, theme_.textMuted, l, baseDepth);
            cy += slh;
        }
        if (trailing && !trailing->isNull()) {
            if (trailing->isComponent()) {
                renderNode(canvas, session, *trailing, x + maxW - 68.0f, y + 4.0f, 64.0f,
                           baseDepth + 0.5f, enclosingForm, collectHits, isTopScreen, true);
            } else {
                std::string ts = trailing->toDisplayString();
                float tw = canvas.measureTextWidth(ts, 0.38f);
                canvas.drawText(x + maxW - tw - 7.0f, y + 6.0f, 0.38f, theme_.info, ts, baseDepth + 0.5f);
            }
        }
        if (collectHits && act && act->isAction() && act->actVal) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::ListItem;
            w.bounds = {x, y, maxW, h};
            w.label = title;
            w.formName = enclosingForm;
            w.actions = *act->actVal;
            widgets_.push_back(std::move(w));
        }
        return h;
    }

    // --- Tabs / TabItem (Smart Dual-Screen Split: Tab Bar on Bottom, Display Content on Top!) ---
    if (t == "Tabs") {
        const openui::Value* items = node.getProp("items");
        const openui::Value* activeProp = node.getProp("activeTab");
        if (!items || !items->isArray() || !items->arrVal || items->arrVal->empty()) return 0.0f;

        std::string tabId = c.statementId.empty() ? "tabs" : c.statementId;
        std::string activeVal = resolveActiveTab(node, session);
        std::string bindName;
        if (activeProp && activeProp->isBinding() && activeProp->bindVal) {
            bindName = activeProp->bindVal->stateName;
        }

        const openui::Value* activeContent = nullptr;
        for (const auto& ti : *items->arrVal) {
            if (ti.getPropString("value") == activeVal) {
                activeContent = ti.getProp("content");
                break;
            }
        }

        float cy = y;
        // Draw interactive tab strip on Bottom Screen (or both in Mirror/Explicit mode)
        bool showTabBar = (!isTopScreen || routingMode_ == RoutingMode::Mirror || insideExplicitBranch);
        if (showTabBar) {
            float tabW = maxW / static_cast<float>(items->arrVal->size());
            float tabH = 24.0f;
            for (size_t i = 0; i < items->arrVal->size(); ++i) {
                const auto& ti = (*items->arrVal)[i];
                std::string tv = ti.getPropString("value");
                std::string tl = ti.getPropString("label", tv);
                bool active = (tv == activeVal);
                float tx = x + static_cast<float>(i) * tabW;
                canvas.drawRoundedRect(tx, cy, tabW - 3.0f, tabH, 4.0f,
                                       active ? theme_.primary : theme_.surfaceAlt, baseDepth);
                float tw = canvas.measureTextWidth(tl, 0.40f);
                canvas.drawText(tx + std::max(4.0f, (tabW - 3.0f - tw) * 0.5f), cy + 6.0f, 0.40f,
                                theme_.textPrimary, truncateText(canvas, tl, 0.40f, tabW - 8.0f), baseDepth + 0.5f);
                if (collectHits) {
                    InteractiveWidget w;
                    w.kind = InteractiveWidget::Kind::Tab;
                    w.bounds = {tx, cy, tabW - 3.0f, tabH};
                    w.id = tabId;
                    w.label = tl;
                    w.bindingState = bindName;
                    w.extraData = openui::Value::makeString(tv);
                    widgets_.push_back(std::move(w));
                }
            }
            cy += tabH + 8.0f;
        }

        if (activeContent && activeContent->isArray() && activeContent->arrVal) {
            for (const auto& child : *activeContent->arrVal) {
                float h = renderNode(canvas, session, child, x, cy, maxW, baseDepth,
                                     enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
                if (h > 0.0f) cy += h + 6.0f;
            }
        }
        return cy - y;
    }

    // --- Accordion (headers on the touchscreen, the open section's content on the top screen) ---
    if (t == "Accordion") {
        const openui::Value* items = node.getProp("items");
        if (!items || !items->isArray() || !items->arrVal || items->arrVal->empty()) return 0.0f;
        std::string accId = c.statementId.empty() ? "tabs" : c.statementId; // same key resolveActiveTab reads
        std::string openVal = resolveActiveTab(node, session); // "__none__" once every section is closed
        bool showHeaders = (!isTopScreen || routingMode_ == RoutingMode::Mirror || insideExplicitBranch);

        float cy = y;
        for (const auto& item : *items->arrVal) {
            std::string tv = item.getPropString("value");
            std::string tl = item.getPropString("label", tv);
            bool open = (tv == openVal);
            const openui::Value* content = item.getProp("content");

            if (showHeaders) {
                float hh = 22.0f;
                canvas.drawRoundedRect(x, cy, maxW, hh, 4.0f, open ? theme_.surfaceAlt : theme_.surface, baseDepth);
                canvas.drawRectOutline(x, cy, maxW, hh, 1.0f, open ? theme_.primary : theme_.border, baseDepth);
                float chx = x + 10.0f, chy = cy + hh * 0.5f;
                if (open) {
                    canvas.drawTriangle(chx - 4.0f, chy - 2.0f, chx + 4.0f, chy - 2.0f, chx, chy + 3.0f, theme_.textPrimary, baseDepth + 0.5f);
                } else {
                    canvas.drawTriangle(chx - 2.0f, chy - 4.0f, chx - 2.0f, chy + 4.0f, chx + 3.0f, chy, theme_.textPrimary, baseDepth + 0.5f);
                }
                canvas.drawText(x + 20.0f, cy + 5.0f, 0.40f, theme_.textPrimary,
                                truncateText(canvas, tl, 0.40f, maxW - 26.0f), baseDepth + 0.5f);
                if (collectHits) {
                    InteractiveWidget w;
                    w.kind = InteractiveWidget::Kind::Tab;
                    w.bounds = {x, cy, maxW, hh};
                    w.id = accId;
                    w.label = tl;
                    w.extraData = openui::Value::makeString(open ? "__none__" : tv);
                    widgets_.push_back(std::move(w));
                }
                cy += hh + 3.0f;
            }

            if (open && content && content->isArray() && content->arrVal) {
                float indent = showHeaders ? 6.0f : 0.0f;
                if (!showHeaders) {
                    canvas.drawText(x, cy, 0.40f, theme_.textSecondary, truncateText(canvas, tl, 0.40f, maxW), baseDepth);
                    cy += canvas.measureTextHeight(0.40f) + 4.0f;
                }
                for (const auto& child : *content->arrVal) {
                    float h = renderNode(canvas, session, child, x + indent, cy, maxW - indent, baseDepth,
                                         enclosingForm, collectHits, isTopScreen, insideExplicitBranch);
                    if (h > 0.0f) cy += h + 6.0f;
                }
            }
        }
        return cy - y;
    }

    return std::nullopt;
}

} // namespace openui3ds

#include "openui3ds/renderer.hpp"
#include "openui3ds/normalize.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace openui3ds {

using namespace detail;

const openui::Value& Renderer::viewRoot(const openui::Session& session) {
    const openui::Value& src = session.rootTree();
    if (src.kind != cachedSourceRoot_.kind || src.compVal != cachedSourceRoot_.compVal) {
        cachedSourceRoot_ = src; // holding the old tree keeps its pointer from being reused
        cachedViewRoot_ = normalizeTree(src);
        measureCache_.clear(); // its keys point into the old tree
    }
    return cachedViewRoot_;
}

bool Renderer::isHidden(const openui::Value& node, const openui::Session& session) const {
    if (!node.isComponent()) return false;
    const openui::Value* v = node.getProp("visible");
    if (!v) return false;
    if (v->isBinding() && v->bindVal) return !session.getState(v->bindVal->stateName).toBoolean();
    return !v->isNull() && !v->toBoolean();
}

void Renderer::cycleBottomMode() {
    bottomMode_ = (bottomMode_ == BottomMode::InteractiveUI)
                  ? BottomMode::StreamInspector
                  : BottomMode::InteractiveUI;
    bottomScrollY_ = 0.0f;
}

void Renderer::resetView() {
    topScrollY_ = 0.0f;
    bottomScrollY_ = 0.0f;
    focusedIndex_ = 0;
    localTabState_.clear();
    tableEdits_.clear();
    datePicker_ = DatePickerOverlay{};
    dismissedModals_.clear();
    activeModalId_.clear();
    activeModalBinding_.clear();
}

size_t Renderer::resolveCarouselIndex(const openui::Value& carouselNode) const {
    const openui::Array* slides = carouselNode.getPropArray("slides");
    size_t count = slides ? slides->size() : 0;
    if (count == 0) return 0;
    auto it = localTabState_.find(carouselStateKey(carouselNode));
    size_t idx = (it == localTabState_.end()) ? 0 : static_cast<size_t>(std::max(0, std::atoi(it->second.c_str())));
    return std::min(idx, count - 1);
}

std::string Renderer::resolveActiveTab(const openui::Value& tabsNode, const openui::Session& session) const {
    const openui::Array* items = tabsNode.getPropArray("items");
    if (!items || items->empty()) return "";
    const openui::Value* activeProp = tabsNode.getProp("activeTab");
    std::string tabId = tabStateKey(tabsNode);
    std::string activeVal;
    if (std::string bound = bindingName(activeProp); !bound.empty()) {
        activeVal = session.getState(bound).toDisplayString();
    } else if (localTabState_.count(tabId)) {
        activeVal = localTabState_.at(tabId);
    } else if (activeProp && !activeProp->isNull()) {
        activeVal = activeProp->toDisplayString();
    }
    if (activeVal.empty() && session.isStreaming()) {
        // A SectionBlock opens each section as it streams in, until the user picks one
        const openui::Value* follow = tabsNode.getProp("followStream");
        if (follow && follow->toBoolean()) activeVal = items->back().getPropString("value");
    }
    if (activeVal.empty()) activeVal = (*items)[0].getPropString("value");
    return activeVal;
}

bool Renderer::hasContentForScreen(const openui::Value& node, const openui::Session& session,
                                   bool isTopScreen, bool insideExplicitBranch) const {
    if (node.isNull()) return false;
    if (isHidden(node, session)) return false;
    if (insideExplicitBranch) return true;

    if (!node.isComponent() || !node.compVal) {
        return isTopScreen; // plain text goes to the top screen
    }

    const std::string& t = node.compVal->type;
    if (t == "DualScreen") {
        const openui::Array* branch = node.getPropArray(isTopScreen ? "top" : "bottom");
        return branch && !branch->empty();
    }
    if (t == "Modal") return false; // drawn as an overlay once open, never in the page flow
    if (t == "Carousel") {
        // Slide arrows live on the touchscreen; the current slide routes like any content
        if (!isTopScreen) return true;
        const openui::Array* slides = node.getPropArray("slides");
        if (!slides || slides->empty()) return false;
        return hasContentForScreen((*slides)[resolveCarouselIndex(node)], session, true, false);
    }
    if (t == "EditableTable") return true; // the table on top, its cell editor on the touchscreen
    if (t == "CardItem") return isTopScreen || cardItemHasControls(node);
    if (t == "CardGrid") {
        const openui::Array* items = node.getPropArray("items");
        if (!items) return false;
        for (const auto& it : *items) {
            if (isTopScreen || cardItemHasControls(it)) return true;
        }
        return false;
    }
    if (isInteractiveLeafType(t)) return !isTopScreen;
    if (isDisplayLeafType(t)) return isTopScreen;

    if (t == "Tabs" || t == "Accordion") {
        // The tab strip or section headers are always on the touchscreen. The open tab's content
        // routes like any other content.
        if (!isTopScreen) return true;
        const openui::Array* items = node.getPropArray("items");
        if (!items) return false;
        std::string activeVal = resolveActiveTab(node, session);
        for (const auto& ti : *items) {
            if (ti.getPropString("value") == activeVal) {
                const openui::Array* content = ti.getPropArray("content");
                if (content) {
                    for (const auto& ch : *content) {
                        if (hasContentForScreen(ch, session, true, false)) return true;
                    }
                }
            }
        }
        return false;
    }

    if (t == "ListItem" || t == "Row") {
        const openui::Value* act = node.getProp("action");
        bool clickable = (act && act->isAction() && act->actVal && !act->actVal->actions.empty());
        // Clickable list items go to the touchscreen, read-only ones to the top screen
        return clickable ? !isTopScreen : isTopScreen;
    }

    if (t == "ListBlock") {
        const openui::Array* items = node.getPropArray("items");
        if (!items) return false;
        for (const auto& it : *items) {
            if (hasContentForScreen(it, session, isTopScreen, false)) return true;
        }
        return false;
    }

    if (t == "Stack" || t == "Card") {
        const openui::Array* ch = node.getPropArray("children");
        if (!ch) return false;
        for (const auto& child : *ch) {
            if (hasContentForScreen(child, session, isTopScreen, false)) return true;
        }
        return false;
    }

    // Unknown components go to the top screen
    return isTopScreen;
}

std::vector<std::string> Renderer::wrapText(Canvas& canvas, const std::string& text, float scale, float maxW) {
    std::vector<std::string> lines;
    if (text.empty() || maxW <= 10.0f) return lines;

    // Text width adds up word by word, so a line's width is tracked as words are added instead
    // of re-measuring the whole line each time. Only a line within a pixel of maxW, where float
    // rounding could tip the decision, is measured exactly.
    const float spaceW = canvas.measureTextWidth("a a", scale) - canvas.measureTextWidth("aa", scale);
    std::istringstream paraStream(text);
    std::string para;
    while (std::getline(paraStream, para)) {
        if (para.empty()) {
            lines.push_back("");
            continue;
        }
        std::istringstream words(para);
        std::string word, cur;
        float curW = 0.0f;
        while (words >> word) {
            float wordW = canvas.measureTextWidth(word, scale);
            if (wordW > maxW) {
                if (!cur.empty()) {
                    lines.push_back(std::move(cur));
                    cur.clear();
                }
                std::string chunk;
                for (char ch : word) {
                    std::string next = chunk + ch;
                    if (canvas.measureTextWidth(next, scale) > maxW && !chunk.empty()) {
                        lines.push_back(std::move(chunk));
                        chunk = std::string(1, ch);
                    } else {
                        chunk = std::move(next);
                    }
                }
                cur = std::move(chunk);
                curW = canvas.measureTextWidth(cur, scale);
                continue;
            }
            if (cur.empty()) {
                cur = word;
                curW = wordW;
                continue;
            }
            float candW = curW + spaceW + wordW;
            if (std::fabs(candW - maxW) <= 1.0f) candW = canvas.measureTextWidth(cur + " " + word, scale);
            if (candW <= maxW) {
                cur += " ";
                cur += word;
                curW = candW;
            } else {
                lines.push_back(std::move(cur));
                cur = word;
                curW = wordW;
            }
        }
        if (!cur.empty()) lines.push_back(std::move(cur));
    }
    return lines;
}


void Renderer::renderFrame(Canvas& canvas, openui::Session& session, float slider3D,
                           float tiltX, float tiltY) {
    metrics_.nodeCount = 0;
    metrics_.unknownComponents.clear();
    measureCache_.clear();

    canvas.beginFrame();
    images_.update(canvas); // after beginFrame: the GPU is done with last frame's textures

    // Top screen, left eye. Tilt shifts the top screen only.
    float parallax = slider3D * 1.4f;
    canvas.setTiltOffset(tiltX * 1.8f, tiltY * 1.2f);
    renderTopPass(canvas, session, ScreenTarget::TopLeft, -parallax, slider3D);

    // The right eye is only drawn while the 3D slider is up
    if (slider3D > 0.01f) {
        renderTopPass(canvas, session, ScreenTarget::TopRight, +parallax, slider3D);
    }

    canvas.setTiltOffset(0.0f, 0.0f);
    renderBottomPass(canvas, session);

    canvas.endFrame();
}

void Renderer::drawTopHeader(Canvas& canvas, const openui::Session& session, float slider3D) {
    canvas.setParallaxScale(0.0f);
    canvas.drawRect(0, 0, TOP_SCREEN_W, HEADER_H, theme_.surface, 0.0f);
    canvas.drawRect(0, HEADER_H - 1, TOP_SCREEN_W, 1, theme_.border, 0.0f);

    // Amber while a stream or a tool call is still to arrive (spec 6.1 loading and refetching)
    bool waiting = session.isStreaming() || loading_ || session.pendingToolCalls() > 0;
    Color dotCol = waiting ? theme_.warning : theme_.success;
    canvas.drawCircle(10, 10, 3.5f, dotCol, 0.0f);

    char rightBuf[64];
    if (slider3D > 0.01f) {
        std::snprintf(rightBuf, sizeof(rightBuf), "3D:%d%% | %s",
                      static_cast<int>(slider3D * 100.0f), statusRight_.c_str());
    } else {
        std::snprintf(rightBuf, sizeof(rightBuf), "%s", statusRight_.c_str());
    }
    float rw = canvas.measureTextWidth(rightBuf, 0.40f);
    canvas.drawText(TOP_SCREEN_W - rw - 8, 6, 0.40f, theme_.textSecondary, rightBuf, 0.0f);

    std::string title = statusLeft_;
    if (session.isStreaming()) title += " [STREAMING]";
    else if (session.pendingToolCalls() > 0) title += " [LOADING]";
    float maxTitleW = TOP_SCREEN_W - rw - 32.0f;
    canvas.drawText(19, 5, 0.44f, theme_.textPrimary, truncateText(canvas, title, 0.44f, maxTitleW), 0.0f);
}

void Renderer::drawBottomHeader(Canvas& canvas) {
    canvas.drawRect(0, 0, BOTTOM_SCREEN_W, HEADER_H, theme_.surface, 0.0f);
    canvas.drawRect(0, HEADER_H - 1, BOTTOM_SCREEN_W, 1, theme_.border, 0.0f);

    std::string modeLabel = (bottomMode_ == BottomMode::InteractiveUI)
                            ? "CONTROL DECK"
                            : "STREAM & $STATE";
    canvas.drawText(8, 5, 0.42f, theme_.info, modeLabel, 0.0f);

    const Rect& pill = MODE_PILL;
    drawPanel(canvas, pill.x, pill.y, pill.w, pill.h, 4.0f, theme_.surfaceAlt, theme_.border, 0.0f);
    std::string btnTxt = (bottomMode_ == BottomMode::InteractiveUI) ? "[Y] Inspect" : "[Y] Deck";
    canvas.drawText(pill.x + 8, pill.y + 3, 0.38f, theme_.textPrimary, btnTxt, 0.0f);
}

void Renderer::drawBottomDock(Canvas& canvas) {
    dockWidgets_.clear();
    float y = BOTTOM_SCREEN_H - DOCK_H;
    canvas.drawRect(0, y, BOTTOM_SCREEN_W, DOCK_H, theme_.surface, 0.0f);
    canvas.drawRect(0, y, BOTTOM_SCREEN_W, 1, theme_.border, 0.0f);

    auto addDockBtn = [&](float bx, float bw, const std::string& label, DockAction act, Color bg) {
        Rect r{bx, y + 3.0f, bw, DOCK_H - 6.0f};
        canvas.drawRoundedRect(r.x, r.y, r.w, r.h, 3.0f, bg, 0.0f);
        float tw = canvas.measureTextWidth(label, 0.36f);
        canvas.drawText(r.x + (r.w - tw) * 0.5f, r.y + 3.0f, 0.36f, theme_.textPrimary, label, 0.0f);
        InteractiveWidget dw;
        dw.kind = InteractiveWidget::Kind::DockButton;
        dw.bounds = r;
        dw.label = label;
        dw.extraData = openui::Value::makeNumber(static_cast<double>(act));
        dockWidgets_.push_back(std::move(dw));
    };

    addDockBtn(4.0f,   46.0f, "< Prev", DockAction::PrevDemo, theme_.surfaceAlt);
    addDockBtn(52.0f,  46.0f, "Next >", DockAction::NextDemo, theme_.surfaceAlt);
    addDockBtn(100.0f, 66.0f, "Ask AI", DockAction::AskAI,    theme_.primary);
    addDockBtn(168.0f, 50.0f, "Mic",    DockAction::Voice,    Color{190, 60, 84, 255});
    addDockBtn(220.0f, 96.0f,
               signedInChatGPT_ ? "ChatGPT OK" : "Sign In",
               DockAction::SignInChatGPT,
               signedInChatGPT_ ? theme_.success : theme_.purple);
}

void Renderer::renderTopPass(Canvas& canvas, openui::Session& session, ScreenTarget target,
                             float parallax, float slider3D) {
    canvas.beginScreen(target, theme_.bgTop);
    drawTopHeader(canvas, session, slider3D);

    canvas.setParallaxScale(parallax);
    canvas.setClip({0, HEADER_H, static_cast<float>(TOP_SCREEN_W), static_cast<float>(TOP_SCREEN_H) - HEADER_H});

    if (target == ScreenTarget::TopLeft) {
        extractedLinks_.clear();
    }

    float startY = HEADER_H + PAD - topScrollY_;
    float usedH = 0.0f;
    const openui::Value& root = viewRoot(session);
    if (root.isComponent()) {
        usedH = renderNode(canvas, session, root,
                           PAD, startY, TOP_SCREEN_W - 2.0f * PAD, theme_.depthCard,
                           "", false, true, false);
        if (usedH <= 0.5f && !session.isStreaming()) {
            canvas.drawText(PAD, HEADER_H + 16, 0.44f, theme_.warning,
                            "Top screen empty (press [Y] to inspect OpenUI stream).", 0.0f);
            if (!session.lastEval().errors.empty()) {
                const auto& e = session.lastEval().errors[0];
                canvas.drawText(PAD, HEADER_H + 34, 0.38f, theme_.danger,
                                truncateText(canvas, "[" + e.code + "] " + e.statementId + ": " + e.message,
                                             0.38f, TOP_SCREEN_W - 16.0f), 0.0f);
            }
            usedH = 56.0f;
        }
    } else if (loading_ || session.isStreaming()) {
        // Loading card while the model connects, thinks or searches
        float cardX = 24.0f, cardY = HEADER_H + 34.0f, cardW = TOP_SCREEN_W - 48.0f, cardH = 128.0f;
        drawPanel(canvas, cardX, cardY, cardW, cardH, 6.0f, theme_.surface, theme_.primary, theme_.depthElevated);

        // Three dots bouncing in a wave
        uint64_t t = canvas.nowMs();
        float cx = cardX + cardW * 0.5f;
        float dotY = cardY + 34.0f;
        for (int i = -1; i <= 1; ++i) {
            float phase = static_cast<float>((t / 140 + static_cast<uint64_t>(i + 2)) % 6);
            float bounce = std::sin(phase * PI_F / 3.0f) * 5.0f;
            float r = (bounce > 2.0f) ? 5.0f : 3.5f;
            Color dc = (bounce > 2.0f) ? theme_.focusRing : theme_.primary;
            canvas.drawCircle(cx + static_cast<float>(i) * 18.0f, dotY - std::max(0.0f, bounce),
                              r, dc, theme_.depthChart);
        }

        std::string statusMsg = !loadingStatus_.empty() ? loadingStatus_ : "Generating OpenUI...";
        float sw = canvas.measureTextWidth(statusMsg, 0.52f);
        canvas.drawText(cx - sw * 0.5f, cardY + 56.0f, 0.52f, theme_.textPrimary, statusMsg, theme_.depthElevated + 0.5f);

        if (!loadingPrompt_.empty()) {
            auto pLines = wrapText(canvas, "\"" + loadingPrompt_ + "\"", 0.38f, cardW - 24.0f);
            float py = cardY + 80.0f;
            for (size_t i = 0; i < pLines.size() && i < 2; ++i) {
                float pw = canvas.measureTextWidth(pLines[i], 0.38f);
                canvas.drawText(cx - pw * 0.5f, py, 0.38f, theme_.textSecondary, pLines[i], theme_.depthElevated);
                py += 14.0f;
            }
        }
        usedH = 160.0f;
    } else {
        canvas.drawText(PAD, HEADER_H + 20, 0.48f, theme_.textSecondary,
                        "Tap [Ask AI] below to generate a 3DS interface.", 0.0f);
        usedH = 40.0f;
    }

    // Overlays float above the page (and in front of it in 3D)
    if (root.isComponent()) {
        if (const openui::Value* modal = findOpenModal(root, session)) {
            renderModalOverlay(canvas, session, *modal, true);
        }
    }
    if (datePicker_.open) renderDatePickerOverlay(canvas, session, true);

    canvas.clearClip();
    canvas.setParallaxScale(0.0f);

    if (target == ScreenTarget::TopLeft) {
        metrics_.contentHeightTop = usedH + PAD * 2.0f;
        float viewH = TOP_SCREEN_H - HEADER_H;
        if (metrics_.contentHeightTop > viewH) {
            float barH = std::max(16.0f, viewH * (viewH / metrics_.contentHeightTop));
            float maxS = metrics_.contentHeightTop - viewH;
            float barY = HEADER_H + (topScrollY_ / maxS) * (viewH - barH);
            canvas.drawRect(TOP_SCREEN_W - 3, barY, 2, barH, theme_.border, 0.0f);
        }
    }
}

void Renderer::renderBottomPass(Canvas& canvas, openui::Session& session) {
    canvas.beginScreen(ScreenTarget::Bottom, theme_.bgBottom);
    canvas.setParallaxScale(0.0f);
    drawBottomHeader(canvas);

    widgets_.clear();

    if (bottomMode_ == BottomMode::StreamInspector) {
        renderInspector(canvas, session);
        drawBottomDock(canvas);
        return;
    }

    float viewH = BOTTOM_SCREEN_H - HEADER_H - DOCK_H;
    canvas.setClip({0, HEADER_H, static_cast<float>(BOTTOM_SCREEN_W), viewH});

    float startY = HEADER_H + PAD - bottomScrollY_;
    float usedH = 0.0f;
    const openui::Value& root = viewRoot(session);
    bool hasNativeBottom = root.isComponent() && hasContentForScreen(root, session, false, false);
    if (hasNativeBottom) {
        usedH = renderNode(canvas, session, root,
                           PAD, startY, BOTTOM_SCREEN_W - 2.0f * PAD, 0.0f,
                           "", true, false, false);
    }

    // Links pulled out of the text (e.g. web_search citations) become @OpenUrl buttons
    if (!extractedLinks_.empty()) {
        float ly = startY + (usedH > 0.5f ? (usedH + 10.0f) : 0.0f);
        float lw = BOTTOM_SCREEN_W - 2.0f * PAD;
        canvas.drawText(PAD, ly, 0.38f, theme_.textSecondary, "Web Sources (Tap for QR / Browser):", 0.0f);
        ly += 14.0f;
        for (const auto& lk : extractedLinks_) {
            float bh = 22.0f;
            drawPanel(canvas, PAD, ly, lw, bh, 4.0f, theme_.surfaceAlt, theme_.info.withAlpha(140), 0.0f);
            std::string btnLabel = "Link: " + lk.first;
            canvas.drawText(PAD + 8.0f, ly + 5.0f, 0.38f, theme_.info,
                            truncateText(canvas, btnLabel, 0.38f, lw - 16.0f), 0.0f);
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Button;
            w.bounds = {PAD, ly, lw, bh};
            w.label = lk.first;
            w.actions.actions.push_back({"OpenUrl", {openui::Value::makeString(lk.second)}});
            widgets_.push_back(std::move(w));
            ly += bh + 4.0f;
        }
        usedH = (ly - startY);
    }

    if (!hasNativeBottom && extractedLinks_.empty()) {
        // Nothing to put on the touchscreen: show hints, or the loading status
        float cx = PAD, cy = HEADER_H + 12.0f, cw = BOTTOM_SCREEN_W - 2.0f * PAD;
        float textW = cw - 20.0f;
        std::string hdrText = (loading_ || session.isStreaming())
                              ? (!loadingStatus_.empty() ? loadingStatus_ : "Generating UI...")
                              : "3DS Dual-Screen Stage Active";
        std::string msg1 = (loading_ || session.isStreaming())
                           ? "Interactive controls will appear here as soon as the model streams them."
                           : "Drag here or use Circle Pad to scroll Top Screen.";
        std::string msg2 = (loading_ || session.isStreaming())
                           ? "Press [Y] anytime to watch the raw OpenUI Lang stream live."
                           : "Interactive OpenUI controls route here automatically.";
        auto l1 = wrapText(canvas, msg1, 0.38f, textW);
        auto l2 = wrapText(canvas, msg2, 0.38f, textW);
        float lh = canvas.measureTextHeight(0.38f) + 2.0f;
        float boxH = 34.0f + static_cast<float>(l1.size() + l2.size()) * lh + 8.0f;

        drawPanel(canvas, cx, cy, cw, boxH, 5.0f, theme_.surface, (loading_ || session.isStreaming()) ? theme_.primary : theme_.border, 0.0f);
        canvas.drawText(cx + 10.0f, cy + 10.0f, 0.44f, (loading_ || session.isStreaming()) ? theme_.warning : theme_.info, hdrText, 0.0f);
        float ty = cy + 28.0f;
        ty = drawLines(canvas, l1, cx + 10.0f, ty, 0.38f, theme_.textSecondary, lh, 0.0f);
        ty += 4.0f;
        ty = drawLines(canvas, l2, cx + 10.0f, ty, 0.38f, theme_.textMuted, lh, 0.0f);
        usedH = boxH + 16.0f;
    }

    // Overlays: only their own controls take input while they're open
    activeModalId_.clear();
    activeModalBinding_.clear();
    if (root.isComponent()) {
        if (const openui::Value* modal = findOpenModal(root, session)) {
            activeModalId_ = modal->compVal->statementId;
            activeModalBinding_ = bindingName(modal->getProp("open"));
            widgets_.clear();
            renderModalOverlay(canvas, session, *modal, false);
        }
    }
    if (datePicker_.open) {
        widgets_.clear();
        renderDatePickerOverlay(canvas, session, false);
    }

    if (!widgets_.empty() && focusedIndex_ >= 0 && focusedIndex_ < static_cast<int>(widgets_.size())) {
        const Rect& fr = widgets_[static_cast<size_t>(focusedIndex_)].bounds;
        canvas.drawRectOutline(fr.x - 1.5f, fr.y - 1.5f, fr.w + 3.0f, fr.h + 3.0f, 1.5f, theme_.focusRing, 0.0f);
    }

    canvas.clearClip();
    metrics_.contentHeightBottom = usedH + PAD * 2.0f;

    drawBottomDock(canvas);
}

void Renderer::renderInspector(Canvas& canvas, openui::Session& session) {
    float viewH = BOTTOM_SCREEN_H - HEADER_H - DOCK_H;
    canvas.setClip({0, HEADER_H, static_cast<float>(BOTTOM_SCREEN_W), viewH});
    float y = HEADER_H + 6.0f - bottomScrollY_;
    float w = BOTTOM_SCREEN_W - 16.0f;

    canvas.drawText(8, y, 0.42f, theme_.info, "$state Store:", 0.0f);
    y += 13.0f;
    if (session.stateStore().empty()) {
        canvas.drawText(12, y, 0.38f, theme_.textMuted, "(no reactive state variables)", 0.0f);
        y += 12.0f;
    } else {
        // Sorted by name: the store's own order depends on how the program arrived, so a
        // streamed program would list its variables differently from the same one parsed at once.
        std::vector<const std::pair<const std::string, openui::Value>*> vars;
        for (const auto& kv : session.stateStore()) vars.push_back(&kv);
        std::sort(vars.begin(), vars.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
        for (const auto* kv : vars) {
            std::string line = kv->first + " = " + kv->second.toJson();
            canvas.drawText(12, y, 0.38f, theme_.success, truncateText(canvas, line, 0.38f, w - 8), 0.0f);
            y += 11.0f;
        }
    }

    y += 4.0f;
    const auto& errs = session.lastEval().errors;
    std::string errHdr = "Diagnostics (" + std::to_string(errs.size()) + " errors, " +
                         std::to_string(session.lastEval().unresolved.size()) + " unresolved):";
    canvas.drawText(8, y, 0.40f, errs.empty() ? theme_.textSecondary : theme_.warning, errHdr, 0.0f);
    y += 13.0f;
    for (const auto& e : errs) {
        std::string el = "[" + e.code + "] " + e.statementId + ": " + e.message;
        canvas.drawText(12, y, 0.36f, theme_.danger, truncateText(canvas, el, 0.36f, w - 8), 0.0f);
        y += 10.0f;
    }

    y += 4.0f;
    canvas.drawText(8, y, 0.42f, theme_.info, "OpenUI Lang Source:", 0.0f);
    y += 13.0f;
    std::istringstream ss(session.rawSource());
    std::string line;
    int lineCount = 0;
    while (std::getline(ss, line) && lineCount < 24) {
        canvas.drawText(10, y, 0.36f, theme_.textSecondary, truncateText(canvas, line, 0.36f, w - 4), 0.0f);
        y += 10.0f;
        lineCount++;
    }

    canvas.clearClip();
    metrics_.contentHeightBottom = (y + bottomScrollY_) - HEADER_H + 16.0f;
}

float Renderer::measureNodeHeight(Canvas& canvas, openui::Session& session, const openui::Value& node,
                                  float maxW, const std::string& enclosingForm,
                                  bool isTopScreen, bool insideExplicitBranch) {
    if (!hasContentForScreen(node, session, isTopScreen, insideExplicitBranch)) return 0.0f;
    MeasureKey key{node.compVal.get(), maxW, enclosingForm, isTopScreen, insideExplicitBranch};
    if (node.compVal) {
        auto it = measureCache_.find(key);
        if (it != measureCache_.end()) return it->second;
    }
    MeasureCanvas dry(canvas);
    int savedNodes = metrics_.nodeCount;
    float h = renderNode(dry, session, node, 0.0f, 0.0f, maxW, 0.0f,
                         enclosingForm, false, isTopScreen, insideExplicitBranch);
    metrics_.nodeCount = savedNodes;
    if (node.compVal) measureCache_[key] = h;
    return h;
}

float Renderer::renderNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                           float x, float y, float maxW, float baseDepth,
                           const std::string& enclosingForm, bool collectHits,
                           bool isTopScreen, bool insideExplicitBranch) {
    if (!hasContentForScreen(node, session, isTopScreen, insideExplicitBranch)) return 0.0f;
    metrics_.nodeCount++;

    if (!node.isComponent() || !node.compVal) {
        std::string txt = node.toDisplayString();
        auto lines = wrapText(canvas, txt, 0.44f, maxW);
        float lh = canvas.measureTextHeight(0.44f) + 2.0f;
        float cy = y;
        cy = drawLines(canvas, lines, x, cy, 0.44f, theme_.textPrimary, lh, baseDepth);
        return cy - y;
    }

    const auto& c = *node.compVal;
    const std::string& t = c.type;

    // A statement still arriving can change: a label or a $binding may be half its name, and
    // an action may lack its arguments. Its widgets are drawn but can't be tapped until the
    // statement is complete, so a tap never writes to a name the next chunk replaces.
    if (collectHits && session.isStreaming() && !c.statementId.empty()) {
        auto st = session.program().statements.find(c.statementId);
        if (st != session.program().statements.end() && st->second.fromPending) collectHits = false;
    }

    // Each component family lives in its own file (renderer_layout/content/charts/forms.cpp).
    if (auto h = renderLayoutNode(canvas, session, node, x, y, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, insideExplicitBranch)) return *h;
    if (auto h = renderContentNode(canvas, session, node, x, y, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, insideExplicitBranch)) return *h;
    if (auto h = renderChartsNode(canvas, session, node, x, y, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, insideExplicitBranch)) return *h;
    if (auto h = renderFormsNode(canvas, session, node, x, y, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, insideExplicitBranch)) return *h;

    // Unknown component hook (spec section 10)
    if (unknownRenderer_) {
        return unknownRenderer_(canvas, c, x, y, maxW, baseDepth);
    }

    auto& unknown = metrics_.unknownComponents;
    if (std::find(unknown.begin(), unknown.end(), t) == unknown.end()) unknown.push_back(t);
    float h = 24.0f;
    drawPanel(canvas, x, y, maxW, h, 4.0f, theme_.surfaceAlt, theme_.warning, baseDepth);
    canvas.drawText(x + 6.0f, y + 6.0f, 0.38f, theme_.warning, "[Component: " + t + "]", baseDepth);
    return h;
}

} // namespace openui3ds

#include "openui3ds/renderer.hpp"
#include "openui3ds/normalize.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

namespace {

constexpr float HEADER_H = 20.0f;
constexpr float DOCK_H   = 22.0f;
constexpr float PAD      = 8.0f;
constexpr float PI_F     = 3.14159265358979f;

bool isInteractiveLeafType(const std::string& t) {
    return t == "Button" || t == "Buttons" || t == "Form" || t == "FormControl" ||
           t == "Input" || t == "Select" || t == "Slider" || t == "Switch" || t == "RadioGroup";
}

bool isDisplayLeafType(const std::string& t) {
    return t == "Header" || t == "CardHeader" || t == "Text" || t == "TextContent" ||
           t == "Tag" || t == "TagBlock" || t == "Callout" || t == "Metric" ||
           t == "ProgressBar" || t == "CodeBlock" || t == "BarChart" || t == "LineChart" ||
           t == "PieChart" || t == "Table" || t == "Separator" || t == "Image";
}

std::string resolveBindingOrValue(const openui::Session& session, const openui::Value* prop,
                                  const std::string& formName, const std::string& fieldName) {
    if (prop && prop->isBinding() && prop->bindVal) {
        return session.getState(prop->bindVal->stateName).toDisplayString();
    }
    if (!fieldName.empty()) {
        openui::Value fv = session.getFormField(formName, fieldName);
        if (!fv.isNull()) return fv.toDisplayString();
    }
    if (prop && !prop->isNull()) return prop->toDisplayString();
    return "";
}

double resolveBindingNumber(const openui::Session& session, const openui::Value* prop,
                            const std::string& formName, const std::string& fieldName, double fallback) {
    if (prop && prop->isBinding() && prop->bindVal) {
        openui::Value v = session.getState(prop->bindVal->stateName);
        return v.isNull() ? fallback : v.toNumber();
    }
    if (!fieldName.empty()) {
        openui::Value fv = session.getFormField(formName, fieldName);
        if (!fv.isNull()) return fv.toNumber();
    }
    if (prop && !prop->isNull()) return prop->toNumber();
    return fallback;
}

// Extract markdown links `[label](https://...)` or `([label](https://...))` from text.
// Returns clean prose for display and appends unique (label, url) pairs to outLinks.
std::string stripAndExtractMarkdownLinks(const std::string& input,
                                         std::vector<std::pair<std::string, std::string>>* outLinks) {
    if (input.find("](") == std::string::npos) return input;
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size()) {
        bool wrappedParen = (input[i] == '(' && i + 1 < input.size() && input[i + 1] == '[');
        size_t startBracket = wrappedParen ? (i + 1) : i;
        if (input[startBracket] == '[') {
            size_t closeBrack = input.find("](", startBracket + 1);
            if (closeBrack != std::string::npos) {
                size_t closeParen = input.find(')', closeBrack + 2);
                if (closeParen != std::string::npos) {
                    std::string label = input.substr(startBracket + 1, closeBrack - startBracket - 1);
                    std::string url = input.substr(closeBrack + 2, closeParen - closeBrack - 2);
                    if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) {
                        if (outLinks) {
                            bool exists = false;
                            for (const auto& kv : *outLinks) {
                                if (kv.second == url) { exists = true; break; }
                            }
                            if (!exists && outLinks->size() < 6) {
                                outLinks->emplace_back(label.empty() ? "Open Link" : label, url);
                            }
                        }
                        size_t nextPos = closeParen + 1;
                        if (wrappedParen && nextPos < input.size() && input[nextPos] == ')') {
                            nextPos++;
                        }
                        if (!out.empty() && out.back() == ' ' &&
                            (nextPos >= input.size() || input[nextPos] == '.' || input[nextPos] == ',')) {
                            out.pop_back();
                        }
                        i = nextPos;
                        continue;
                    }
                }
            }
        }
        out.push_back(input[i++]);
    }
    return out;
}

std::string truncateText(Canvas& canvas, const std::string& s, float scale, float maxW) {
    if (maxW <= 8.0f) return "";
    if (canvas.measureTextWidth(s, scale) <= maxW) return s;
    std::string out = s;
    while (out.size() > 1 && canvas.measureTextWidth(out + "..", scale) > maxW) {
        out.pop_back();
    }
    return out + "..";
}

// Canvas that measures text but draws nothing. Containers use it to size themselves by
// running the real layout code once without drawing, so measuring never drifts from drawing.
class MeasureCanvas final : public Canvas {
public:
    explicit MeasureCanvas(Canvas& real) : real_(real) {}
    bool init() override { return true; }
    void shutdown() override {}
    void pollInput(InputState&) override {}
    void beginFrame() override {}
    void beginScreen(ScreenTarget, Color) override {}
    void endFrame() override {}
    void drawRect(float, float, float, float, Color, float) override {}
    void drawRectOutline(float, float, float, float, float, Color, float) override {}
    void drawLine(float, float, float, float, float, Color, float) override {}
    void drawCircle(float, float, float, Color, float) override {}
    void drawTriangle(float, float, float, float, float, float, Color, float) override {}
    void drawRoundedRect(float, float, float, float, float, Color, float) override {}
    float measureTextWidth(const std::string& text, float scale) override { return real_.measureTextWidth(text, scale); }
    float measureTextHeight(float scale) override { return real_.measureTextHeight(scale); }
    void drawText(float, float, float, Color, const std::string&, float) override {}
    void setClip(const Rect&) override {}
    void clearClip() override {}
    bool openKeyboard(const std::string&, const std::string&, std::string&) override { return false; }
    uint64_t nowMs() const override { return real_.nowMs(); }

private:
    Canvas& real_;
};

} // namespace

const openui::Value& Renderer::viewRoot(const openui::Session& session) {
    const openui::Value& src = session.rootTree();
    if (src.kind != cachedSourceRoot_.kind || src.compVal != cachedSourceRoot_.compVal) {
        cachedSourceRoot_ = src; // holding the old tree keeps its pointer from being reused
        cachedViewRoot_ = normalizeTree(src);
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
}

std::string Renderer::resolveActiveTab(const openui::Value& tabsNode, const openui::Session& session) const {
    const openui::Value* items = tabsNode.getProp("items");
    if (!items || !items->isArray() || !items->arrVal || items->arrVal->empty()) return "";
    const openui::Value* activeProp = tabsNode.getProp("activeTab");
    std::string tabId = (tabsNode.compVal && !tabsNode.compVal->statementId.empty())
                        ? tabsNode.compVal->statementId : "tabs";
    std::string activeVal;
    if (activeProp && activeProp->isBinding() && activeProp->bindVal) {
        activeVal = session.getState(activeProp->bindVal->stateName).toDisplayString();
    } else if (localTabState_.count(tabId)) {
        activeVal = localTabState_.at(tabId);
    } else if (activeProp && !activeProp->isNull()) {
        activeVal = activeProp->toDisplayString();
    }
    if (activeVal.empty()) activeVal = (*items->arrVal)[0].getPropString("value");
    return activeVal;
}

bool Renderer::hasContentForScreen(const openui::Value& node, const openui::Session& session,
                                   bool isTopScreen, bool insideExplicitBranch) const {
    if (node.isNull()) return false;
    if (isHidden(node, session)) return false;
    if (routingMode_ == RoutingMode::Mirror || insideExplicitBranch) return true;

    if (!node.isComponent() || !node.compVal) {
        return isTopScreen; // Raw text goes to Top display
    }

    const std::string& t = node.compVal->type;
    if (t == "DualScreen") {
        const openui::Value* branch = node.getProp(isTopScreen ? "top" : "bottom");
        return branch && branch->isArray() && branch->arrVal && !branch->arrVal->empty();
    }
    if (isInteractiveLeafType(t)) return !isTopScreen;
    if (isDisplayLeafType(t)) return isTopScreen;

    if (t == "Tabs") {
        // Tab strip always lives on the Bottom Touchscreen; active tab content routes to Top (and Bottom if interactive)
        if (!isTopScreen) return true;
        const openui::Value* items = node.getProp("items");
        if (!items || !items->isArray() || !items->arrVal) return false;
        std::string activeVal = resolveActiveTab(node, session);
        for (const auto& ti : *items->arrVal) {
            if (ti.getPropString("value") == activeVal) {
                const openui::Value* content = ti.getProp("content");
                if (content && content->isArray() && content->arrVal) {
                    for (const auto& ch : *content->arrVal) {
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
        // Clickable list items go to Bottom Touch Deck; read-only rows go to Top Display
        return clickable ? !isTopScreen : isTopScreen;
    }

    if (t == "ListBlock") {
        const openui::Value* items = node.getProp("items");
        if (!items || !items->isArray() || !items->arrVal) return false;
        for (const auto& it : *items->arrVal) {
            if (hasContentForScreen(it, session, isTopScreen, false)) return true;
        }
        return false;
    }

    if (t == "Stack" || t == "Card") {
        const openui::Value* ch = node.getProp("children");
        if (!ch || !ch->isArray() || !ch->arrVal) return false;
        for (const auto& child : *ch->arrVal) {
            if (hasContentForScreen(child, session, isTopScreen, false)) return true;
        }
        return false;
    }

    // Unknown custom components default to Top screen
    return isTopScreen;
}

std::vector<std::string> Renderer::wrapText(Canvas& canvas, const std::string& text, float scale, float maxW) {
    std::vector<std::string> lines;
    if (text.empty() || maxW <= 10.0f) return lines;

    std::istringstream paraStream(text);
    std::string para;
    while (std::getline(paraStream, para)) {
        if (para.empty()) {
            lines.push_back("");
            continue;
        }
        std::istringstream words(para);
        std::string word, cur;
        while (words >> word) {
            if (canvas.measureTextWidth(word, scale) > maxW) {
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
                continue;
            }
            std::string candidate = cur.empty() ? word : (cur + " " + word);
            if (canvas.measureTextWidth(candidate, scale) <= maxW) {
                cur = std::move(candidate);
            } else {
                if (!cur.empty()) lines.push_back(std::move(cur));
                cur = word;
            }
        }
        if (!cur.empty()) lines.push_back(std::move(cur));
    }
    return lines;
}

void Renderer::handleInput(const InputState& input, openui::Session& session, Canvas& canvas) {
    float topViewH = TOP_SCREEN_H - HEADER_H - 8.0f;
    float botViewH = BOTTOM_SCREEN_H - HEADER_H - DOCK_H - 8.0f;
    float maxTopScroll = std::max(0.0f, metrics_.contentHeightTop - topViewH);
    float maxBotScroll = std::max(0.0f, metrics_.contentHeightBottom - botViewH);

    // Circle Pad always smoothly scrolls the Top Screen (Display Stage)
    if (std::fabs(input.circleY) > 0.15f) {
        topScrollY_ = std::clamp(topScrollY_ - input.circleY * 4.5f, 0.0f, maxTopScroll);
    }

    // D-Pad focus navigation across interactive widgets on Bottom Screen
    if (!widgets_.empty()) {
        if (input.keysDown & InputState::BTN_DOWN) {
            focusedIndex_ = (focusedIndex_ + 1) % static_cast<int>(widgets_.size());
        } else if (input.keysDown & InputState::BTN_UP) {
            focusedIndex_ = (focusedIndex_ - 1 + static_cast<int>(widgets_.size())) % static_cast<int>(widgets_.size());
        }
        if (focusedIndex_ >= static_cast<int>(widgets_.size())) focusedIndex_ = 0;

        const auto& fw = widgets_[static_cast<size_t>(focusedIndex_)];
        // Left/Right adjusts focused Slider
        if (fw.kind == InteractiveWidget::Kind::Slider &&
            ((input.keysDown & InputState::BTN_LEFT) || (input.keysDown & InputState::BTN_RIGHT))) {
            double minV = fw.extraData.getField("min") ? fw.extraData.getField("min")->toNumber() : 0.0;
            double maxV = fw.extraData.getField("max") ? fw.extraData.getField("max")->toNumber() : 100.0;
            double step = fw.extraData.getField("step") ? fw.extraData.getField("step")->toNumber() : 5.0;
            if (step <= 0.0) step = 1.0;
            double cur = fw.extraData.getField("current") ? fw.extraData.getField("current")->toNumber() : minV;
            if (input.keysDown & InputState::BTN_LEFT) cur -= step;
            if (input.keysDown & InputState::BTN_RIGHT) cur += step;
            cur = std::clamp(cur, minV, maxV);
            if (!fw.bindingState.empty()) session.setState(fw.bindingState, openui::Value::makeNumber(cur));
            if (!fw.fieldName.empty()) session.setFormField(fw.formName, fw.fieldName, openui::Value::makeNumber(cur), "slider");
        }

        if (input.keysDown & InputState::BTN_A) {
            activateWidget(fw, session, canvas);
        }
    } else {
        // Scroll Top Screen with D-pad when there are no interactive widgets
        if (input.keysHeld & InputState::BTN_DOWN) {
            topScrollY_ = std::clamp(topScrollY_ + 3.5f, 0.0f, maxTopScroll);
        }
        if (input.keysHeld & InputState::BTN_UP) {
            topScrollY_ = std::clamp(topScrollY_ - 3.5f, 0.0f, maxTopScroll);
        }
    }

    // Touchscreen tap & drag on Bottom Screen
    if (input.touchDown) {
        touchDragging_ = true;
        touchStartY_ = input.touchY;
        // If bottom screen doesn't overflow, dragging scrolls the Top Screen!
        touchDragTargetsTop_ = (maxBotScroll <= 1.0f && maxTopScroll > 1.0f);
        touchStartScrollY_ = touchDragTargetsTop_ ? topScrollY_ : bottomScrollY_;
        touchTotalMove_ = 0.0f;
    } else if (input.touchHeld && touchDragging_) {
        float dy = input.touchY - touchStartY_;
        touchTotalMove_ = std::max(touchTotalMove_, std::fabs(dy));
        if (touchTotalMove_ > 6.0f) {
            if (touchDragTargetsTop_) {
                topScrollY_ = std::clamp(touchStartScrollY_ - dy, 0.0f, maxTopScroll);
            } else {
                bottomScrollY_ = std::clamp(touchStartScrollY_ - dy, 0.0f, maxBotScroll);
            }
        }
    } else if (input.touchUp && touchDragging_) {
        touchDragging_ = false;
        if (touchTotalMove_ <= 8.0f) {
            // 1. Check bottom header mode toggle pill
            Rect modePill{BOTTOM_SCREEN_W - 88.0f, 2.0f, 82.0f, 16.0f};
            if (modePill.contains(input.touchX, input.touchY)) {
                cycleBottomMode();
                return;
            }
            // 2. Check persistent bottom touch dock
            for (const auto& dw : dockWidgets_) {
                if (dw.bounds.contains(input.touchX, input.touchY)) {
                    activateWidget(dw, session, canvas, input.touchX);
                    return;
                }
            }
            // 3. Check interactive OpenUI widgets on Bottom Control Deck
            if (bottomMode_ == BottomMode::InteractiveUI &&
                input.touchY >= HEADER_H && input.touchY < (BOTTOM_SCREEN_H - DOCK_H)) {
                for (size_t i = 0; i < widgets_.size(); ++i) {
                    if (widgets_[i].bounds.contains(input.touchX, input.touchY)) {
                        focusedIndex_ = static_cast<int>(i);
                        activateWidget(widgets_[i], session, canvas, input.touchX);
                        break;
                    }
                }
            }
        }
    }
}

void Renderer::activateWidget(const InteractiveWidget& w, openui::Session& session, Canvas& canvas, float touchX) {
    switch (w.kind) {
        case InteractiveWidget::Kind::DockButton: {
            DockAction act = static_cast<DockAction>(static_cast<int>(w.extraData.toNumber()));
            if (act == DockAction::ToggleInspector) {
                cycleBottomMode();
            } else if (dockCallback_) {
                dockCallback_(act);
            }
            break;
        }
        case InteractiveWidget::Kind::Button:
        case InteractiveWidget::Kind::ListItem: {
            if (!w.actions.actions.empty()) {
                session.dispatchAction(w.actions, w.formName);
            } else {
                openui::ActionList defAct;
                defAct.actions.push_back({"ToAssistant", {openui::Value::makeString(w.label)}, {}});
                session.dispatchAction(defAct, w.formName);
            }
            break;
        }
        case InteractiveWidget::Kind::Input: {
            std::string cur = w.bindingState.empty()
                              ? session.getFormField(w.formName, w.fieldName).toDisplayString()
                              : session.getState(w.bindingState).toDisplayString();
            std::string entered;
            if (canvas.openKeyboard(w.label.empty() ? w.fieldName : w.label, cur, entered)) {
                if (!w.bindingState.empty()) {
                    session.setState(w.bindingState, openui::Value::makeString(entered));
                }
                if (!w.fieldName.empty()) {
                    session.setFormField(w.formName, w.fieldName, openui::Value::makeString(entered), "input", w.rules);
                }
            }
            break;
        }
        case InteractiveWidget::Kind::Select: {
            if (!w.extraData.isArray() || !w.extraData.arrVal || w.extraData.arrVal->empty()) break;
            std::string cur = w.bindingState.empty()
                              ? session.getFormField(w.formName, w.fieldName).toDisplayString()
                              : session.getState(w.bindingState).toDisplayString();
            const auto& items = *w.extraData.arrVal;
            size_t nextIdx = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].getPropString("value") == cur) {
                    nextIdx = (i + 1) % items.size();
                    break;
                }
            }
            std::string nextVal = items[nextIdx].getPropString("value");
            if (!w.bindingState.empty()) {
                session.setState(w.bindingState, openui::Value::makeString(nextVal));
            }
            if (!w.fieldName.empty()) {
                session.setFormField(w.formName, w.fieldName, openui::Value::makeString(nextVal), "select", w.rules);
            }
            break;
        }
        case InteractiveWidget::Kind::Radio: {
            openui::Value v = openui::Value::makeString(w.extraData.toDisplayString());
            if (!w.bindingState.empty()) session.setState(w.bindingState, v);
            if (!w.fieldName.empty()) session.setFormField(w.formName, w.fieldName, v, "radio", w.rules);
            break;
        }
        case InteractiveWidget::Kind::Switch: {
            bool cur = w.extraData.isBool() ? w.extraData.boolVal
                       : w.bindingState.empty()
                       ? session.getFormField(w.formName, w.fieldName).toBoolean()
                       : session.getState(w.bindingState).toBoolean();
            bool next = !cur;
            if (!w.bindingState.empty()) {
                session.setState(w.bindingState, openui::Value::makeBool(next));
            }
            if (!w.fieldName.empty()) {
                session.setFormField(w.formName, w.fieldName, openui::Value::makeBool(next), "switch");
            }
            break;
        }
        case InteractiveWidget::Kind::Slider: {
            double minV = w.extraData.getField("min") ? w.extraData.getField("min")->toNumber() : 0.0;
            double maxV = w.extraData.getField("max") ? w.extraData.getField("max")->toNumber() : 100.0;
            double step = w.extraData.getField("step") ? w.extraData.getField("step")->toNumber() : 5.0;
            if (step <= 0.0) step = 1.0;
            double next = minV;
            if (touchX >= 0.0f && w.bounds.w > 10.0f) {
                float t = std::clamp((touchX - w.bounds.x) / w.bounds.w, 0.0f, 1.0f);
                next = minV + t * (maxV - minV);
                next = std::round(next / step) * step;
            } else {
                double cur = w.extraData.getField("current") ? w.extraData.getField("current")->toNumber() : minV;
                next = cur + step;
                if (next > maxV) next = minV;
            }
            next = std::clamp(next, minV, maxV);
            if (!w.bindingState.empty()) session.setState(w.bindingState, openui::Value::makeNumber(next));
            if (!w.fieldName.empty()) session.setFormField(w.formName, w.fieldName, openui::Value::makeNumber(next), "slider");
            break;
        }
        case InteractiveWidget::Kind::Tab: {
            std::string val = w.extraData.toDisplayString();
            if (!w.bindingState.empty()) {
                session.setState(w.bindingState, openui::Value::makeString(val));
            } else {
                localTabState_[w.id] = val;
            }
            topScrollY_ = 0.0f; // Reset top screen scroll on tab switch
            break;
        }
    }
}

void Renderer::renderFrame(Canvas& canvas, openui::Session& session, float slider3D,
                           float tiltX, float tiltY) {
    uint64_t t0 = canvas.nowMs();
    metrics_.nodeCount = 0;

    canvas.beginFrame();

    // 1. Top Screen — Left Eye (Stereoscopic 3D Display Stage + Gyro Tilt Parallax)
    float parallax = slider3D * 1.4f;
    canvas.setTiltOffset(tiltX * 1.8f, tiltY * 1.2f);
    renderTopPass(canvas, session, ScreenTarget::TopLeft, -parallax, slider3D);

    // 2. Top Screen — Right Eye (only rendered when 3D slider > 0)
    if (slider3D > 0.01f) {
        renderTopPass(canvas, session, ScreenTarget::TopRight, +parallax, slider3D);
    }

    // 3. Bottom Screen — Interactive Touch Control Deck / Stream Inspector (2D, no tilt)
    canvas.setTiltOffset(0.0f, 0.0f);
    renderBottomPass(canvas, session);

    canvas.endFrame();

    uint64_t t1 = canvas.nowMs();
    metrics_.lastFrameUs = static_cast<uint32_t>((t1 - t0) * 1000);
}

void Renderer::drawTopHeader(Canvas& canvas, const openui::Session& session, float slider3D) {
    canvas.setParallaxScale(0.0f);
    canvas.drawRect(0, 0, TOP_SCREEN_W, HEADER_H, theme_.surface, 0.0f);
    canvas.drawRect(0, HEADER_H - 1, TOP_SCREEN_W, 1, theme_.border, 0.0f);

    Color dotCol = (session.isStreaming() || loading_) ? theme_.warning : theme_.success;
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
    float maxTitleW = TOP_SCREEN_W - rw - 32.0f;
    canvas.drawText(19, 5, 0.44f, theme_.textPrimary, truncateText(canvas, title, 0.44f, maxTitleW), 0.0f);
}

void Renderer::drawBottomHeader(Canvas& canvas, const openui::Session& session) {
    canvas.drawRect(0, 0, BOTTOM_SCREEN_W, HEADER_H, theme_.surface, 0.0f);
    canvas.drawRect(0, HEADER_H - 1, BOTTOM_SCREEN_W, 1, theme_.border, 0.0f);

    std::string modeLabel = (bottomMode_ == BottomMode::InteractiveUI)
                            ? "CONTROL DECK"
                            : "STREAM & $STATE";
    canvas.drawText(8, 5, 0.42f, theme_.info, modeLabel, 0.0f);

    Rect pill{BOTTOM_SCREEN_W - 88.0f, 2.0f, 82.0f, 16.0f};
    canvas.drawRoundedRect(pill.x, pill.y, pill.w, pill.h, 4.0f, theme_.surfaceAlt, 0.0f);
    canvas.drawRectOutline(pill.x, pill.y, pill.w, pill.h, 1.0f, theme_.border, 0.0f);
    std::string btnTxt = (bottomMode_ == BottomMode::InteractiveUI) ? "[Y] Inspect" : "[Y] Deck";
    canvas.drawText(pill.x + 8, pill.y + 3, 0.38f, theme_.textPrimary, btnTxt, 0.0f);
    (void)session;
}

void Renderer::drawBottomDock(Canvas& canvas, const openui::Session& session) {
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
    (void)session;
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
        // Animated Stereoscopic 3D Loading Card while model connects / thinks / searches the web
        float cardX = 24.0f, cardY = HEADER_H + 34.0f, cardW = TOP_SCREEN_W - 48.0f, cardH = 128.0f;
        canvas.drawRoundedRect(cardX, cardY, cardW, cardH, 6.0f, theme_.surface, theme_.depthElevated);
        canvas.drawRectOutline(cardX, cardY, cardW, cardH, 1.0f, theme_.primary, theme_.depthElevated);

        // Animated 3-dot wave (60 FPS smooth using canvas.nowMs())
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
    drawBottomHeader(canvas, session);

    widgets_.clear();

    if (bottomMode_ == BottomMode::StreamInspector) {
        renderInspector(canvas, session);
        drawBottomDock(canvas, session);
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

    // Automatically surface extracted web_search markdown links as tappable @OpenUrl buttons
    if (!extractedLinks_.empty()) {
        float ly = startY + (usedH > 0.5f ? (usedH + 10.0f) : 0.0f);
        float lw = BOTTOM_SCREEN_W - 2.0f * PAD;
        canvas.drawText(PAD, ly, 0.38f, theme_.textSecondary, "Web Sources (Tap for QR / Browser):", 0.0f);
        ly += 14.0f;
        for (const auto& lk : extractedLinks_) {
            float bh = 22.0f;
            canvas.drawRoundedRect(PAD, ly, lw, bh, 4.0f, theme_.surfaceAlt, 0.0f);
            canvas.drawRectOutline(PAD, ly, lw, bh, 1.0f, theme_.info.withAlpha(140), 0.0f);
            std::string btnLabel = "Link: " + lk.first;
            canvas.drawText(PAD + 8.0f, ly + 5.0f, 0.38f, theme_.info,
                            truncateText(canvas, btnLabel, 0.38f, lw - 16.0f), 0.0f);
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Button;
            w.bounds = {PAD, ly, lw, bh};
            w.label = lk.first;
            w.actions.actions.push_back({"OpenUrl", {openui::Value::makeString(lk.second)}, {}});
            widgets_.push_back(std::move(w));
            ly += bh + 4.0f;
        }
        usedH = (ly - startY);
    }

    if (!hasNativeBottom && extractedLinks_.empty()) {
        // Clean Dual-Screen Touchpad Deck (or live loading status while generating)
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

        canvas.drawRoundedRect(cx, cy, cw, boxH, 5.0f, theme_.surface, 0.0f);
        canvas.drawRectOutline(cx, cy, cw, boxH, 1.0f, (loading_ || session.isStreaming()) ? theme_.primary : theme_.border, 0.0f);
        canvas.drawText(cx + 10.0f, cy + 10.0f, 0.44f, (loading_ || session.isStreaming()) ? theme_.warning : theme_.info, hdrText, 0.0f);
        float ty = cy + 28.0f;
        for (const auto& s : l1) {
            canvas.drawText(cx + 10.0f, ty, 0.38f, theme_.textSecondary, s, 0.0f);
            ty += lh;
        }
        ty += 4.0f;
        for (const auto& s : l2) {
            canvas.drawText(cx + 10.0f, ty, 0.38f, theme_.textMuted, s, 0.0f);
            ty += lh;
        }
        usedH = boxH + 16.0f;
    }

    if (!widgets_.empty() && focusedIndex_ >= 0 && focusedIndex_ < static_cast<int>(widgets_.size())) {
        const Rect& fr = widgets_[static_cast<size_t>(focusedIndex_)].bounds;
        canvas.drawRectOutline(fr.x - 1.5f, fr.y - 1.5f, fr.w + 3.0f, fr.h + 3.0f, 1.5f, theme_.focusRing, 0.0f);
    }

    canvas.clearClip();
    metrics_.contentHeightBottom = usedH + PAD * 2.0f;
    metrics_.interactiveCount = static_cast<int>(widgets_.size());

    drawBottomDock(canvas, session);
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
        for (const auto& kv : session.stateStore()) {
            std::string line = kv.first + " = " + kv.second.toJson();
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
    MeasureCanvas dry(canvas);
    int savedNodes = metrics_.nodeCount;
    float h = renderNode(dry, session, node, 0.0f, 0.0f, maxW, 0.0f,
                         enclosingForm, false, isTopScreen, insideExplicitBranch);
    metrics_.nodeCount = savedNodes;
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
        for (const auto& l : lines) {
            canvas.drawText(x, cy, 0.44f, theme_.textPrimary, l, baseDepth);
            cy += lh;
        }
        return cy - y;
    }

    const auto& c = *node.compVal;
    const std::string& t = c.type;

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

    // --- Image (no network image decoding on 3DS: labelled placeholder) ---
    if (t == "Image") {
        std::string alt = node.getPropString("alt", "Image");
        float h = 58.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        float tx = x + 8.0f;
        if (maxW >= 110.0f) {
            float ix = x + 8.0f, iy = y + 12.0f;
            canvas.drawCircle(ix + 30.0f, iy + 7.0f, 5.0f, theme_.warning, baseDepth + 0.5f);
            canvas.drawTriangle(ix, iy + 34.0f, ix + 15.0f, iy + 12.0f, ix + 30.0f, iy + 34.0f, theme_.success, baseDepth + 0.5f);
            canvas.drawTriangle(ix + 14.0f, iy + 34.0f, ix + 28.0f, iy + 18.0f, ix + 42.0f, iy + 34.0f, theme_.info, baseDepth + 0.5f);
            tx = x + 58.0f;
        }
        auto lines = wrapText(canvas, alt, 0.38f, x + maxW - tx - 6.0f);
        float lh = canvas.measureTextHeight(0.38f) + 2.0f;
        float ty = y + 8.0f;
        for (size_t i = 0; i < lines.size() && i < 3; ++i) {
            canvas.drawText(tx, ty, 0.38f, theme_.textPrimary, lines[i], baseDepth + 0.5f);
            ty += lh;
        }
        canvas.drawText(tx, y + h - 14.0f, 0.32f, theme_.textMuted, "image", baseDepth);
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
        auto descLines  = desc.empty() ? std::vector<std::string>{} : wrapText(canvas, desc, 0.38f, innerW);
        float tlh = canvas.measureTextHeight(0.44f) + 2.0f;
        float dlh = canvas.measureTextHeight(0.38f) + 2.0f;

        float h = 10.0f + std::max(1, static_cast<int>(titleLines.size())) * tlh;
        if (!descLines.empty()) h += 2.0f + static_cast<float>(descLines.size()) * dlh;
        h = std::max(26.0f, h);

        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRect(x, y, 3.5f, h, accent, baseDepth + 0.5f);

        float cy = y + 5.0f;
        for (const auto& l : titleLines) {
            canvas.drawText(x + 9.0f, cy, 0.44f, accent, l, baseDepth + 0.5f);
            cy += tlh;
        }
        if (!descLines.empty()) {
            cy += 2.0f;
            for (const auto& l : descLines) {
                canvas.drawText(x + 9.0f, cy, 0.38f, theme_.textSecondary, l, baseDepth + 0.5f);
                cy += dlh;
            }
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

    // --- Form ---
    if (t == "Form") {
        std::string formName = node.getPropString("name", "form");
        const openui::Value* ch = node.getProp("children");
        const openui::Value* btns = node.getProp("buttons");
        float cy = y;
        if (ch && ch->isArray() && ch->arrVal) {
            for (const auto& child : *ch->arrVal) {
                cy += renderNode(canvas, session, child, x, cy, maxW, baseDepth, formName, collectHits, isTopScreen, true) + 6.0f;
            }
        }
        if (btns && !btns->isNull()) {
            cy += renderNode(canvas, session, *btns, x, cy, maxW, baseDepth, formName, collectHits, isTopScreen, true);
        }
        return cy - y;
    }

    // --- FormControl ---
    if (t == "FormControl") {
        std::string label = node.getPropString("label");
        std::string hint = node.getPropString("hint");
        const openui::Value* inp = node.getProp("input");
        float cy = y;
        canvas.drawText(x, cy, 0.40f, theme_.textSecondary, label, baseDepth);
        cy += 13.0f;
        if (inp) {
            cy += renderNode(canvas, session, *inp, x, cy, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, true);
        }
        if (!hint.empty()) {
            canvas.drawText(x, cy + 2.0f, 0.34f, theme_.textMuted, hint, baseDepth);
            cy += 11.0f;
        }
        return cy - y;
    }

    // --- Buttons ---
    if (t == "Buttons") {
        const openui::Value* btns = node.getProp("buttons");
        if (!btns || !btns->isArray() || !btns->arrVal || btns->arrVal->empty()) return 0.0f;
        float gap = 6.0f;
        if (node.getPropString("direction") == "column") {
            float cy = y;
            for (const auto& b : *btns->arrVal) {
                cy += renderNode(canvas, session, b, x, cy, maxW, baseDepth, enclosingForm, collectHits, isTopScreen, true) + gap;
            }
            return std::max(0.0f, cy - y - gap);
        }
        float bw = (maxW - gap * static_cast<float>(btns->arrVal->size() - 1)) / static_cast<float>(btns->arrVal->size());
        float cx = x;
        float maxH = 0.0f;
        for (const auto& b : *btns->arrVal) {
            maxH = std::max(maxH, renderNode(canvas, session, b, cx, y, bw, baseDepth, enclosingForm, collectHits, isTopScreen, true));
            cx += bw + gap;
        }
        return maxH;
    }

    // --- Button ---
    if (t == "Button") {
        std::string label = node.getPropString("label", "Button");
        std::string variant = node.getPropString("variant", "primary");
        Color bg = (variant == "danger") ? theme_.danger
                 : (variant == "secondary") ? theme_.secondary : theme_.primary;
        float h = 24.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 5.0f, bg, baseDepth + 0.5f);
        float tw = canvas.measureTextWidth(label, 0.44f);
        float tx = x + std::max(6.0f, (maxW - tw) * 0.5f);
        canvas.drawText(tx, y + 6.0f, 0.44f, theme_.textPrimary,
                        truncateText(canvas, label, 0.44f, maxW - 12.0f), baseDepth + 1.0f);

        if (collectHits) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Button;
            w.bounds = {x, y, maxW, h};
            w.label = label;
            w.formName = enclosingForm;
            const openui::Value* act = node.getProp("action");
            if (act && act->isAction() && act->actVal) {
                w.actions = *act->actVal;
            }
            widgets_.push_back(std::move(w));
        }
        return h;
    }

    // --- Input (opens native 3DS swkbd!) ---
    if (t == "Input") {
        std::string name = node.getPropString("name");
        std::string placeholder = node.getPropString("placeholder", "Tap to type...");
        const openui::Value* valProp = node.getProp("value");
        const openui::Value* rulesProp = node.getProp("rules");
        std::string curVal = resolveBindingOrValue(session, valProp, enclosingForm, name);

        if (rulesProp && !rulesProp->isNull() && !name.empty()) {
            session.setFormField(enclosingForm, name, openui::Value::makeString(curVal), "input", *rulesProp);
        }

        float h = 24.0f;
        auto errIt = session.fieldErrors().find(name);
        bool hasErr = (errIt != session.fieldErrors().end());

        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, {12, 16, 26, 255}, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, hasErr ? theme_.danger : theme_.border, baseDepth);
        std::string shown = curVal.empty() ? placeholder : curVal;
        Color txtCol = curVal.empty() ? theme_.textMuted : theme_.textPrimary;
        canvas.drawText(x + 6.0f, y + 6.0f, 0.42f, txtCol,
                        truncateText(canvas, shown, 0.42f, maxW - 12.0f), baseDepth + 0.3f);

        if (collectHits) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Input;
            w.bounds = {x, y, maxW, h};
            w.label = placeholder;
            w.formName = enclosingForm;
            w.fieldName = name;
            if (valProp && valProp->isBinding() && valProp->bindVal) {
                w.bindingState = valProp->bindVal->stateName;
            }
            if (rulesProp) w.rules = *rulesProp;
            widgets_.push_back(std::move(w));
        }

        if (hasErr) {
            canvas.drawText(x + 2.0f, y + h + 2.0f, 0.34f, theme_.danger, errIt->second, baseDepth);
            h += 12.0f;
        }
        return h;
    }

    // --- Select ---
    if (t == "Select") {
        std::string name = node.getPropString("name");
        const openui::Value* items = node.getProp("items");
        const openui::Value* valProp = node.getProp("value");
        std::string curVal = resolveBindingOrValue(session, valProp, enclosingForm, name);
        std::string curLabel = curVal.empty() ? node.getPropString("placeholder", "Select...") : curVal;

        if (items && items->isArray() && items->arrVal) {
            for (const auto& it : *items->arrVal) {
                if (it.getPropString("value") == curVal) {
                    curLabel = it.getPropString("label", curVal);
                    break;
                }
            }
        }

        float h = 24.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.border, baseDepth);
        canvas.drawText(x + 6.0f, y + 6.0f, 0.42f, theme_.textPrimary,
                        truncateText(canvas, curLabel, 0.42f, maxW - 24.0f), baseDepth + 0.3f);
        canvas.drawText(x + maxW - 14.0f, y + 6.0f, 0.42f, theme_.info, "v", baseDepth + 0.3f);

        if (collectHits && items) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Select;
            w.bounds = {x, y, maxW, h};
            w.formName = enclosingForm;
            w.fieldName = name;
            w.extraData = *items;
            if (valProp && valProp->isBinding() && valProp->bindVal) {
                w.bindingState = valProp->bindVal->stateName;
            }
            widgets_.push_back(std::move(w));
        }
        return h;
    }

    // --- Switch / checkbox ---
    if (t == "Switch") {
        std::string name = node.getPropString("name");
        std::string label = node.getPropString("label");
        std::string desc = node.getPropString("description");
        bool checkbox = (node.getPropString("style") == "checkbox");
        const openui::Value* valProp = node.getProp("value");
        bool on;
        if (valProp && valProp->isBinding() && valProp->bindVal) {
            on = session.getState(valProp->bindVal->stateName).toBoolean();
        } else {
            openui::Value fv = name.empty() ? openui::Value::makeNull() : session.getFormField(enclosingForm, name);
            on = fv.isNull() ? node.getPropBool("defaultValue") : fv.toBoolean();
        }

        float textX = checkbox ? x + 20.0f : x;
        float textW = maxW - (checkbox ? 22.0f : 40.0f);
        auto descLines = desc.empty() ? std::vector<std::string>{} : wrapText(canvas, desc, 0.34f, textW);
        float h = 22.0f + static_cast<float>(descLines.size()) * 11.0f;
        if (checkbox) {
            canvas.drawRoundedRect(x + 1.0f, y + 3.0f, 14.0f, 14.0f, 3.0f, on ? theme_.primary : theme_.surfaceAlt, baseDepth);
            canvas.drawRectOutline(x + 1.0f, y + 3.0f, 14.0f, 14.0f, 1.0f, on ? theme_.primary : theme_.border, baseDepth);
            if (on) {
                canvas.drawLine(x + 4.0f, y + 10.0f, x + 7.0f, y + 13.5f, 2.0f, theme_.textPrimary, baseDepth + 0.5f);
                canvas.drawLine(x + 7.0f, y + 13.5f, x + 12.5f, y + 6.0f, 2.0f, theme_.textPrimary, baseDepth + 0.5f);
            }
        } else {
            float px = x + maxW - 32.0f;
            canvas.drawRoundedRect(px, y + 3.0f, 30.0f, 15.0f, 7.0f, on ? theme_.success : theme_.secondary, baseDepth);
            canvas.drawCircle(on ? (px + 22.0f) : (px + 8.0f), y + 10.5f, 5.5f, theme_.textPrimary, baseDepth + 0.5f);
        }
        canvas.drawText(textX, y + 4.0f, 0.42f, theme_.textPrimary, truncateText(canvas, label, 0.42f, textW), baseDepth);
        float dy = y + 19.0f;
        for (const auto& l : descLines) {
            canvas.drawText(textX, dy, 0.34f, theme_.textMuted, l, baseDepth);
            dy += 11.0f;
        }

        if (collectHits) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Switch;
            w.bounds = {x, y, maxW, h};
            w.label = label;
            w.formName = enclosingForm;
            w.fieldName = name;
            w.extraData = openui::Value::makeBool(on);
            if (valProp && valProp->isBinding() && valProp->bindVal) {
                w.bindingState = valProp->bindVal->stateName;
            }
            widgets_.push_back(std::move(w));
        }
        return h;
    }

    // --- RadioGroup ---
    if (t == "RadioGroup") {
        std::string name = node.getPropString("name");
        const openui::Value* items = node.getProp("items");
        const openui::Value* valProp = node.getProp("value");
        const openui::Value* rulesProp = node.getProp("rules");
        std::string cur = resolveBindingOrValue(session, valProp, enclosingForm, name);
        if (cur.empty()) cur = node.getPropString("defaultValue");
        if (!items || !items->isArray() || !items->arrVal) return 0.0f;

        float cy = y;
        for (const auto& it : *items->arrVal) {
            std::string value = it.getPropString("value");
            std::string label = it.getPropString("label", value);
            std::string desc = it.getPropString("description");
            auto descLines = desc.empty() ? std::vector<std::string>{} : wrapText(canvas, desc, 0.34f, maxW - 24.0f);
            float rowH = 20.0f + static_cast<float>(descLines.size()) * 11.0f;
            bool selected = (value == cur);
            canvas.drawCircle(x + 8.0f, cy + 9.0f, 6.5f, selected ? theme_.primary : theme_.border, baseDepth);
            canvas.drawCircle(x + 8.0f, cy + 9.0f, 5.0f, selected ? theme_.primary : theme_.bgBottom, baseDepth);
            if (selected) canvas.drawCircle(x + 8.0f, cy + 9.0f, 2.5f, theme_.textPrimary, baseDepth + 0.5f);
            canvas.drawText(x + 20.0f, cy + 3.0f, 0.42f, theme_.textPrimary,
                            truncateText(canvas, label, 0.42f, maxW - 24.0f), baseDepth);
            float dy = cy + 17.0f;
            for (const auto& l : descLines) {
                canvas.drawText(x + 20.0f, dy, 0.34f, theme_.textMuted, l, baseDepth);
                dy += 11.0f;
            }
            if (collectHits) {
                InteractiveWidget w;
                w.kind = InteractiveWidget::Kind::Radio;
                w.bounds = {x, cy, maxW, rowH};
                w.label = label;
                w.formName = enclosingForm;
                w.fieldName = name;
                w.extraData = openui::Value::makeString(value);
                if (rulesProp) w.rules = *rulesProp;
                if (valProp && valProp->isBinding() && valProp->bindVal) {
                    w.bindingState = valProp->bindVal->stateName;
                }
                widgets_.push_back(std::move(w));
            }
            cy += rowH + 2.0f;
        }
        return std::max(0.0f, cy - y - 2.0f);
    }

    // --- Slider ---
    if (t == "Slider") {
        std::string name = node.getPropString("name");
        std::string label = node.getPropString("label", name);
        double minV = node.getPropNumber("min", 0.0);
        double maxV = node.getPropNumber("max", 100.0);
        double step = node.getPropNumber("step", 0.0);
        if (step <= 0.0) step = std::max(1.0, (maxV - minV) / 20.0);
        const openui::Value* valProp = node.getProp("value");
        double cur = resolveBindingNumber(session, valProp, enclosingForm, name,
                                          node.getPropNumber("defaultValue", minV));
        float frac = (maxV > minV) ? std::clamp(static_cast<float>((cur - minV) / (maxV - minV)), 0.0f, 1.0f) : 0.0f;

        float h = 28.0f;
        std::string hdr = label + ": " + openui::jsNumberToString(cur);
        canvas.drawText(x, y, 0.38f, theme_.textSecondary, truncateText(canvas, hdr, 0.38f, maxW), baseDepth);
        float ty = y + 16.0f;
        canvas.drawRoundedRect(x, ty, maxW, 6.0f, 3.0f, theme_.surfaceAlt, baseDepth);
        canvas.drawRoundedRect(x, ty, std::max(6.0f, maxW * frac), 6.0f, 3.0f, theme_.primary, baseDepth + 0.5f);
        canvas.drawCircle(x + maxW * frac, ty + 3.0f, 5.5f, theme_.focusRing, baseDepth + 1.0f);

        if (collectHits) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Slider;
            w.bounds = {x, y, maxW, h};
            w.formName = enclosingForm;
            w.fieldName = name;
            if (valProp && valProp->isBinding() && valProp->bindVal) {
                w.bindingState = valProp->bindVal->stateName;
            }
            w.extraData = openui::Value::makeObject({
                {"min", openui::Value::makeNumber(minV)},
                {"max", openui::Value::makeNumber(maxV)},
                {"step", openui::Value::makeNumber(step)},
                {"current", openui::Value::makeNumber(cur)}
            });
            widgets_.push_back(std::move(w));
        }
        return h;
    }

    // --- Unknown component hook (spec section 10) ---
    if (unknownRenderer_) {
        return unknownRenderer_(canvas, c, x, y, maxW, baseDepth);
    }

    float h = 24.0f;
    canvas.drawRoundedRect(x, y, maxW, h, 4.0f, theme_.surfaceAlt, baseDepth);
    canvas.drawRectOutline(x, y, maxW, h, 1.0f, theme_.warning, baseDepth);
    canvas.drawText(x + 6.0f, y + 6.0f, 0.38f, theme_.warning, "[Component: " + t + "]", baseDepth);
    return h;
}

} // namespace openui3ds

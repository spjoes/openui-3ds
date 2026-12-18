// Touch, D-pad and Circle Pad handling, and what happens when a widget is activated.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openui3ds {

using namespace detail;

void Renderer::handleInput(const InputState& input, openui::Session& session, Canvas& canvas) {
    float topViewH = TOP_SCREEN_H - HEADER_H - 8.0f;
    float botViewH = BOTTOM_SCREEN_H - HEADER_H - DOCK_H - 8.0f;
    float maxTopScroll = std::max(0.0f, metrics_.contentHeightTop - topViewH);
    float maxBotScroll = std::max(0.0f, metrics_.contentHeightBottom - botViewH);

    // B closes the calendar or the open Modal
    if ((input.keysDown & InputState::BTN_B) &&
        (datePicker_.open || !activeModalId_.empty() || !activeModalBinding_.empty())) {
        dismissOverlay(session);
        return;
    }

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
        case InteractiveWidget::Kind::DatePicker:
            openDatePicker(w, session);
            break;
        case InteractiveWidget::Kind::DateCell:
            pickDate(w.extraData.toDisplayString(), session);
            break;
        case InteractiveWidget::Kind::DateNav: {
            int m = datePicker_.month + static_cast<int>(w.extraData.toNumber());
            if (m < 1) { m = 12; datePicker_.year -= 1; }
            if (m > 12) { m = 1; datePicker_.year += 1; }
            datePicker_.month = m;
            break;
        }
        case InteractiveWidget::Kind::Dismiss:
            dismissOverlay(session);
            break;
        case InteractiveWidget::Kind::CarouselNav: {
            int count = static_cast<int>(w.extraData.getField("count") ? w.extraData.getField("count")->toNumber() : 0.0);
            int delta = static_cast<int>(w.extraData.getField("delta") ? w.extraData.getField("delta")->toNumber() : 0.0);
            if (count <= 0) break;
            auto it = localTabState_.find(w.id);
            int cur = (it == localTabState_.end()) ? 0 : std::atoi(it->second.c_str());
            const openui::Value* index = w.extraData.getField("index");
            int next = (delta == 0 && index) ? static_cast<int>(index->toNumber())
                                             : ((cur + delta) % count + count) % count;
            localTabState_[w.id] = std::to_string(next);
            topScrollY_ = 0.0f;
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

} // namespace openui3ds

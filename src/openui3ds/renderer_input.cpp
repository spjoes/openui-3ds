// Touch, D-pad and Circle Pad handling, and what happens when a widget is activated.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openui3ds {

using namespace detail;

namespace {
// A Slider widget's range and value, from the extraData the Slider renderer stored
struct SliderRange {
    double minV, maxV, step, cur;
};
SliderRange sliderRange(const InteractiveWidget& w) {
    SliderRange s;
    s.minV = numberField(w.extraData, "min", 0.0);
    s.maxV = numberField(w.extraData, "max", 100.0);
    s.step = numberField(w.extraData, "step", 5.0);
    if (s.step <= 0.0) s.step = 1.0;
    s.cur = numberField(w.extraData, "current", s.minV);
    return s;
}
} // namespace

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
            SliderRange s = sliderRange(fw);
            double cur = s.cur;
            if (input.keysDown & InputState::BTN_LEFT) cur -= s.step;
            if (input.keysDown & InputState::BTN_RIGHT) cur += s.step;
            commitField(session, fw, openui::Value::makeNumber(std::clamp(cur, s.minV, s.maxV)), "slider");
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
            if (MODE_PILL.contains(input.touchX, input.touchY)) {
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
            if (dockCallback_) dockCallback_(static_cast<DockAction>(static_cast<int>(w.extraData.toNumber())));
            break;
        }
        case InteractiveWidget::Kind::Button:
        case InteractiveWidget::Kind::ListItem: {
            if (!w.actions.actions.empty()) {
                session.dispatchAction(w.actions, w.formName);
            } else {
                openui::ActionList defAct;
                defAct.actions.push_back({"ToAssistant", {openui::Value::makeString(w.label)}});
                session.dispatchAction(defAct, w.formName);
            }
            break;
        }
        case InteractiveWidget::Kind::Input: {
            std::string cur = readField(session, w).toDisplayString();
            std::string entered;
            if (canvas.openKeyboard(w.label.empty() ? w.fieldName : w.label, cur, entered)) {
                commitField(session, w, openui::Value::makeString(entered), "input");
            }
            break;
        }
        case InteractiveWidget::Kind::Select: {
            if (!w.extraData.isArray() || !w.extraData.arrVal || w.extraData.arrVal->empty()) break;
            std::string cur = readField(session, w).toDisplayString();
            const auto& items = *w.extraData.arrVal;
            size_t nextIdx = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].getPropString("value") == cur) {
                    nextIdx = (i + 1) % items.size();
                    break;
                }
            }
            commitField(session, w, openui::Value::makeString(items[nextIdx].getPropString("value")), "select");
            break;
        }
        case InteractiveWidget::Kind::Radio: {
            commitField(session, w, openui::Value::makeString(w.extraData.toDisplayString()), "radio");
            break;
        }
        case InteractiveWidget::Kind::Switch: {
            bool cur = w.extraData.isBool() ? w.extraData.boolVal : readField(session, w).toBoolean();
            commitField(session, w, openui::Value::makeBool(!cur), "switch");
            break;
        }
        case InteractiveWidget::Kind::Slider: {
            SliderRange s = sliderRange(w);
            double next = s.minV;
            if (touchX >= 0.0f && w.bounds.w > 10.0f) {
                float t = std::clamp((touchX - w.bounds.x) / w.bounds.w, 0.0f, 1.0f);
                next = s.minV + t * (s.maxV - s.minV);
                next = std::round(next / s.step) * s.step;
            } else {
                next = s.cur + s.step;
                if (next > s.maxV) next = s.minV;
            }
            commitField(session, w, openui::Value::makeNumber(std::clamp(next, s.minV, s.maxV)), "slider");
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
            int count = static_cast<int>(numberField(w.extraData, "count", 0.0));
            int delta = static_cast<int>(numberField(w.extraData, "delta", 0.0));
            if (count <= 0) break;
            auto it = localTabState_.find(w.id);
            int cur = (it == localTabState_.end()) ? 0 : std::atoi(it->second.c_str());
            localTabState_[w.id] = std::to_string(((cur + delta) % count + count) % count);
            topScrollY_ = 0.0f;
            break;
        }
        case InteractiveWidget::Kind::Choice: { // official toggleSelection
            const openui::Value* sel = w.extraData.getField("selected");
            const openui::Value* val = w.extraData.getField("value");
            const openui::Value* type = w.extraData.getField("type");
            bool multiple = w.extraData.getField("multiple") && w.extraData.getField("multiple")->toBoolean();
            std::string v = val ? val->toDisplayString() : "";
            openui::Array next;
            bool was = false;
            if (sel && sel->isArray() && sel->arrVal) {
                for (const auto& e : *sel->arrVal) {
                    if (e.toDisplayString() == v) was = true;
                    else if (multiple) next.push_back(e);
                }
            }
            if (!was) next.push_back(openui::Value::makeString(v));
            openui::Value stored = multiple ? openui::Value::makeArray(std::move(next))
                                 : openui::Value::makeString(was ? "" : v);
            session.setFormField(w.formName, w.fieldName, stored, type ? type->toDisplayString() : "chips", w.rules);
            break;
        }
        case InteractiveWidget::Kind::TableCell: {
            const openui::Value* rowsV = w.extraData.getField("rows");
            std::string op = w.extraData.getField("op") ? w.extraData.getField("op")->toDisplayString() : "";
            if (op == "reset") {
                if (const openui::Value* base = w.extraData.getField("base")) tableEdits_[w.id] = *base;
                break;
            }
            if (op == "save") { // like the official Save Changes: store {id, values}[] under name, then send
                if (rowsV) session.setFormField(w.id, w.id, *rowsV, "EditableTable");
                tableEdits_.erase(w.id);
                openui::ActionList save;
                save.actions.push_back({"ToAssistant", {openui::Value::makeString("Save Changes")}});
                session.dispatchAction(save, w.id);
                break;
            }
            if (!rowsV || !rowsV->isArray() || !rowsV->arrVal) break;
            size_t r = static_cast<size_t>(w.extraData.getField("row")->toNumber());
            size_t c = static_cast<size_t>(w.extraData.getField("col")->toNumber());
            if (r >= rowsV->arrVal->size()) break;
            localTabState_["etable:" + w.id] = std::to_string(r) + "," + std::to_string(c);
            const openui::Value& row = (*rowsV->arrVal)[r];
            const openui::Value* vals = row.getField("values");
            openui::Array values = (vals && vals->isArray() && vals->arrVal) ? *vals->arrVal : openui::Array{};
            if (values.size() <= c) values.resize(c + 1, openui::Value::makeString(""));
            std::string type = w.extraData.getField("type") ? w.extraData.getField("type")->toDisplayString() : "text";
            std::string cur = values[c].toDisplayString();
            const openui::Value* opts = w.extraData.getField("options");
            if (type == "select" && opts && opts->isArray() && opts->arrVal && !opts->arrVal->empty()) {
                size_t next = 0; // cycle to the next option, like Select
                for (size_t i = 0; i < opts->arrVal->size(); ++i) {
                    const openui::Value* ov = (*opts->arrVal)[i].getField("value");
                    if (ov && ov->toDisplayString() == cur) next = (i + 1) % opts->arrVal->size();
                }
                const openui::Value* nv = (*opts->arrVal)[next].getField("value");
                values[c] = openui::Value::makeString(nv ? nv->toDisplayString() : "");
            } else {
                std::string entered;
                std::string hint = w.label + (type == "date-single" ? " (YYYY-MM-DD)" : type == "url" ? " (URL)" : "");
                if (!canvas.openKeyboard(hint, cur, entered)) break;
                char* end = nullptr;
                double num = std::strtod(entered.c_str(), &end);
                bool isNum = type == "number" && !entered.empty() && end && *end == '\0';
                values[c] = isNum ? openui::Value::makeNumber(num) : openui::Value::makeString(entered);
            }
            openui::Object newRow = row.isObject() && row.objVal ? *row.objVal : openui::Object{};
            bool hasValues = false;
            for (auto& kv : newRow) {
                if (kv.first == "values") { kv.second = openui::Value::makeArray(values); hasValues = true; }
            }
            if (!hasValues) newRow.emplace_back("values", openui::Value::makeArray(values));
            openui::Array rows = *rowsV->arrVal;
            rows[r] = openui::Value::makeObject(std::move(newRow));
            tableEdits_[w.id] = openui::Value::makeArray(std::move(rows));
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

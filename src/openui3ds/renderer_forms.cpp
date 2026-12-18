// Form controls for the bottom touchscreen: Form, FormControl, Buttons, Button, Input, DatePicker, Select, Switch,
// RadioGroup, Slider.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openui3ds {

using namespace detail;

std::optional<float> Renderer::renderFormsNode(Canvas& canvas, [[maybe_unused]] openui::Session& session, const openui::Value& node,
        float x, float y, float maxW, float baseDepth,
        [[maybe_unused]] const std::string& enclosingForm, [[maybe_unused]] bool collectHits,
        [[maybe_unused]] bool isTopScreen, [[maybe_unused]] bool insideExplicitBranch) {
    const auto& c = *node.compVal;
    const std::string& t = c.type;
    (void)c;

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

        int rows = std::max(1, static_cast<int>(node.getPropNumber("rows", 1.0)));
        float lineH = canvas.measureTextHeight(0.42f) + 2.0f;
        float h = (rows > 1) ? 10.0f + static_cast<float>(rows) * lineH : 24.0f;
        auto errIt = session.fieldErrors().find(name);
        bool hasErr = (errIt != session.fieldErrors().end());

        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, {12, 16, 26, 255}, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, hasErr ? theme_.danger : theme_.border, baseDepth);
        std::string shown = curVal.empty() ? placeholder : curVal;
        Color txtCol = curVal.empty() ? theme_.textMuted : theme_.textPrimary;
        if (rows > 1) { // TextArea: wrap over several lines, the last one cut short with ".."
            auto lines = wrapText(canvas, shown, 0.42f, maxW - 12.0f);
            for (int li = 0; li < rows && li < static_cast<int>(lines.size()); ++li) {
                std::string l = lines[li];
                if (li == rows - 1 && static_cast<int>(lines.size()) > rows) l = truncateText(canvas, l + " ...", 0.42f, maxW - 12.0f);
                canvas.drawText(x + 6.0f, y + 5.0f + static_cast<float>(li) * lineH, 0.42f, txtCol, l, baseDepth + 0.3f);
            }
        } else {
            canvas.drawText(x + 6.0f, y + 6.0f, 0.42f, txtCol,
                            truncateText(canvas, shown, 0.42f, maxW - 12.0f), baseDepth + 0.3f);
        }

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

    // --- DatePicker: a field that opens the calendar overlay ---
    if (t == "DatePicker") {
        std::string name = node.getPropString("name");
        bool range = (node.getPropString("mode") == "range");
        const openui::Value* valProp = node.getProp("value");
        const openui::Value* rulesProp = node.getProp("rules");
        openui::Value cur;
        if (valProp && valProp->isBinding() && valProp->bindVal) cur = session.getState(valProp->bindVal->stateName);
        else if (!name.empty()) cur = session.getFormField(enclosingForm, name);
        if (cur.isNull() && valProp && !valProp->isBinding()) cur = *valProp;
        if (rulesProp && !rulesProp->isNull() && !name.empty()) {
            session.setFormField(enclosingForm, name, cur, "datepicker", *rulesProp);
        }
        std::string shown = describeDateValue(cur);
        bool empty = shown.empty();
        if (empty) shown = range ? "Pick a date range" : "Pick a date";

        auto errIt = session.fieldErrors().find(name);
        bool hasErr = (errIt != session.fieldErrors().end());
        float h = 24.0f;
        canvas.drawRoundedRect(x, y, maxW, h, 4.0f, {12, 16, 26, 255}, baseDepth);
        canvas.drawRectOutline(x, y, maxW, h, 1.0f, hasErr ? theme_.danger : theme_.border, baseDepth);
        // calendar icon
        float ix = x + 6.0f, iy = y + 6.0f;
        canvas.drawRect(ix, iy + 1.0f, 13.0f, 11.0f, theme_.info, baseDepth + 0.3f);
        canvas.drawRect(ix + 1.0f, iy + 4.0f, 11.0f, 7.0f, Color{12, 16, 26, 255}, baseDepth + 0.3f);
        canvas.drawRect(ix + 3.0f, iy - 1.0f, 2.0f, 3.0f, theme_.info, baseDepth + 0.3f);
        canvas.drawRect(ix + 8.0f, iy - 1.0f, 2.0f, 3.0f, theme_.info, baseDepth + 0.3f);
        canvas.drawText(x + 25.0f, y + 6.0f, 0.42f, empty ? theme_.textMuted : theme_.textPrimary,
                        truncateText(canvas, shown, 0.42f, maxW - 31.0f), baseDepth + 0.3f);

        if (collectHits) {
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::DatePicker;
            w.bounds = {x, y, maxW, h};
            w.label = shown;
            w.formName = enclosingForm;
            w.fieldName = name;
            w.extraData = openui::Value::makeString(range ? "range" : "single");
            if (valProp && valProp->isBinding() && valProp->bindVal) w.bindingState = valProp->bindVal->stateName;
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

    return std::nullopt;
}

} // namespace openui3ds

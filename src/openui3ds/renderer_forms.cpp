// Form controls for the bottom touchscreen: Form, FormControl, Buttons, Button (and IconButton), Input, DatePicker,
// Select, Switch, RadioGroup, Slider, ChoiceGroup (Chips / OptionCards), and EditableTable (table on top, editor below).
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

    // --- Button (an IconButton is an icon square or circle, with its name beside it) ---
    if (t == "Button") {
        std::string label = node.getPropString("label", "Button");
        std::string variant = node.getPropString("variant", "primary");
        std::string icon = node.getPropString("icon");
        Color bg = (variant == "danger") ? theme_.danger
                 : (variant == "secondary") ? theme_.secondary : theme_.primary;
        float h = 24.0f;
        if (!icon.empty()) {
            std::string size = node.getPropString("size");
            h = (size == "extra-small") ? 18.0f : (size == "small") ? 22.0f : (size == "large") ? 30.0f : 26.0f;
            if (node.getPropString("shape") == "circle") canvas.drawCircle(x + h * 0.5f, y + h * 0.5f, h * 0.5f, bg, baseDepth + 0.5f);
            else canvas.drawRoundedRect(x, y, h, h, 5.0f, bg, baseDepth + 0.5f);
            drawIcon(canvas, icon, "", x + h * 0.5f, y + h * 0.5f, h * 0.6f, theme_.textPrimary, baseDepth + 1.0f);
            if (maxW - h - 6.0f > 24.0f) {
                canvas.drawText(x + h + 6.0f, y + (h - canvas.measureTextHeight(0.38f)) * 0.5f, 0.38f, theme_.textSecondary,
                                truncateText(canvas, label, 0.38f, maxW - h - 6.0f), baseDepth);
            }
        } else {
            canvas.drawRoundedRect(x, y, maxW, h, 5.0f, bg, baseDepth + 0.5f);
            float tw = canvas.measureTextWidth(label, 0.44f);
            float tx = x + std::max(6.0f, (maxW - tw) * 0.5f);
            canvas.drawText(tx, y + 6.0f, 0.44f, theme_.textPrimary,
                            truncateText(canvas, label, 0.44f, maxW - 12.0f), baseDepth + 1.0f);
        }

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

    // --- ChoiceGroup: Chips (wrapping pills) or OptionCards (a two-column grid of cards) ---
    if (t == "ChoiceGroup") {
        std::string name = node.getPropString("name");
        bool multiple = node.getPropBool("multiple");
        bool cards = (node.getPropString("style") == "cards");
        const openui::Value* items = node.getProp("items");
        const openui::Value* rulesProp = node.getProp("rules");
        std::string compType = cards ? "OptionCards" : "Chips";
        if (!items || !items->isArray() || !items->arrVal) return 0.0f;

        // Official selection rules: the stored value, else defaultValue; a string for single, string[] for multiple
        auto toList = [](const openui::Value& v) {
            std::vector<std::string> out;
            if (v.isArray() && v.arrVal) {
                for (const auto& e : *v.arrVal) if (e.isString() && !e.strVal.empty()) out.push_back(e.strVal);
            } else if (v.isString() && !v.strVal.empty()) {
                out.push_back(v.strVal);
            }
            return out;
        };
        auto toStored = [&](const std::vector<std::string>& sel) {
            if (!multiple) return openui::Value::makeString(sel.empty() ? "" : sel[0]);
            openui::Array a;
            for (const auto& v : sel) a.push_back(openui::Value::makeString(v));
            return openui::Value::makeArray(std::move(a));
        };
        const openui::Value* defProp = node.getProp("defaultValue");
        openui::Value stored = name.empty() ? openui::Value::makeNull() : session.getFormField(enclosingForm, name);
        bool hasRules = rulesProp && !rulesProp->isNull();
        if (stored.isNull() && !name.empty() && (defProp || hasRules)) { // hydrate, so the form and its rules see it
            stored = toStored(defProp ? toList(*defProp) : std::vector<std::string>{});
            session.setFormField(enclosingForm, name, stored, compType, hasRules ? *rulesProp : openui::Value::makeNull());
        }
        std::vector<std::string> sel = toList(stored);
        if (!multiple && sel.size() > 1) sel.resize(1);
        openui::Array selArr;
        for (const auto& v : sel) selArr.push_back(openui::Value::makeString(v));
        openui::Value selVal = openui::Value::makeArray(std::move(selArr));

        auto addWidget = [&](const openui::Value& it, const Rect& r) {
            if (!collectHits || it.getPropBool("disabled")) return;
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::Choice;
            w.bounds = r;
            w.label = it.getPropString("label");
            w.formName = enclosingForm;
            w.fieldName = name;
            if (rulesProp) w.rules = *rulesProp;
            w.extraData = openui::Value::makeObject({{"value", openui::Value::makeString(it.getPropString("value"))},
                                                     {"multiple", openui::Value::makeBool(multiple)},
                                                     {"selected", selVal},
                                                     {"type", openui::Value::makeString(compType)}});
            widgets_.push_back(std::move(w));
        };
        auto isSel = [&](const openui::Value& it) {
            return std::find(sel.begin(), sel.end(), it.getPropString("value")) != sel.end();
        };

        float cy = y;
        if (!cards) {
            float cx = x, chipH = 22.0f;
            for (const auto& it : *items->arrVal) {
                if (!it.isComponent()) continue;
                std::string label = it.getPropString("label");
                bool on = isSel(it), disabled = it.getPropBool("disabled");
                std::string glyph = on ? "check" : it.getPropString("icon");
                float cw = std::min(maxW, canvas.measureTextWidth(label, 0.40f) + 16.0f + (glyph.empty() ? 0.0f : 13.0f));
                if (cx + cw > x + maxW && cx > x) { cx = x; cy += chipH + 4.0f; }
                canvas.drawRoundedRect(cx, cy, cw, chipH, chipH * 0.5f, on ? theme_.primary : theme_.surfaceAlt, baseDepth);
                Color fg = disabled ? theme_.textMuted : theme_.textPrimary;
                float tx = cx + 8.0f;
                if (!glyph.empty()) {
                    drawIcon(canvas, glyph, "", tx + 5.0f, cy + chipH * 0.5f, 10.0f, fg, baseDepth + 0.5f);
                    tx += 13.0f;
                }
                canvas.drawText(tx, cy + 5.0f, 0.40f, fg, truncateText(canvas, label, 0.40f, cx + cw - tx - 6.0f), baseDepth + 0.5f);
                addWidget(it, {cx, cy, cw, chipH});
                cx += cw + 4.0f;
            }
            cy += chipH;
        } else {
            const auto& list = *items->arrVal;
            float gap = 6.0f, cw = (maxW - gap) * 0.5f, innerW = cw - 30.0f;
            auto cardH = [&](const openui::Value& it) {
                bool top = !it.getPropString("icon").empty() || !it.getPropString("src").empty();
                float h = 10.0f + (top ? 26.0f : 0.0f);
                h += static_cast<float>(std::min<size_t>(2, std::max<size_t>(1, wrapText(canvas, it.getPropString("label"), 0.40f, innerW).size()))) * 14.0f;
                std::string sub = it.getPropString("subtitle");
                if (!sub.empty()) h += static_cast<float>(std::min<size_t>(2, wrapText(canvas, sub, 0.34f, innerW).size())) * 11.0f;
                return std::max(34.0f, h);
            };
            for (size_t r = 0; r < list.size(); r += 2) {
                float rowH = cardH(list[r]);
                if (r + 1 < list.size()) rowH = std::max(rowH, cardH(list[r + 1]));
                for (size_t i = r; i < std::min(list.size(), r + 2); ++i) {
                    const auto& it = list[i];
                    float cx = x + static_cast<float>(i - r) * (cw + gap);
                    bool on = isSel(it), disabled = it.getPropBool("disabled");
                    canvas.drawRoundedRect(cx, cy, cw, rowH, 5.0f, on ? Color{30, 44, 72, 255} : theme_.surface, baseDepth);
                    canvas.drawRectOutline(cx, cy, cw, rowH, on ? 1.5f : 1.0f, on ? theme_.primary : theme_.border, baseDepth);
                    // radio dot (single) or checkbox (multiple) in the top-right corner
                    float mx = cx + cw - 14.0f, my = cy + 6.0f;
                    if (multiple) {
                        canvas.drawRoundedRect(mx, my, 9.0f, 9.0f, 2.0f, on ? theme_.primary : theme_.surfaceAlt, baseDepth + 0.3f);
                        if (on) drawIcon(canvas, "check", "", mx + 4.5f, my + 4.5f, 8.0f, theme_.textPrimary, baseDepth + 0.5f);
                    } else {
                        canvas.drawCircle(mx + 4.5f, my + 4.5f, 5.0f, on ? theme_.primary : theme_.border, baseDepth + 0.3f);
                        canvas.drawCircle(mx + 4.5f, my + 4.5f, on ? 2.0f : 3.8f, on ? theme_.textPrimary : theme_.surface, baseDepth + 0.5f);
                    }
                    float ty = cy + 6.0f;
                    if (!it.getPropString("src").empty()) {
                        drawImageFit(canvas, it.getPropString("src"), cx + 6.0f, ty, 22.0f, 22.0f, baseDepth + 0.3f);
                        ty += 26.0f;
                    } else if (!it.getPropString("icon").empty()) {
                        drawIconBadge(canvas, it.getPropString("icon"), "", "soft", cx + 6.0f, ty, 22.0f, baseDepth + 0.3f);
                        ty += 26.0f;
                    }
                    ty += drawWrapped(canvas, it.getPropString("label"), cx + 6.0f, ty, innerW + 18.0f, 0.40f,
                                      disabled ? theme_.textMuted : theme_.textPrimary, baseDepth + 0.5f, true, 2);
                    drawWrapped(canvas, it.getPropString("subtitle"), cx + 6.0f, ty, innerW + 18.0f, 0.34f,
                                theme_.textMuted, baseDepth + 0.5f, false, 2);
                    addWidget(it, {cx, cy, cw, rowH});
                }
                cy += rowH + gap;
            }
            cy -= gap;
        }
        auto errIt = session.fieldErrors().find(name);
        if (errIt != session.fieldErrors().end()) {
            canvas.drawText(x + 2.0f, cy + 2.0f, 0.34f, theme_.danger, errIt->second, baseDepth);
            cy += 14.0f;
        }
        return cy - y;
    }

    // --- EditableTable: the table on the top screen (edited cells amber, the picked cell outlined);
    //     on the touchscreen the same grid with tappable cells, plus Reset and Save Changes ---
    if (t == "EditableTable") {
        std::string name = node.getPropString("name", "table");
        const openui::Value* cols = node.getProp("columns");
        if (!cols || !cols->isArray() || !cols->arrVal || cols->arrVal->empty()) return 0.0f;
        const auto& colList = *cols->arrVal;
        std::vector<std::string> headers;
        std::vector<float> hints;
        for (const auto& col : colList) {
            const openui::Value* hdr = col.getField("header");
            const openui::Value* key = col.getField("key");
            const openui::Value* wd = col.getField("width");
            std::string h = hdr ? hdr->toDisplayString() : "";
            headers.push_back(!h.empty() ? h : key ? key->toDisplayString() : "");
            hints.push_back(wd ? static_cast<float>(wd->toNumber()) : 0.0f);
        }
        openui::Value rows = editableTableRows(node, session);
        openui::Value saved = session.getFormField(name, name);
        const openui::Value* data = node.getProp("data");
        openui::Value base = saved.isArray() ? saved : (data && data->isArray()) ? *data : openui::Value::makeArray();
        size_t nRows = (rows.isArray() && rows.arrVal) ? rows.arrVal->size() : 0;

        auto cellAt = [](const openui::Value& rs, size_t r, size_t c) -> const openui::Value* {
            if (!rs.isArray() || !rs.arrVal || r >= rs.arrVal->size()) return nullptr;
            const openui::Value* vals = (*rs.arrVal)[r].getField("values");
            return (vals && vals->isArray() && vals->arrVal && c < vals->arrVal->size()) ? &(*vals->arrVal)[c] : nullptr;
        };
        auto shown = [&](const openui::Value* v, size_t c) {
            std::string s = v ? v->toDisplayString() : "";
            if (const openui::Value* opts = colList[c].getField("options"); opts && opts->isArray() && opts->arrVal) {
                for (const auto& o : *opts->arrVal) {
                    const openui::Value* ov = o.getField("value");
                    const openui::Value* ol = o.getField("label");
                    if (ov && ol && ov->toDisplayString() == s) return ol->toDisplayString();
                }
            }
            return s;
        };
        size_t changed = 0;
        auto isChanged = [&](size_t r, size_t c) {
            const openui::Value* a = cellAt(rows, r, c);
            const openui::Value* b = cellAt(base, r, c);
            return (a ? a->toJson() : "") != (b ? b->toJson() : "");
        };
        for (size_t r = 0; r < nRows; ++r) for (size_t c = 0; c < colList.size(); ++c) changed += isChanged(r, c) ? 1 : 0;
        int selR = -1, selC = -1;
        if (auto it = localTabState_.find("etable:" + name); it != localTabState_.end()) {
            std::sscanf(it->second.c_str(), "%d,%d", &selR, &selC);
        }
        auto cell = [&](size_t r, size_t c) {
            return GridCell{shown(cellAt(rows, r, c), c), isChanged(r, c) ? theme_.warning : theme_.textPrimary,
                            static_cast<int>(r) == selR && static_cast<int>(c) == selC};
        };
        auto colW = tableColumnWidths(hints, maxW);

        if (isTopScreen) {
            float h = drawTableGrid(canvas, theme_, x, y, colW, headers, nRows, 16.0f, baseDepth, cell);
            if (changed > 0) {
                canvas.drawText(x, y + h + 3.0f, 0.36f, theme_.warning,
                                std::to_string(changed) + (changed == 1 ? " unsaved change" : " unsaved changes"), baseDepth);
                h += 16.0f;
            }
            return h;
        }

        float cy = y;
        canvas.drawText(x, cy, 0.36f, theme_.textSecondary, "Tap a cell to edit it", baseDepth);
        cy += 13.0f;
        const float rowH = 20.0f;
        float gh = drawTableGrid(canvas, theme_, x, cy, colW, headers, nRows, rowH, baseDepth, cell);
        auto addCellWidget = [&](const Rect& r, const std::string& label, openui::Object extra) {
            if (!collectHits) return;
            InteractiveWidget w;
            w.kind = InteractiveWidget::Kind::TableCell;
            w.bounds = r;
            w.id = name;
            w.label = label;
            extra.emplace_back("rows", rows);
            extra.emplace_back("base", base);
            w.extraData = openui::Value::makeObject(std::move(extra));
            widgets_.push_back(std::move(w));
        };
        for (size_t r = 0; r < nRows; ++r) {
            float cx = x;
            for (size_t c = 0; c < colList.size(); ++c) {
                const openui::Value* type = colList[c].getField("type");
                const openui::Value* opts = colList[c].getField("options");
                addCellWidget({cx, cy + rowH * static_cast<float>(r + 1), colW[c], rowH}, headers[c],
                              {{"op", openui::Value::makeString("edit")},
                               {"row", openui::Value::makeNumber(static_cast<double>(r))},
                               {"col", openui::Value::makeNumber(static_cast<double>(c))},
                               {"type", type ? *type : openui::Value::makeString("text")},
                               {"options", opts ? *opts : openui::Value::makeNull()}});
                cx += colW[c];
            }
        }
        cy += gh + 6.0f;
        float bw = (maxW - 6.0f) * 0.5f, bh = 24.0f;
        std::string saveLabel = changed ? "Save Changes (" + std::to_string(changed) + ")" : "Save Changes";
        for (int i = 0; i < 2; ++i) {
            float bx = x + static_cast<float>(i) * (bw + 6.0f);
            std::string label = i == 0 ? "Reset" : saveLabel;
            canvas.drawRoundedRect(bx, cy, bw, bh, 5.0f, i == 0 ? theme_.secondary : theme_.primary, baseDepth + 0.5f);
            float tw = canvas.measureTextWidth(label, 0.42f);
            canvas.drawText(bx + std::max(6.0f, (bw - tw) * 0.5f), cy + 6.0f, 0.42f, theme_.textPrimary,
                            truncateText(canvas, label, 0.42f, bw - 12.0f), baseDepth + 1.0f);
            addCellWidget({bx, cy, bw, bh}, label, {{"op", openui::Value::makeString(i == 0 ? "reset" : "save")}});
        }
        return cy + bh - y;
    }

    return std::nullopt;
}

openui::Value Renderer::editableTableRows(const openui::Value& table, openui::Session& session) const {
    std::string name = table.getPropString("name", "table");
    if (auto it = tableEdits_.find(name); it != tableEdits_.end()) return it->second;
    openui::Value saved = session.getFormField(name, name);
    if (saved.isArray()) return saved;
    const openui::Value* data = table.getProp("data");
    return (data && data->isArray()) ? *data : openui::Value::makeArray();
}

} // namespace openui3ds

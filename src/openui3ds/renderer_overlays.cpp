// Overlays drawn above the page: Modal dialogs (both screens) and the DatePicker calendar.
#include "openui3ds/renderer.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace openui3ds {

using namespace detail;

namespace {

const char* const MONTHS[12] = {"January", "February", "March", "April", "May", "June", "July",
                                "August", "September", "October", "November", "December"};

bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int daysInMonth(int y, int m) {
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && isLeap(y)) ? 29 : days[m - 1];
}

// 0 = Sunday (Sakamoto's method)
int weekday(int y, int m, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

std::string formatDate(int y, int m, int d) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
    return buf;
}

bool parseDate(const std::string& s, int& y, int& m, int& d) {
    if (s.size() < 10 || std::sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return false;
    return y > 0 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

std::string today() {
    std::time_t now = std::time(nullptr);
    std::tm* tm = std::localtime(&now);
    if (!tm) return "2026-01-01";
    return formatDate(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
}

bool modalIsOpen(const openui::Value& modal, const openui::Session& session) {
    const openui::Value* o = modal.getProp("open");
    if (!o) return false;
    openui::Value v = (o->isBinding() && o->bindVal) ? session.getState(o->bindVal->stateName) : *o;
    return v.isBool() ? v.boolVal : (v.isString() && v.strVal == "true");
}

} // namespace

namespace detail {

// Text shown for a DatePicker value: "2026-12-20", or "2026-12-20 to 2026-12-24" for a range.
std::string describeDateValue(const openui::Value& v) {
    if (v.isObject()) {
        const openui::Value* from = v.getField("from");
        const openui::Value* to = v.getField("to");
        std::string f = (from && !from->isNull()) ? from->toDisplayString() : "";
        std::string t = (to && !to->isNull()) ? to->toDisplayString() : "";
        if (f.empty()) return "";
        return t.empty() ? f : (f + " to " + t);
    }
    return v.isNull() ? "" : v.toDisplayString();
}

} // namespace detail

const openui::Value* Renderer::findOpenModal(const openui::Value& node, const openui::Session& session) const {
    if (node.isArray() && node.arrVal) {
        for (const auto& item : *node.arrVal) {
            if (const openui::Value* m = findOpenModal(item, session)) return m;
        }
        return nullptr;
    }
    if (!node.isComponent() || !node.compVal) return nullptr;
    if (node.compVal->type == "Modal") {
        const openui::Value* o = node.getProp("open");
        bool literal = !(o && o->isBinding());
        if (modalIsOpen(node, session) && !(literal && dismissedModals_.count(node.compVal->statementId))) {
            return &node;
        }
    }
    for (const auto& kv : node.compVal->props) {
        if (const openui::Value* m = findOpenModal(kv.second, session)) return m;
    }
    return nullptr;
}

void Renderer::renderModalOverlay(Canvas& canvas, openui::Session& session, const openui::Value& modal, bool isTopScreen) {
    float screenW = isTopScreen ? TOP_SCREEN_W : BOTTOM_SCREEN_W;
    float areaTop = HEADER_H;
    float areaBottom = isTopScreen ? TOP_SCREEN_H : (BOTTOM_SCREEN_H - DOCK_H);
    float areaH = areaBottom - areaTop;
    Rect areaClip{0.0f, areaTop, screenW, areaH};

    canvas.setClip(areaClip);
    canvas.drawRect(0.0f, areaTop, screenW, areaH, Color{0, 0, 0, 150}, 0.0f);

    std::string size = modal.getPropString("size", "md");
    float w = isTopScreen ? (size == "sm" ? 280.0f : size == "lg" ? 384.0f : 340.0f) : (screenW - 16.0f);
    // On the top screen the dialog floats well in front of the page in 3D
    float depth = isTopScreen ? theme_.depthElevated + 3.0f : 0.0f;
    float innerW = w - 16.0f;

    std::vector<const openui::Value*> kids;
    if (const openui::Value* ch = modal.getProp("children"); ch && ch->isArray() && ch->arrVal) {
        for (const auto& c : *ch->arrVal) {
            if (hasContentForScreen(c, session, isTopScreen, false)) kids.push_back(&c);
        }
    }

    float headH = 24.0f;
    float contentH = 0.0f;
    for (size_t i = 0; i < kids.size(); ++i) {
        if (i > 0) contentH += 6.0f;
        contentH += measureNodeHeight(canvas, session, *kids[i], innerW, "", isTopScreen, false);
    }
    bool closeButton = !isTopScreen && kids.empty();
    if (closeButton) contentH = 26.0f;
    if (isTopScreen && kids.empty()) contentH = canvas.measureTextHeight(0.40f) + 2.0f;
    float h = std::min(areaH - 12.0f, headH + contentH + 10.0f);
    float x = (screenW - w) * 0.5f;
    float y = areaTop + std::max(6.0f, (areaH - h) * 0.5f);

    canvas.drawRoundedRect(x, y, w, h, 6.0f, theme_.surface, depth);
    canvas.drawRectOutline(x, y, w, h, 1.0f, theme_.primary, depth);
    canvas.drawRect(x, y + headH, w, 1.0f, theme_.border, depth);
    std::string title = modal.getPropString("title");
    canvas.drawText(x + 8.0f, y + 6.0f, 0.48f, theme_.textPrimary,
                    truncateText(canvas, title, 0.48f, w - (isTopScreen ? 16.0f : 44.0f)), depth + 0.5f);

    if (!isTopScreen) {
        Rect xr{x + w - 28.0f, y + 3.0f, 24.0f, 18.0f};
        canvas.drawRoundedRect(xr.x, xr.y, xr.w, xr.h, 4.0f, theme_.surfaceAlt, 0.0f);
        canvas.drawLine(xr.x + 8.0f, xr.y + 5.0f, xr.x + 16.0f, xr.y + 13.0f, 1.5f, theme_.textPrimary, 0.0f);
        canvas.drawLine(xr.x + 16.0f, xr.y + 5.0f, xr.x + 8.0f, xr.y + 13.0f, 1.5f, theme_.textPrimary, 0.0f);
        InteractiveWidget dw;
        dw.kind = InteractiveWidget::Kind::Dismiss;
        dw.bounds = xr;
        dw.label = "Close";
        widgets_.push_back(std::move(dw));
    }

    canvas.setClip({x, y + headH, w, h - headH});
    float cy = y + headH + 6.0f;
    for (const auto* k : kids) {
        float kh = renderNode(canvas, session, *k, x + 8.0f, cy, innerW, depth + 0.5f, "", !isTopScreen, isTopScreen, false);
        if (kh > 0.0f) cy += kh + 6.0f;
    }
    if (isTopScreen && kids.empty()) {
        canvas.drawText(x + 8.0f, cy, 0.40f, theme_.textSecondary, "Continue on the touch screen.", depth + 0.5f);
    }
    if (closeButton) {
        Rect br{x + 8.0f, cy, innerW, 24.0f};
        canvas.drawRoundedRect(br.x, br.y, br.w, br.h, 5.0f, theme_.secondary, 0.0f);
        float tw = canvas.measureTextWidth("Close", 0.44f);
        canvas.drawText(br.x + (br.w - tw) * 0.5f, br.y + 6.0f, 0.44f, theme_.textPrimary, "Close", 0.0f);
        InteractiveWidget dw;
        dw.kind = InteractiveWidget::Kind::Dismiss;
        dw.bounds = br;
        dw.label = "Close";
        widgets_.push_back(std::move(dw));
    }
    canvas.setClip(areaClip);
}

void Renderer::renderDatePickerOverlay(Canvas& canvas, openui::Session& session, bool isTopScreen) {
    openui::Value cur = datePicker_.bindingState.empty()
                        ? session.getFormField(datePicker_.formName, datePicker_.fieldName)
                        : session.getState(datePicker_.bindingState);

    if (isTopScreen) {
        // Top screen: what's selected so far, large
        float areaH = TOP_SCREEN_H - HEADER_H;
        canvas.drawRect(0.0f, HEADER_H, TOP_SCREEN_W, areaH, Color{0, 0, 0, 150}, 0.0f);
        float w = 300.0f, h = 86.0f;
        float x = (TOP_SCREEN_W - w) * 0.5f, y = HEADER_H + (areaH - h) * 0.5f;
        float depth = theme_.depthElevated + 3.0f;
        canvas.drawRoundedRect(x, y, w, h, 6.0f, theme_.surface, depth);
        canvas.drawRectOutline(x, y, w, h, 1.0f, theme_.primary, depth);
        canvas.drawText(x + 10.0f, y + 8.0f, 0.42f, theme_.textSecondary,
                        datePicker_.range ? "Choose a date range" : "Choose a date", depth + 0.5f);
        std::string big, small;
        if (datePicker_.range && !datePicker_.rangeStart.empty()) {
            big = datePicker_.rangeStart + " to ...";
            small = "Now tap the last day.";
        } else {
            big = describeDateValue(cur);
            small = big.empty() ? "Tap a day on the touch screen." : "Tap a day to change it. [B] closes.";
            if (big.empty()) big = "No date yet";
        }
        canvas.drawText(x + 10.0f, y + 28.0f, 0.62f, theme_.textPrimary,
                        truncateText(canvas, big, 0.62f, w - 20.0f), depth + 1.0f);
        canvas.drawText(x + 10.0f, y + 62.0f, 0.38f, theme_.textMuted, small, depth + 0.5f);
        return;
    }

    float y0 = HEADER_H;
    float areaH = BOTTOM_SCREEN_H - HEADER_H - DOCK_H;
    float W = BOTTOM_SCREEN_W;
    canvas.setClip({0.0f, y0, W, areaH});
    canvas.drawRect(0.0f, y0, W, areaH, theme_.bgBottom, 0.0f);

    auto button = [&](Rect r, InteractiveWidget::Kind kind, openui::Value extra, const std::string& label) {
        canvas.drawRoundedRect(r.x, r.y, r.w, r.h, 4.0f, theme_.surfaceAlt, 0.0f);
        InteractiveWidget w;
        w.kind = kind;
        w.bounds = r;
        w.label = label;
        w.extraData = std::move(extra);
        widgets_.push_back(std::move(w));
    };

    // Header: < Month Year >  [x]
    Rect prev{6.0f, y0 + 3.0f, 28.0f, 20.0f};
    Rect next{W - 64.0f, y0 + 3.0f, 28.0f, 20.0f};
    Rect close{W - 32.0f, y0 + 3.0f, 26.0f, 20.0f};
    button(prev, InteractiveWidget::Kind::DateNav, openui::Value::makeNumber(-1), "Previous month");
    canvas.drawTriangle(prev.x + 17.0f, prev.y + 5.0f, prev.x + 17.0f, prev.y + 15.0f, prev.x + 10.0f, prev.y + 10.0f, theme_.textPrimary, 0.0f);
    button(next, InteractiveWidget::Kind::DateNav, openui::Value::makeNumber(1), "Next month");
    canvas.drawTriangle(next.x + 11.0f, next.y + 5.0f, next.x + 11.0f, next.y + 15.0f, next.x + 18.0f, next.y + 10.0f, theme_.textPrimary, 0.0f);
    button(close, InteractiveWidget::Kind::Dismiss, openui::Value::makeNull(), "Close");
    canvas.drawLine(close.x + 9.0f, close.y + 6.0f, close.x + 17.0f, close.y + 14.0f, 1.5f, theme_.textPrimary, 0.0f);
    canvas.drawLine(close.x + 17.0f, close.y + 6.0f, close.x + 9.0f, close.y + 14.0f, 1.5f, theme_.textPrimary, 0.0f);

    std::string title = std::string(MONTHS[datePicker_.month - 1]) + " " + std::to_string(datePicker_.year);
    float titleCenter = (prev.x + prev.w + next.x) * 0.5f;
    float tw = canvas.measureTextWidth(title, 0.48f);
    canvas.drawText(titleCenter - tw * 0.5f, y0 + 6.0f, 0.48f, theme_.textPrimary, title, 0.0f);

    // Weekday labels and the day grid (always 6 rows so the layout doesn't jump)
    float gx = 6.0f, cellW = (W - 12.0f) / 7.0f, cellH = 25.0f;
    float wy = y0 + 28.0f;
    static const char* const DAYS[7] = {"S", "M", "T", "W", "T", "F", "S"};
    for (int i = 0; i < 7; ++i) {
        float lw = canvas.measureTextWidth(DAYS[i], 0.36f);
        canvas.drawText(gx + cellW * (static_cast<float>(i) + 0.5f) - lw * 0.5f, wy, 0.36f, theme_.textMuted, DAYS[i], 0.0f);
    }

    std::string selFrom, selTo;
    if (cur.isObject()) {
        if (const openui::Value* f = cur.getField("from")) selFrom = f->isNull() ? "" : f->toDisplayString();
        if (const openui::Value* t = cur.getField("to")) selTo = t->isNull() ? "" : t->toDisplayString();
    } else if (!cur.isNull()) {
        selFrom = cur.toDisplayString();
    }
    if (datePicker_.range && !datePicker_.rangeStart.empty()) {
        selFrom = datePicker_.rangeStart;
        selTo.clear();
    }
    std::string todayStr = today();

    int firstCol = weekday(datePicker_.year, datePicker_.month, 1);
    int ndays = daysInMonth(datePicker_.year, datePicker_.month);
    float gy = wy + 13.0f;
    for (int d = 1; d <= ndays; ++d) {
        int idx = firstCol + d - 1;
        Rect r{gx + cellW * static_cast<float>(idx % 7) + 1.0f, gy + cellH * static_cast<float>(idx / 7) + 1.0f,
               cellW - 2.0f, cellH - 2.0f};
        std::string date = formatDate(datePicker_.year, datePicker_.month, d);
        bool isEnd = (date == selFrom || date == selTo);
        bool inRange = !selFrom.empty() && !selTo.empty() && date > selFrom && date < selTo;
        if (isEnd) canvas.drawRoundedRect(r.x, r.y, r.w, r.h, 4.0f, theme_.primary, 0.0f);
        else if (inRange) canvas.drawRect(r.x - 1.0f, r.y, r.w + 2.0f, r.h, theme_.primary.withAlpha(70), 0.0f);
        if (date == todayStr && !isEnd) canvas.drawRectOutline(r.x, r.y, r.w, r.h, 1.0f, theme_.info, 0.0f);
        std::string label = std::to_string(d);
        float lw = canvas.measureTextWidth(label, 0.42f);
        Color col = isEnd ? theme_.textPrimary : ((idx % 7 == 0 || idx % 7 == 6) ? theme_.textSecondary : theme_.textPrimary);
        canvas.drawText(r.x + (r.w - lw) * 0.5f, r.y + 5.0f, 0.42f, col, label, 0.0f);

        InteractiveWidget w;
        w.kind = InteractiveWidget::Kind::DateCell;
        w.bounds = r;
        w.label = date;
        w.extraData = openui::Value::makeString(date);
        widgets_.push_back(std::move(w));
    }
}

void Renderer::openDatePicker(const InteractiveWidget& w, openui::Session& session) {
    datePicker_ = DatePickerOverlay{};
    datePicker_.open = true;
    datePicker_.range = (w.extraData.toDisplayString() == "range");
    datePicker_.formName = w.formName;
    datePicker_.fieldName = w.fieldName;
    datePicker_.bindingState = w.bindingState;
    datePicker_.rules = w.rules;

    openui::Value cur = w.bindingState.empty() ? session.getFormField(w.formName, w.fieldName)
                                               : session.getState(w.bindingState);
    std::string start = describeDateValue(cur);
    int y = 0, m = 0, d = 0;
    if (!parseDate(start, y, m, d)) parseDate(today(), y, m, d);
    datePicker_.year = y;
    datePicker_.month = m;
    focusedIndex_ = 0;
}

void Renderer::pickDate(const std::string& date, openui::Session& session) {
    openui::Value v;
    if (datePicker_.range) {
        if (datePicker_.rangeStart.empty()) {
            datePicker_.rangeStart = date;
            return;
        }
        std::string from = std::min(datePicker_.rangeStart, date);
        std::string to = std::max(datePicker_.rangeStart, date);
        v = openui::Value::makeObject({{"from", openui::Value::makeString(from)},
                                       {"to", openui::Value::makeString(to)}});
    } else {
        v = openui::Value::makeString(date);
    }
    if (!datePicker_.bindingState.empty()) session.setState(datePicker_.bindingState, v);
    if (!datePicker_.fieldName.empty()) {
        session.setFormField(datePicker_.formName, datePicker_.fieldName, v, "datepicker", datePicker_.rules);
    }
    datePicker_ = DatePickerOverlay{};
    focusedIndex_ = 0;
}

void Renderer::dismissOverlay(openui::Session& session) {
    if (datePicker_.open) {
        datePicker_ = DatePickerOverlay{};
    } else if (!activeModalId_.empty() || !activeModalBinding_.empty()) {
        if (!activeModalBinding_.empty()) session.setState(activeModalBinding_, openui::Value::makeBool(false));
        else dismissedModals_[activeModalId_] = true;
        activeModalId_.clear();
        activeModalBinding_.clear();
    }
    focusedIndex_ = 0;
}

} // namespace openui3ds

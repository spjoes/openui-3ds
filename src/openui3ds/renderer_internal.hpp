#pragma once

// Shared helpers for the renderer_*.cpp files. Not part of the public API.

#include "openui/runtime.hpp"
#include "openui3ds/canvas.hpp"
#include "openui3ds/renderer.hpp"
#include "openui3ds/theme.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace openui3ds {
namespace detail {

constexpr float HEADER_H = 20.0f;
constexpr float DOCK_H   = 22.0f;
constexpr float PAD      = 8.0f;
constexpr float PI_F     = 3.14159265358979f;
// The touchscreen header's view-mode pill: drawn by drawBottomHeader, tapped in handleInput
constexpr Rect MODE_PILL{BOTTOM_SCREEN_W - 88.0f, 2.0f, 82.0f, 16.0f};

inline bool isInteractiveLeafType(const std::string& t) {
    return t == "Button" || t == "Buttons" || t == "Form" || t == "FormControl" ||
           t == "Input" || t == "Select" || t == "Slider" || t == "Switch" || t == "RadioGroup" ||
           t == "DatePicker" || t == "ChoiceGroup";
}

// "2026-12-20", or "2026-12-20 to 2026-12-24" for a {from, to} range (renderer_overlays.cpp)
std::string describeDateValue(const openui::Value& v);

inline bool isDisplayLeafType(const std::string& t) {
    return t == "Header" || t == "CardHeader" || t == "Text" ||
           t == "Tag" || t == "TagBlock" || t == "Callout" || t == "Metric" ||
           t == "ProgressBar" || t == "CodeBlock" || t == "BarChart" || t == "LineChart" ||
           t == "PieChart" || t == "RadarChart" || t == "Table" || t == "Separator" || t == "Image" ||
           t == "Steps" || t == "Markdown" || t == "Icon" || t == "MediaText" || t == "TextBlock" ||
           t == "MetricIndicator" || t == "ScatterChart";
}

// renderer_icons.cpp: a lucide icon name drawn as a simple vector glyph in a size x size box
// centred on (cx, cy). Unknown names fall back to the category's glyph, then to their initial.
void drawIcon(Canvas& canvas, const std::string& name, const std::string& category,
              float cx, float cy, float size, Color color, float depth);

// The system font has no bold face, so bold text is drawn twice a pixel apart
inline void drawText2(Canvas& canvas, float x, float y, float scale, Color color, const std::string& text,
                      float depth, bool bold) {
    canvas.drawText(x, y, scale, color, text, depth);
    if (bold) canvas.drawText(x + 1.0f, y, scale, color, text, depth);
}

// A rounded fill with a square outline over the same rect (cards, inputs, badges)
inline void drawPanel(Canvas& canvas, float x, float y, float w, float h, float radius, Color fill,
                      Color border, float depth, float borderW = 1.0f) {
    canvas.drawRoundedRect(x, y, w, h, radius, fill, depth);
    canvas.drawRectOutline(x, y, w, h, borderW, border, depth);
}

// Draws already-wrapped lines top to bottom, lineH apart. Returns the y below the last line.
inline float drawLines(Canvas& canvas, const std::vector<std::string>& lines, float x, float y, float scale,
                       Color color, float lineH, float depth) {
    for (const auto& l : lines) {
        canvas.drawText(x, y, scale, color, l, depth);
        y += lineH;
    }
    return y;
}

// The state variable a `$binding` prop reads and writes, or "" for a literal or missing prop
inline std::string bindingName(const openui::Value* prop) {
    return (prop && prop->isBinding() && prop->bindVal) ? prop->bindVal->stateName : std::string();
}

// localTabState_ keys: the open Tabs tab / Accordion section, and the Carousel slide
inline std::string tabStateKey(const openui::Value& node) {
    return (node.compVal && !node.compVal->statementId.empty()) ? node.compVal->statementId : "tabs";
}
inline std::string carouselStateKey(const openui::Value& node) {
    return "carousel:" + (node.compVal ? node.compVal->statementId : std::string());
}

// A number field of an object Value (widget extraData), or fallback when it's missing
inline double numberField(const openui::Value& obj, const char* key, double fallback) {
    const openui::Value* f = obj.getField(key);
    return f ? f->toNumber() : fallback;
}

// A field widget's current value: its bound $state if it has one, else its form field
inline openui::Value readField(const openui::Session& session, const std::string& bindingState,
                               const std::string& formName, const std::string& fieldName) {
    return bindingState.empty() ? session.getFormField(formName, fieldName) : session.getState(bindingState);
}
inline openui::Value readField(const openui::Session& session, const InteractiveWidget& w) {
    return readField(session, w.bindingState, w.formName, w.fieldName);
}

// Stores an edited field value: into its bound $state, if any, and into its form field, if named
inline void commitField(openui::Session& session, const std::string& bindingState, const std::string& formName,
                        const std::string& fieldName, const openui::Value& value, const std::string& componentType,
                        const openui::Value& rules) {
    if (!bindingState.empty()) session.setState(bindingState, value);
    if (!fieldName.empty()) session.setFormField(formName, fieldName, value, componentType, rules);
}
inline void commitField(openui::Session& session, const InteractiveWidget& w, const openui::Value& value,
                        const std::string& componentType) {
    commitField(session, w.bindingState, w.formName, w.fieldName, value, componentType, w.rules);
}

// Column widths filling totalW: proportional to the width hints, where a hint of 0 means "average"
std::vector<float> tableColumnWidths(const std::vector<float>& hints, float totalW);

// Header row plus nRows rows of cells (Table and EditableTable). `cell` fills in each cell's
// text and color, and may ask for a highlight outline. Returns the height.
struct GridCell {
    std::string text;
    Color color;
    bool highlight = false;
};
float drawTableGrid(Canvas& canvas, const Theme& theme, float x, float y, const std::vector<float>& colW,
                    const std::vector<std::string>& headers, size_t nRows, float rowH, float depth,
                    const std::function<GridCell(size_t row, size_t col)>& cell);

// A field's current value: its bound $state, else what its form holds, else the literal prop, else null
inline openui::Value resolveFieldValue(const openui::Session& session, const openui::Value* prop,
                                       const std::string& formName, const std::string& fieldName) {
    if (std::string bound = bindingName(prop); !bound.empty()) return session.getState(bound);
    if (!fieldName.empty()) {
        openui::Value fv = session.getFormField(formName, fieldName);
        if (!fv.isNull()) return fv;
    }
    if (prop && !prop->isNull()) return *prop;
    return openui::Value::makeNull();
}

inline std::string resolveBindingOrValue(const openui::Session& session, const openui::Value* prop,
                                         const std::string& formName, const std::string& fieldName) {
    return resolveFieldValue(session, prop, formName, fieldName).toDisplayString();
}

inline double resolveBindingNumber(const openui::Session& session, const openui::Value* prop,
                                   const std::string& formName, const std::string& fieldName, double fallback) {
    openui::Value v = resolveFieldValue(session, prop, formName, fieldName);
    return v.isNull() ? fallback : v.toNumber();
}

// Extract markdown links `[label](https://...)` or `([label](https://...))` from text.
// Returns clean prose for display and appends unique (label, url) pairs to outLinks.
inline std::string stripAndExtractMarkdownLinks(const std::string& input,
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

// The longest prefix of s that fits in maxW with ".." after it (at least one character), or s
// itself if it fits. Cuts only between UTF-8 characters. Text gets wider as it gets longer, so
// the cut is found by binary search.
inline std::string truncateText(Canvas& canvas, const std::string& s, float scale, float maxW) {
    // Text that fits is never cut, however narrow the space (one-letter tags).
    if (canvas.measureTextWidth(s, scale) <= maxW) return s;
    if (maxW <= 8.0f) return "";
    auto isCharStart = [&](size_t i) { return (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80; };
    auto fits = [&](size_t n) { return canvas.measureTextWidth(s.substr(0, n) + "..", scale) <= maxW; };
    // lo: the answer so far (the first character, kept even if it doesn't fit).
    // hi: the shortest cut known not to fit (the whole string doesn't).
    size_t lo = 1, hi = s.size();
    while (lo < hi && !isCharStart(lo)) ++lo;
    while (hi - lo > 1) {
        size_t mid = lo + (hi - lo) / 2; // strictly between lo and hi; move it onto a boundary
        size_t m = mid;
        while (m < hi && !isCharStart(m)) ++m;
        if (m == hi) for (m = mid; m > lo && !isCharStart(m); --m) {}
        if (m == lo) break; // no character boundary between lo and hi
        if (fits(m)) lo = m;
        else hi = m;
    }
    return s.substr(0, lo) + "..";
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

} // namespace detail
} // namespace openui3ds

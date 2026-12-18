#pragma once

// Shared helpers for the renderer_*.cpp files. Not part of the public API.

#include "openui/runtime.hpp"
#include "openui3ds/canvas.hpp"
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

inline bool isInteractiveLeafType(const std::string& t) {
    return t == "Button" || t == "Buttons" || t == "Form" || t == "FormControl" ||
           t == "Input" || t == "Select" || t == "Slider" || t == "Switch" || t == "RadioGroup" ||
           t == "DatePicker" || t == "ChoiceGroup";
}

// "2026-12-20", or "2026-12-20 to 2026-12-24" for a {from, to} range (renderer_overlays.cpp)
std::string describeDateValue(const openui::Value& v);

inline bool isDisplayLeafType(const std::string& t) {
    return t == "Header" || t == "CardHeader" || t == "Text" || t == "TextContent" ||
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

inline std::string resolveBindingOrValue(const openui::Session& session, const openui::Value* prop,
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

inline double resolveBindingNumber(const openui::Session& session, const openui::Value* prop,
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

inline std::string truncateText(Canvas& canvas, const std::string& s, float scale, float maxW) {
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

} // namespace detail
} // namespace openui3ds

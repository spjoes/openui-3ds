#include "openui3ds/normalize.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>

namespace openui3ds {

using openui::Array;
using openui::ComponentInstance;
using openui::Object;
using openui::Value;

namespace {

// ---------------------------------------------------------------------------
// Small accessors
// ---------------------------------------------------------------------------

const Value* prop(const Value& n, const char* key) {
    const Value* p = n.getProp(key);
    return (p && !p->isNull()) ? p : nullptr;
}

std::string str(const Value& n, const char* key) {
    const Value* p = prop(n, key);
    if (!p) return "";
    if (p->isString()) return p->strVal;
    if (p->isNumber() || p->isBool()) return p->toDisplayString();
    return "";
}

bool isArr(const Value* p) { return p && p->isArray() && p->arrVal; }

bool isComp(const Value& v, const char* type) {
    return v.isComponent() && v.compVal && v.compVal->type == type;
}

bool oneOf(const std::string& s, std::initializer_list<const char*> options) {
    for (const char* o : options) {
        if (s == o) return true;
    }
    return false;
}

Value copyOrNull(const Value* p) { return p ? *p : Value::makeNull(); }

// Build a component, dropping null props so renderer fallbacks apply.
Value make(const std::string& type, const std::string& stmt,
           std::initializer_list<std::pair<const char*, Value>> props) {
    ComponentInstance ci;
    ci.type = type;
    ci.statementId = stmt;
    for (const auto& kv : props) {
        if (kv.second.kind == openui::ValueKind::Null || kv.second.isUnresolved()) continue;
        if (kv.second.isString() && kv.second.strVal.empty()) continue;
        ci.props.emplace_back(kv.first, kv.second);
    }
    return Value::makeComponent(std::move(ci));
}

Value s(const std::string& v) { return Value::makeString(v); }

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------

// Light markdown cleanup for a bitmap/system font: drop emphasis markers and heading
// hashes, turn list dashes into bullets. Links are kept so the renderer can extract them.
std::string stripInlineMarkdown(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    bool lineStart = true;
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (lineStart) {
            size_t j = i;
            while (j < in.size() && in[j] == ' ') ++j;
            if (j < in.size() && in[j] == '#') {
                while (j < in.size() && in[j] == '#') ++j;
                while (j < in.size() && in[j] == ' ') ++j;
                i = j;
                if (i >= in.size()) break;
                c = in[i];
            } else if (j + 1 < in.size() && (in[j] == '-' || in[j] == '*') && in[j + 1] == ' ') {
                out += "\xE2\x80\xA2 "; // bullet
                i = j + 2;
                if (i >= in.size()) break;
                c = in[i];
            }
        }
        if ((c == '*' || c == '_') && i + 1 < in.size() && in[i + 1] == c) {
            ++i; // skip "**" / "__"
            lineStart = false;
            continue;
        }
        if (c == '`') {
            lineStart = false;
            continue;
        }
        out.push_back(c);
        lineStart = (c == '\n');
    }
    return out;
}

float gapToNumber(const Value* g) {
    if (!g) return -1.0f;
    if (g->isNumber()) return static_cast<float>(g->numVal);
    if (!g->isString()) return -1.0f;
    const std::string& v = g->strVal;
    if (v == "none") return 0.0f;
    if (v == "xs") return 2.0f;
    if (v == "s" || v == "sm") return 4.0f;
    if (v == "m" || v == "md") return 6.0f;
    if (v == "l" || v == "lg") return 10.0f;
    if (v == "xl") return 14.0f;
    if (v == "2xl") return 18.0f;
    return -1.0f;
}

Value gapValue(const Value* g) {
    float n = gapToNumber(g);
    return n < 0.0f ? Value::makeNull() : Value::makeNumber(n);
}

std::string tagVariantToColor(const std::string& v) {
    if (v == "info") return "blue";
    if (v == "success") return "green";
    if (v == "warning") return "amber";
    if (v == "danger" || v == "error") return "red";
    if (v == "neutral") return "gray";
    return "";
}

bool isColorName(const std::string& v) {
    return oneOf(v, {"gray", "blue", "green", "red", "amber", "purple", "yellow"});
}

// Series components or plain {name|category, values} objects -> internal Series(name, values)
Value normalizeSeriesList(const Value* series, const std::string& stmt) {
    Array out;
    if (!isArr(series)) return Value::makeArray();
    size_t i = 0;
    for (const auto& item : *series->arrVal) {
        if (isComp(item, "Series")) {
            out.push_back(item);
        } else if (item.isObject()) {
            std::string name = item.getField("name") ? item.getField("name")->toDisplayString()
                             : item.getField("category") ? item.getField("category")->toDisplayString() : "";
            out.push_back(make("Series", stmt + "#s" + std::to_string(i),
                               {{"name", s(name)}, {"values", copyOrNull(item.getField("values"))}}));
        }
        ++i;
    }
    return Value::makeArray(std::move(out));
}

// Zip labels[] and values[] into internal Slice(label, value)
Value zipSlices(const Value* labels, const Value* values, const std::string& stmt) {
    Array out;
    if (!isArr(labels) || !isArr(values)) return Value::makeArray();
    size_t n = std::min(labels->arrVal->size(), values->arrVal->size());
    for (size_t i = 0; i < n; ++i) {
        out.push_back(make("Slice", stmt + "#p" + std::to_string(i),
                           {{"label", s((*labels->arrVal)[i].toDisplayString())},
                            {"value", Value::makeNumber((*values->arrVal)[i].toNumber())}}));
    }
    return Value::makeArray(std::move(out));
}

bool isButtonsLike(const Value* p) {
    if (!p) return false;
    if (isComp(*p, "Buttons") || isComp(*p, "Button")) return true;
    if (!isArr(p) || p->arrVal->empty()) return false;
    for (const auto& it : *p->arrVal) {
        if (!isComp(it, "Button")) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Per-component rewrites. `n` already has normalized children.
// ---------------------------------------------------------------------------

Value chart(const Value& n, const std::string& stmt, const char* type,
            bool horizontal, bool area) {
    std::string variant = str(n, "variant");
    std::string title = str(n, "title");
    bool knownVariant = oneOf(variant, {"grouped", "stacked", "linear", "natural", "step"});
    if (!variant.empty() && !knownVariant && title.empty()) title = variant;
    return make(type, stmt, {
        {"labels", copyOrNull(prop(n, "labels"))},
        {"series", normalizeSeriesList(prop(n, "series"), stmt)},
        {"title", s(title)},
        {"stacked", variant == "stacked" ? Value::makeBool(true) : Value::makeNull()},
        {"horizontal", horizontal ? Value::makeBool(true) : Value::makeNull()},
        {"area", area ? Value::makeBool(true) : Value::makeNull()},
    });
}

Value pie(const Value& n, const std::string& stmt, const std::string& forcedVariant) {
    const Value* labels = prop(n, "labels");
    const Value* values = prop(n, "values");
    std::string variant = forcedVariant.empty() ? str(n, "variant") : forcedVariant;
    std::string title = str(n, "title");
    Value slices = Value::makeArray();

    bool labelsAreSlices = isArr(labels) && !labels->arrVal->empty() &&
                           (*labels->arrVal)[0].isComponent();
    if (labelsAreSlices) {
        slices = *labels; // old PieChart(slices, title)
        if (values && values->isString() && title.empty()) title = values->strVal;
    } else if (isArr(labels) && !labels->arrVal->empty() && (*labels->arrVal)[0].isObject()) {
        Array out;
        size_t i = 0;
        for (const auto& o : *labels->arrVal) { // [{category, value}]
            const Value* c = o.getField("category");
            if (!c) c = o.getField("label");
            out.push_back(make("Slice", stmt + "#p" + std::to_string(i++),
                               {{"label", s(c ? c->toDisplayString() : "")},
                                {"value", Value::makeNumber(o.getField("value") ? o.getField("value")->toNumber() : 0.0)}}));
        }
        slices = Value::makeArray(std::move(out));
    } else {
        slices = zipSlices(labels, values, stmt);
    }
    if (!variant.empty() && !oneOf(variant, {"pie", "donut", "bar", "radial"})) {
        if (title.empty()) title = variant;
        variant.clear();
    }
    return make("PieChart", stmt, {{"slices", slices}, {"title", s(title)}, {"variant", s(variant)}});
}

Value transform(const Value& n) {
    const ComponentInstance& c = *n.compVal;
    const std::string& t = c.type;
    const std::string& stmt = c.statementId;

    // ---- Layout ----
    if (t == "Stack") {
        return make("Stack", stmt, {
            {"children", copyOrNull(prop(n, "children"))},
            {"direction", copyOrNull(prop(n, "direction"))},
            {"gap", gapValue(prop(n, "gap"))},
        });
    }
    if (t == "Row") {
        const Value* first = prop(n, "title");
        if (isArr(first)) { // framework examples: Row(children)
            return make("Stack", stmt, {{"children", *first}, {"direction", s("row")}});
        }
        return n;
    }
    if (t == "Col") {
        const Value* first = prop(n, "label");
        if (isArr(first) && !first->arrVal->empty() && (*first->arrVal)[0].isComponent()) {
            return make("Stack", stmt, {{"children", *first}, {"gap", gapValue(prop(n, "data"))}});
        }
        return make("Col", stmt, {{"label", s(first ? first->toDisplayString() : "")},
                                  {"data", copyOrNull(prop(n, "data"))}});
    }
    if (t == "Carousel") { // children: one array (or one component) per slide
        Array slides;
        if (const Value* ch = prop(n, "children"); isArr(ch)) {
            size_t i = 0;
            for (const auto& slide : *ch->arrVal) {
                if (isArr(&slide)) {
                    slides.push_back(make("Stack", stmt + "#s" + std::to_string(i), {{"children", slide}}));
                } else if (slide.isComponent()) {
                    slides.push_back(slide);
                }
                ++i;
            }
        }
        return make("Carousel", stmt, {{"slides", Value::makeArray(std::move(slides))},
                                       {"variant", s(str(n, "variant"))}});
    }
    if (t == "Card") {
        const Value* ch = prop(n, "children");
        const Value* var = prop(n, "variant");
        const Value* dir = prop(n, "direction");
        auto knownVariant = [](const std::string& v) {
            return oneOf(v, {"card", "sunk", "clear", "default", "elevated", "accent"});
        };
        std::string title, subtitle, variant = "default";
        Value kids = Value::makeArray();
        if (ch && ch->isString() && isArr(var)) {
            // framework examples: Card(title, children, description)
            title = ch->strVal;
            kids = *var;
            if (dir && dir->isString()) subtitle = dir->strVal;
        } else {
            if (ch) kids = *ch;
            std::string v = (var && var->isString()) ? var->strVal : "";
            if (!v.empty() && !knownVariant(v)) {
                title = v; // older Card(children, title, variant)
                if (dir && dir->isString() && knownVariant(dir->strVal)) variant = dir->strVal;
            } else if (!v.empty()) {
                variant = v;
            }
            if (dir && dir->isString() && dir->strVal == "row") {
                kids = Value::makeArray({make("Stack", stmt + "#row", {
                    {"children", kids}, {"direction", s("row")}, {"gap", gapValue(prop(n, "gap"))}})});
            }
        }
        if (variant == "card") variant = "default";
        return make("Card", stmt, {{"children", kids}, {"title", s(title)},
                                   {"subtitle", s(subtitle)}, {"variant", s(variant)}});
    }
    if (t == "Modal") {
        Array kids;
        if (const Value* ch = prop(n, "children"); isArr(ch)) kids = *ch->arrVal;
        else if (ch && ch->isComponent()) kids.push_back(*ch);
        return make("Modal", stmt, {{"children", Value::makeArray(std::move(kids))},
                                    {"title", s(str(n, "title"))},
                                    {"open", copyOrNull(prop(n, "open"))},
                                    {"size", s(str(n, "size"))}});
    }
    if (t == "Accordion") {
        return make("Accordion", stmt, {{"items", copyOrNull(prop(n, "items"))}});
    }
    if (t == "TabItem" || t == "AccordionItem") {
        std::string label = str(n, "trigger");
        if (label.empty()) label = str(n, "label");
        return make("TabItem", stmt, {{"value", copyOrNull(prop(n, "value"))},
                                      {"label", s(label)},
                                      {"content", copyOrNull(prop(n, "content"))}});
    }
    if (t == "Steps") {
        return make("Steps", stmt, {{"items", copyOrNull(prop(n, "items"))}});
    }
    if (t == "StepsItem") {
        return make("ListItem", stmt, {{"title", s(str(n, "title"))},
                                       {"subtitle", s(str(n, "details"))}});
    }

    // ---- Text ----
    if (t == "Text") {
        const Value* first = prop(n, "text");
        std::string a = first ? first->toDisplayString() : "";
        const Value* second = prop(n, "variant");
        bool ours = !second || (second->isString() &&
                    oneOf(second->strVal, {"body", "heading", "caption", "bold", "muted"}));
        if ((a == "text" || a == "number") && second && !ours) {
            // openuiLibrary Text(variant, value, subtext, subtextVariant, size)
            std::string text = second->toDisplayString();
            std::string sub = str(n, "subtext");
            if (!sub.empty()) text += "  " + sub;
            std::string size = str(n, "size");
            std::string v = (size == "lg" || size == "md") ? "heading"
                          : (size == "xs") ? "caption"
                          : (a == "number") ? "bold" : "body";
            return make("Text", stmt, {{"text", s(stripInlineMarkdown(text))}, {"variant", s(v)}});
        }
        return make("Text", stmt, {{"text", s(stripInlineMarkdown(a))},
                                   {"variant", second ? s(second->toDisplayString()) : Value::makeNull()}});
    }
    if (t == "TextContent") { // official TextContent renders Markdown
        return make("Markdown", stmt, {{"text", s(str(n, "text"))},
                                       {"size", copyOrNull(prop(n, "size"))}});
    }
    if (t == "MarkDownRenderer") {
        Value body = make("Markdown", stmt, {{"text", s(str(n, "textMarkdown"))}});
        std::string v = str(n, "variant");
        if (v == "card" || v == "sunk") {
            return make("Card", stmt + "#md", {{"children", Value::makeArray({body})},
                                               {"variant", s(v == "card" ? "default" : "sunk")}});
        }
        return body;
    }
    if (t == "Label") {
        return make("Text", stmt, {{"text", s(str(n, "text"))}, {"variant", s("caption")}});
    }
    if (t == "InlineHeader") {
        return make("CardHeader", stmt, {{"title", s(str(n, "heading"))},
                                         {"subtitle", s(str(n, "description"))}});
    }
    if (t == "Callout" || t == "TextCallout") {
        std::string v = str(n, "variant");
        if (v.empty()) v = "neutral";
        if (v == "danger") v = "error";
        return make("Callout", stmt, {{"variant", s(v)},
                                      {"title", s(str(n, "title"))},
                                      {"description", s(str(n, "description"))},
                                      {"visible", copyOrNull(prop(n, "visible"))}});
    }
    if (t == "CodeBlock") {
        std::string lang = str(n, "language");
        std::string code = str(n, "codeString");
        auto looksLikeCode = [](const std::string& v) {
            return v.find('\n') != std::string::npos || v.find(' ') != std::string::npos ||
                   v.find('(') != std::string::npos || v.find('=') != std::string::npos;
        };
        // Older CodeBlock(code, language): swap when the first argument is the code.
        if (code.empty() || (looksLikeCode(lang) && !looksLikeCode(code))) std::swap(lang, code);
        return make("CodeBlock", stmt, {{"code", s(code)}, {"language", s(lang)}});
    }

    // ---- Media ----
    if (t == "Image") {
        return make("Image", stmt, {{"alt", s(str(n, "alt"))}, {"src", s(str(n, "src"))}});
    }
    if (t == "ImageBlock") {
        std::string alt = str(n, "alt");
        return make("Image", stmt, {{"alt", s(alt.empty() ? "Image" : alt)}, {"src", s(str(n, "src"))}});
    }
    if (t == "ImageGallery") {
        Array imgs;
        if (const Value* list = prop(n, "images"); isArr(list)) {
            size_t i = 0;
            for (const auto& o : *list->arrVal) {
                const Value* alt = o.getField("alt");
                const Value* src = o.getField("src");
                imgs.push_back(make("Image", stmt + "#i" + std::to_string(i++),
                                    {{"alt", s(alt ? alt->toDisplayString() : "Image")},
                                     {"src", s(src ? src->toDisplayString() : "")}}));
            }
        }
        return make("Stack", stmt, {{"children", Value::makeArray(std::move(imgs))}, {"direction", s("row")}});
    }

    // ---- Data display ----
    if (t == "Stat") {
        return make("Metric", stmt, {{"label", s(str(n, "label"))},
                                     {"value", copyOrNull(prop(n, "value"))},
                                     {"delta", s(str(n, "change"))},
                                     {"trend", s(str(n, "trend"))}});
    }
    if (t == "Tag") {
        std::string color = tagVariantToColor(str(n, "variant"));
        std::string icon = str(n, "icon");
        if (color.empty() && isColorName(icon)) color = icon; // older Tag(text, color)
        if (color.empty()) color = str(n, "color");
        return make("Tag", stmt, {{"text", s(str(n, "text"))}, {"color", s(color.empty() ? "gray" : color)}});
    }
    if (t == "TagBlock") {
        Array tags;
        if (const Value* list = prop(n, "tags"); isArr(list)) {
            size_t i = 0;
            for (const auto& item : *list->arrVal) {
                if (item.isComponent()) {
                    tags.push_back(item);
                } else if (!item.isNull()) {
                    tags.push_back(make("Tag", stmt + "#t" + std::to_string(i),
                                        {{"text", s(item.toDisplayString())}, {"color", s("gray")}}));
                }
                ++i;
            }
        }
        return make("TagBlock", stmt, {{"tags", Value::makeArray(std::move(tags))}});
    }
    if (t == "ListBlock") {
        std::string v = str(n, "variant");
        bool numbered = (v == "number") || (prop(n, "numbered") && prop(n, "numbered")->toBoolean());
        std::string title = str(n, "title");
        if (!v.empty() && !oneOf(v, {"number", "image"}) && title.empty()) title = v; // older ListBlock(items, title)
        return make("ListBlock", stmt, {{"items", copyOrNull(prop(n, "items"))},
                                        {"title", s(title)},
                                        {"numbered", numbered ? Value::makeBool(true) : Value::makeNull()}});
    }
    if (t == "ListItem") {
        const Value* image = prop(n, "image");
        const Value* actionLabel = prop(n, "actionLabel");
        const Value* action = prop(n, "action");
        Value trailing, act;
        if (actionLabel && actionLabel->isAction()) {
            act = *actionLabel; // older ListItem(title, subtitle, trailing, action)
            if (image && !image->isObject()) trailing = *image;
        } else {
            if (image && !image->isObject()) trailing = *image;
            if (actionLabel) trailing = *actionLabel;
            act = copyOrNull(action);
        }
        if (!trailing.isNull() && !trailing.isComponent()) trailing = s(trailing.toDisplayString());
        return make("ListItem", stmt, {{"title", s(str(n, "title"))},
                                       {"subtitle", s(str(n, "subtitle"))},
                                       {"trailing", trailing},
                                       {"action", act}});
    }
    if (t == "EntityList") {
        Array items;
        std::string title;
        if (const Value* hdr = prop(n, "header"); hdr && hdr->isObject()) {
            const Value* l = hdr->getField("left");
            title = l ? l->toDisplayString() : "";
        }
        auto addRow = [&](const Value& row, size_t i) {
            const Value* l = row.getField("left");
            const Value* r = row.getField("right");
            items.push_back(make("ListItem", stmt + "#e" + std::to_string(i),
                                 {{"title", s(l ? l->toDisplayString() : "")},
                                  {"trailing", s(r ? r->toDisplayString() : "")}}));
        };
        if (const Value* rows = prop(n, "rows"); isArr(rows)) {
            size_t i = 0;
            for (const auto& row : *rows->arrVal) {
                if (row.isObject()) addRow(row, i++);
            }
        }
        if (const Value* ftr = prop(n, "footer"); ftr && ftr->isObject()) addRow(*ftr, 9999);
        return make("ListBlock", stmt, {{"items", Value::makeArray(std::move(items))}, {"title", s(title)}});
    }
    if (t == "Table") {
        const Value* cols = prop(n, "columns");
        const Value* rows = prop(n, "rows");
        Array outCols;
        if (isArr(cols)) {
            for (size_t ci = 0; ci < cols->arrVal->size(); ++ci) {
                const Value& col = (*cols->arrVal)[ci];
                std::string label;
                Value data;
                if (isComp(col, "Col")) {
                    label = col.getPropString("label");
                    if (const Value* d = col.getProp("data"); d && d->isArray()) data = *d;
                } else {
                    label = col.toDisplayString();
                }
                if (data.isNull() && isArr(rows)) { // row-oriented Table(columns, rows)
                    Array cells;
                    for (const auto& row : *rows->arrVal) {
                        if (row.isArray() && row.arrVal && ci < row.arrVal->size()) {
                            cells.push_back((*row.arrVal)[ci]);
                        } else {
                            cells.push_back(s(""));
                        }
                    }
                    data = Value::makeArray(std::move(cells));
                }
                outCols.push_back(make("Col", stmt + "#c" + std::to_string(ci),
                                       {{"label", s(label)}, {"data", data}}));
            }
        }
        return make("Table", stmt, {{"columns", Value::makeArray(std::move(outCols))},
                                    {"title", s(str(n, "caption"))}});
    }

    // ---- Charts ----
    if (t == "BarChart") return chart(n, stmt, "BarChart", false, false);
    if (t == "RadarChart") return chart(n, stmt, "RadarChart", false, false);
    if (t == "HorizontalBarChart") return chart(n, stmt, "BarChart", true, false);
    if (t == "LineChart") return chart(n, stmt, "LineChart", false, false);
    if (t == "AreaChart") return chart(n, stmt, "LineChart", false, true);
    if (t == "Series") {
        std::string name = str(n, "category");
        if (name.empty()) name = str(n, "name");
        return make("Series", stmt, {{"name", s(name)}, {"values", copyOrNull(prop(n, "values"))}});
    }
    if (t == "Slice") {
        std::string label = str(n, "category");
        if (label.empty()) label = str(n, "label");
        return make("Slice", stmt, {{"label", s(label)}, {"value", Value::makeNumber(
            prop(n, "value") ? prop(n, "value")->toNumber() : 0.0)}});
    }
    if (t == "PieChart") return pie(n, stmt, "");
    if (t == "RadialChart") return pie(n, stmt, "radial");
    if (t == "SingleStackedBarChart") return pie(n, stmt, "bar");
    if (t == "Chart") { // framework examples: Chart(type, labels, series[{name, values}], title)
        std::string type = str(n, "type");
        const Value* labels = prop(n, "labels");
        Value series = normalizeSeriesList(prop(n, "series"), stmt);
        std::string title = str(n, "title");
        if (type == "pie") {
            const Value* firstVals = nullptr;
            if (series.arrVal && !series.arrVal->empty()) firstVals = (*series.arrVal)[0].getProp("values");
            return make("PieChart", stmt, {{"slices", zipSlices(labels, firstVals, stmt)}, {"title", s(title)}});
        }
        return make(type == "bar" ? "BarChart" : "LineChart", stmt, {
            {"labels", copyOrNull(labels)}, {"series", series}, {"title", s(title)},
            {"area", type == "area" ? Value::makeBool(true) : Value::makeNull()}});
    }

    // ---- Forms ----
    if (t == "Form") {
        const Value* a = prop(n, "buttons");
        const Value* b = prop(n, "fields");
        Value kids = Value::makeArray();
        Value btns;
        for (const Value* p : {a, b}) {
            if (!p) continue;
            if (isButtonsLike(p)) {
                if (isComp(*p, "Buttons")) btns = *p;
                else if (p->isComponent()) btns = make("Buttons", stmt + "#b", {{"buttons", Value::makeArray({*p})}});
                else btns = make("Buttons", stmt + "#b", {{"buttons", *p}});
            } else if (isArr(p)) {
                kids = *p;
            } else if (p->isComponent()) {
                kids = Value::makeArray({*p});
            }
        }
        return make("Form", stmt, {{"name", s(str(n, "name"))}, {"children", kids}, {"buttons", btns}});
    }
    if (t == "TextArea") {
        return make("Input", stmt, {{"name", s(str(n, "name"))},
                                    {"rows", Value::makeNumber(prop(n, "rows") && prop(n, "rows")->isNumber()
                                                               ? std::clamp(prop(n, "rows")->numVal, 2.0, 6.0) : 3.0)},
                                    {"placeholder", s(str(n, "placeholder"))},
                                    {"rules", copyOrNull(prop(n, "rules"))},
                                    {"value", copyOrNull(prop(n, "value"))}});
    }
    if (t == "DatePicker") {
        return make("DatePicker", stmt, {{"name", s(str(n, "name"))},
                                         {"mode", s(str(n, "mode"))},
                                         {"rules", copyOrNull(prop(n, "rules"))},
                                         {"value", copyOrNull(prop(n, "value"))}});
    }
    if (t == "Select") {
        const Value* items = prop(n, "items");
        Array out;
        if (isArr(items)) {
            size_t i = 0;
            for (const auto& it : *items->arrVal) {
                if (it.isComponent()) {
                    out.push_back(it);
                } else if (it.isObject()) {
                    const Value* v = it.getField("value");
                    const Value* l = it.getField("label");
                    std::string vs = v ? v->toDisplayString() : "";
                    out.push_back(make("SelectItem", stmt + "#o" + std::to_string(i),
                                       {{"value", s(vs)}, {"label", s(l ? l->toDisplayString() : vs)}}));
                } else if (!it.isNull()) {
                    out.push_back(make("SelectItem", stmt + "#o" + std::to_string(i),
                                       {{"value", s(it.toDisplayString())}, {"label", s(it.toDisplayString())}}));
                }
                ++i;
            }
        }
        return make("Select", stmt, {{"name", s(str(n, "name"))},
                                     {"items", Value::makeArray(std::move(out))},
                                     {"placeholder", s(str(n, "placeholder"))},
                                     {"rules", copyOrNull(prop(n, "rules"))},
                                     {"value", copyOrNull(prop(n, "value"))}});
    }
    if (t == "Slider") {
        const Value* variant = prop(n, "variant");
        Value minV, maxV, step, def;
        if (variant && variant->isNumber()) { // older Slider(name, min, max, step, value)
            minV = *variant;
            maxV = copyOrNull(prop(n, "min"));
            step = copyOrNull(prop(n, "max"));
            def = copyOrNull(prop(n, "step"));
        } else {
            minV = copyOrNull(prop(n, "min"));
            maxV = copyOrNull(prop(n, "max"));
            step = copyOrNull(prop(n, "step"));
            def = copyOrNull(prop(n, "defaultValue"));
        }
        if (def.isArray() && def.arrVal && !def.arrVal->empty()) def = (*def.arrVal)[0];
        return make("Slider", stmt, {{"name", s(str(n, "name"))},
                                     {"min", minV}, {"max", maxV}, {"step", step},
                                     {"defaultValue", def},
                                     {"label", s(str(n, "label"))},
                                     {"value", copyOrNull(prop(n, "value"))}});
    }
    if (t == "SwitchItem" || t == "CheckBoxItem") {
        std::string name = str(n, "name");
        std::string label = str(n, "label");
        return make("Switch", stmt, {{"name", s(name.empty() ? label : name)},
                                     {"label", s(label.empty() ? name : label)},
                                     {"description", s(str(n, "description"))},
                                     {"defaultValue", copyOrNull(prop(n, "defaultChecked"))},
                                     {"style", s(t == "CheckBoxItem" ? "checkbox" : "switch")}});
    }
    if (t == "SwitchGroup" || t == "CheckBoxGroup") {
        return make("Stack", stmt, {{"children", copyOrNull(prop(n, "items"))}, {"gap", Value::makeNumber(4)}});
    }
    if (t == "RadioItem") {
        return make("RadioItem", stmt, {{"label", s(str(n, "label"))},
                                        {"description", s(str(n, "description"))},
                                        {"value", s(str(n, "value"))}});
    }
    if (t == "RadioGroup") {
        return make("RadioGroup", stmt, {{"name", s(str(n, "name"))},
                                         {"items", copyOrNull(prop(n, "items"))},
                                         {"defaultValue", copyOrNull(prop(n, "defaultValue"))},
                                         {"rules", copyOrNull(prop(n, "rules"))},
                                         {"value", copyOrNull(prop(n, "value"))}});
    }

    // ---- Buttons ----
    if (t == "Button") {
        std::string v = str(n, "variant");
        if (v == "tertiary" || v == "outline") v = "secondary";
        if (str(n, "type") == "destructive") v = "danger";
        return make("Button", stmt, {{"label", s(str(n, "label"))},
                                     {"action", copyOrNull(prop(n, "action"))},
                                     {"variant", s(v)}});
    }

    return n;
}

} // namespace

Value normalizeTree(const Value& node) {
    if (node.isArray() && node.arrVal) {
        Array out;
        out.reserve(node.arrVal->size());
        for (const auto& item : *node.arrVal) out.push_back(normalizeTree(item));
        return Value::makeArray(std::move(out));
    }
    if (!node.isComponent() || !node.compVal) return node;

    ComponentInstance ci;
    ci.type = node.compVal->type;
    ci.statementId = node.compVal->statementId;
    ci.props.reserve(node.compVal->props.size());
    for (const auto& kv : node.compVal->props) {
        ci.props.emplace_back(kv.first, normalizeTree(kv.second));
    }
    return transform(Value::makeComponent(std::move(ci)));
}

} // namespace openui3ds

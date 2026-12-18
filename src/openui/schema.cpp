#include "openui/schema.hpp"

#include <sstream>

namespace openui {

bool isBuiltinFunction(const std::string& name) {
    return name == "Count" || name == "First" || name == "Last" ||
           name == "Sum" || name == "Avg" || name == "Min" || name == "Max" ||
           name == "Filter" || name == "Sort" ||
           name == "Round" || name == "Abs" || name == "Floor" || name == "Ceil" ||
           name == "Each";
}

bool isBuiltinAction(const std::string& name) {
    return name == "Set" || name == "Reset" || name == "Run" ||
           name == "ToAssistant" || name == "OpenUrl";
}

bool isReservedForm(const std::string& name) {
    return name == "Query" || name == "Mutation" || name == "Action";
}

std::string ComponentSchema::buildHint() const {
    std::string out = "Signature: " + name + "(";
    for (size_t i = 0; i < props.size(); ++i) {
        if (i > 0) out += ", ";
        out += props[i].name;
        if (props[i].required) out += "*";
    }
    out += "). * marks required";
    return out;
}

void LibrarySpec::addComponent(ComponentSchema schema) {
    if (components.find(schema.name) == components.end()) {
        componentOrder.push_back(schema.name);
    }
    std::string name = schema.name;
    components[name] = std::move(schema);
}

void LibrarySpec::addFunction(FunctionSchema schema) {
    std::string name = schema.name;
    functions[name] = std::move(schema);
}

void LibrarySpec::addAction(ActionSchema schema) {
    std::string name = schema.name;
    actions[name] = std::move(schema);
}

const ComponentSchema* LibrarySpec::findComponent(const std::string& name) const {
    auto it = components.find(name);
    return it == components.end() ? nullptr : &it->second;
}

const FunctionSchema* LibrarySpec::findFunction(const std::string& name) const {
    auto it = functions.find(name);
    return it == functions.end() ? nullptr : &it->second;
}

const ActionSchema* LibrarySpec::findAction(const std::string& name) const {
    auto it = actions.find(name);
    return it == actions.end() ? nullptr : &it->second;
}

namespace {

PropType parseJsonType(const std::string& t) {
    if (t == "string") return PropType::String;
    if (t == "number" || t == "integer") return PropType::Number;
    if (t == "boolean") return PropType::Boolean;
    if (t == "array") return PropType::Array;
    if (t == "object") return PropType::Object;
    return PropType::Any;
}

std::string extractDefName(const std::string& ref) {
    const std::string prefix = "#/$defs/";
    if (ref.rfind(prefix, 0) == 0) return ref.substr(prefix.size());
    return ref;
}

bool isActionDefName(const std::string& name, const LibrarySpec& lib) {
    if (name == "ActionExpression" || name == "OpenUrl" || name == "ToAssistant" ||
        name == "Set" || name == "Reset" || name == "Run") {
        return true;
    }
    return lib.findAction(name) != nullptr;
}

PropSchema parsePropSchema(const std::string& propName, const Value& propDef,
                           bool isRequired, const std::string& sig,
                           const LibrarySpec& lib) {
    PropSchema ps;
    ps.name = propName;
    ps.required = isRequired;

    // Detect $binding<...> in signature
    if (!sig.empty()) {
        std::string needle = propName;
        size_t p = sig.find(needle);
        if (p != std::string::npos) {
            size_t comma = sig.find(',', p);
            size_t paren = sig.find(')', p);
            size_t end = std::min(comma, paren);
            std::string seg = (end == std::string::npos) ? sig.substr(p) : sig.substr(p, end - p);
            if (seg.find("$binding") != std::string::npos) {
                ps.bindable = true;
            }
        }
    }

    if (const Value* def = propDef.getField("default")) {
        ps.hasDefault = true;
        ps.defaultValue = *def;
    }

    if (const Value* ref = propDef.getField("$ref")) {
        std::string defName = extractDefName(ref->strVal);
        if (isActionDefName(defName, lib)) {
            ps.type = PropType::Action;
        } else {
            ps.type = PropType::Component;
            ps.componentOnly = true;
            ps.allowedComponentRefs.push_back(defName);
        }
        return ps;
    }

    if (const Value* anyOf = propDef.getField("anyOf")) {
        if (anyOf->isArray() && anyOf->arrVal && !anyOf->arrVal->empty()) {
            bool allActions = true;
            bool allComponents = true;
            for (const auto& opt : *anyOf->arrVal) {
                if (const Value* r = opt.getField("$ref")) {
                    std::string dn = extractDefName(r->strVal);
                    if (isActionDefName(dn, lib)) {
                        allComponents = false;
                    } else {
                        allActions = false;
                        ps.allowedComponentRefs.push_back(dn);
                    }
                } else {
                    allActions = false;
                    allComponents = false;
                }
            }
            if (allActions) {
                ps.type = PropType::Action;
                return ps;
            }
            if (allComponents) {
                ps.type = PropType::Component;
                ps.componentOnly = true;
                return ps;
            }
        }
    }

    if (const Value* t = propDef.getField("type")) {
        ps.type = parseJsonType(t->strVal);
    }

    if (const Value* en = propDef.getField("enum")) {
        if (en->isArray() && en->arrVal) {
            for (const auto& ev : *en->arrVal) {
                if (ev.isString()) ps.enumValues.push_back(ev.strVal);
            }
        }
    }

    if (ps.type == PropType::Array) {
        if (const Value* items = propDef.getField("items")) {
            if (const Value* r = items->getField("$ref")) {
                std::string dn = extractDefName(r->strVal);
                if (!isActionDefName(dn, lib)) {
                    ps.itemType = PropType::Component;
                    ps.itemComponentOnly = true;
                    ps.allowedComponentRefs.push_back(dn);
                }
            } else if (const Value* anyOf = items->getField("anyOf")) {
                if (anyOf->isArray() && anyOf->arrVal && !anyOf->arrVal->empty()) {
                    bool allComp = true;
                    for (const auto& opt : *anyOf->arrVal) {
                        if (const Value* r = opt.getField("$ref")) {
                            std::string dn = extractDefName(r->strVal);
                            if (isActionDefName(dn, lib)) allComp = false;
                            else ps.allowedComponentRefs.push_back(dn);
                        } else {
                            allComp = false;
                        }
                    }
                    if (allComp) {
                        ps.itemType = PropType::Component;
                        ps.itemComponentOnly = true;
                    }
                }
            } else if (const Value* it = items->getField("type")) {
                ps.itemType = parseJsonType(it->strVal);
            }
        }
    }

    return ps;
}

} // namespace

bool LibrarySpec::fromJson(const std::string& jsonText, LibrarySpec& out, std::string* errOut) {
    Value root;
    if (!parseJson(jsonText, root, errOut)) return false;
    if (!root.isObject()) {
        if (errOut) *errOut = "library.json root must be an object";
        return false;
    }

    out = LibrarySpec{};
    if (const Value* id = root.getField("id")) out.id = id->strVal;
    if (const Value* ver = root.getField("version")) out.version = ver->strVal;
    if (const Value* rc = root.getField("root")) out.rootComponent = rc->strVal;
    else out.rootComponent.clear();

    const Value* schema = root.getField("schema");
    if (!schema || !schema->isObject()) return true;

    // Parse custom actions first so PropSchema can recognize action $refs
    if (const Value* acts = schema->getField("actions")) {
        if (acts->isObject() && acts->objVal) {
            for (const auto& kv : *acts->objVal) {
                ActionSchema as;
                as.name = kv.first;
                if (const Value* d = kv.second.getField("description")) as.description = d->strVal;
                if (const Value* params = kv.second.getField("params")) {
                    std::vector<std::string> reqs;
                    if (const Value* r = params->getField("required")) {
                        if (r->isArray() && r->arrVal) {
                            for (const auto& rv : *r->arrVal) reqs.push_back(rv.strVal);
                        }
                    }
                    if (const Value* props = params->getField("properties")) {
                        if (props->isObject() && props->objVal) {
                            for (const auto& pkv : *props->objVal) {
                                bool isReq = false;
                                for (const auto& rq : reqs) if (rq == pkv.first) isReq = true;
                                as.params.push_back(parsePropSchema(pkv.first, pkv.second, isReq, "", out));
                            }
                        }
                    }
                }
                out.addAction(std::move(as));
            }
        }
    }

    // Parse custom functions
    if (const Value* funcs = schema->getField("functions")) {
        if (funcs->isObject() && funcs->objVal) {
            for (const auto& kv : *funcs->objVal) {
                FunctionSchema fs;
                fs.name = kv.first;
                if (const Value* d = kv.second.getField("description")) fs.description = d->strVal;
                if (const Value* ret = kv.second.getField("returns")) {
                    if (const Value* rt = ret->getField("type")) fs.returnType = parseJsonType(rt->strVal);
                }
                if (const Value* params = kv.second.getField("params")) {
                    std::vector<std::string> reqs;
                    if (const Value* r = params->getField("required")) {
                        if (r->isArray() && r->arrVal) {
                            for (const auto& rv : *r->arrVal) reqs.push_back(rv.strVal);
                        }
                    }
                    if (const Value* props = params->getField("properties")) {
                        if (props->isObject() && props->objVal) {
                            for (const auto& pkv : *props->objVal) {
                                bool isReq = false;
                                for (const auto& rq : reqs) if (rq == pkv.first) isReq = true;
                                fs.params.push_back(parsePropSchema(pkv.first, pkv.second, isReq, "", out));
                            }
                        }
                    }
                }
                out.addFunction(std::move(fs));
            }
        }
    }

    // Parse components from schema.properties + schema.$defs + top-level components signatures
    const Value* defs = schema->getField("$defs");
    const Value* topComps = root.getField("components");
    const Value* schemaProps = schema->getField("properties");

    if (schemaProps && schemaProps->isObject() && schemaProps->objVal && defs && defs->isObject()) {
        for (const auto& kv : *schemaProps->objVal) {
            const std::string& compName = kv.first;
            const Value* defObj = defs->getField(compName);
            if (!defObj || !defObj->isObject()) continue;

            ComponentSchema cs;
            cs.name = compName;
            if (const Value* d = defObj->getField("description")) cs.description = d->strVal;
            if (topComps) {
                if (const Value* tc = topComps->getField(compName)) {
                    if (const Value* sg = tc->getField("signature")) cs.signature = sg->strVal;
                }
            }

            std::vector<std::string> reqs;
            if (const Value* r = defObj->getField("required")) {
                if (r->isArray() && r->arrVal) {
                    for (const auto& rv : *r->arrVal) reqs.push_back(rv.strVal);
                }
            }

            if (const Value* props = defObj->getField("properties")) {
                if (props->isObject() && props->objVal) {
                    for (const auto& pkv : *props->objVal) {
                        bool isReq = false;
                        for (const auto& rq : reqs) if (rq == pkv.first) isReq = true;
                        cs.props.push_back(parsePropSchema(pkv.first, pkv.second, isReq, cs.signature, out));
                    }
                }
            }
            out.addComponent(std::move(cs));
        }
    }

    return true;
}

std::string LibrarySpec::generateSystemPrompt() const {
    std::ostringstream os;
    os << "You generate native Nintendo 3DS user interfaces using OpenUI Lang 1.0.\n"
       << "CRITICAL RULES:\n"
       << "1. Output ONLY valid OpenUI Lang statements, one per line (`name = Expression`). No prose, no markdown fences.\n"
       << "2. Arguments are STRICTLY POSITIONAL in the exact order shown in each signature. NEVER use named arguments (never `title: \"...\"` or `title=\"...\"`). Use `null` to skip an optional middle argument.\n"
       << "3. Write `root = " << (rootComponent.empty() ? "Stack" : rootComponent)
       << "(...)` on the VERY FIRST LINE, then children, then data, so the UI streams in top-down. Forward references are fine.\n"
       << "4. The 3DS has two screens. Display components (headers, text, Stat/Metric, charts, tables, lists, callouts, tags) go to the 400x240 top screen, which shows stereoscopic 3D. Controls (Button, Buttons, Form, Input, Select, Slider, Switch, RadioGroup, CheckBoxGroup, the Tabs strip) go to the 320x240 bottom touchscreen. Use DualScreen(top, bottom) only to place things explicitly.\n"
       << "5. Give the bottom screen something to do: `$state` controls (Tabs, Select, Slider, Switch) and 2-3 follow-up `Button(\"...\", @ToAssistant(\"...\"))` actions.\n"
       << "6. Screens are small: keep text short, prefer Stat tiles, charts and lists over paragraphs. Use Stack(..., \"row\") for 2-3 Stat tiles side by side.\n"
       << "7. NEVER put raw URLs or markdown links in text. Use `@OpenUrl(\"https://...\")` on a Button only for an optional external link; never replace follow-up @ToAssistant buttons with links.\n"
       << "8. Images load over Wi-Fi: ImageBlock(\"https://...\", \"alt\") takes direct JPEG, PNG, GIF or BMP URLs (not WebP or SVG). Only use image URLs you know exist.\n\n"
       << "EXAMPLE:\n"
       << "root = Stack([hdr, kpis, chartCard, ctrl, followUps])\n"
       << "hdr = Header(\"Sales Overview\", \"Live 3DS dashboard\")\n"
       << "$scale = 100\n"
       << "vals = @Round(@Each([12, 19, 15, 28], \"v\", v * $scale / 100), 1)\n"
       << "kpis = Stack([Stat(\"Total\", \"\" + @Sum(vals), \"+12%\", \"up\"), Stat(\"Peak\", \"\" + @Max(vals))], \"row\")\n"
       << "chartCard = Card([CardHeader(\"Quarterly units\"), BarChart([\"Q1\", \"Q2\", \"Q3\", \"Q4\"], [Series(\"Units\", vals)])])\n"
       << "ctrl = Slider(\"scale\", \"continuous\", 50, 200, 10, [100], \"Scale %\", null, $scale)\n"
       << "followUps = Buttons([Button(\"Monthly breakdown\", @ToAssistant(\"Show the monthly breakdown\"), \"primary\"), Button(\"Reset\", @Reset($scale), \"secondary\")])\n\n"
       << "Available Components (positional argument order):\n";

    for (const auto& name : componentOrder) {
        auto it = components.find(name);
        if (it == components.end()) continue;
        const auto& c = it->second;
        os << "- " << (c.signature.empty() ? c.buildHint() : c.signature);
        if (!c.description.empty()) os << " — " << c.description;
        os << "\n";
    }
    return os.str();
}

static PropSchema mkProp(std::string name, PropType type, bool req = false,
                         bool bindable = false, std::vector<std::string> enums = {},
                         PropType itemType = PropType::Any, bool itemCompOnly = false) {
    PropSchema p;
    p.name = std::move(name);
    p.type = type;
    p.required = req;
    p.bindable = bindable;
    p.enumValues = std::move(enums);
    p.itemType = itemType;
    p.itemComponentOnly = itemCompOnly;
    return p;
}

// Shorthands. Props the renderer's normalizer disambiguates (older 3DS argument orders,
// strings-or-components) are typed Any so the evaluator does not drop them.
static PropSchema req(std::string n, PropType t = PropType::Any) { return mkProp(std::move(n), t, true); }
static PropSchema opt(std::string n, PropType t = PropType::Any) { return mkProp(std::move(n), t, false); }
static PropSchema bind(std::string n) { return mkProp(std::move(n), PropType::Any, false, true); }
static PropSchema str(std::string n, bool required = false) { return mkProp(std::move(n), PropType::String, required); }
static PropSchema act(std::string n) { return mkProp(std::move(n), PropType::Action, false); }

LibrarySpec createStandard3DSLibrary() {
    LibrarySpec lib;
    lib.id = "openui3ds";
    lib.version = "1.1.0";
    lib.rootComponent = "Stack";

    auto add = [&lib](const char* name, const char* signature, const char* description,
                      std::vector<PropSchema> props) {
        lib.addComponent({name, description, signature, std::move(props)});
    };

    // ---- Layout (openuiLibrary signatures) ----
    add("Stack", "Stack(children: Component[], direction?: \"column\" | \"row\", gap?: \"none\" | \"xs\" | \"s\" | \"m\" | \"l\" | \"xl\" | \"2xl\", align?: string, justify?: string, wrap?: boolean)",
        "Vertical or horizontal layout. Use as the root.",
        {req("children", PropType::Array), opt("direction"), opt("gap"), opt("align"), opt("justify"), opt("wrap")});
    add("Card", "Card(children: Component[], variant?: \"card\" | \"sunk\" | \"clear\", direction?: \"column\" | \"row\", gap?: string, align?: string, justify?: string, wrap?: boolean)",
        "Panel that groups related content. Put a CardHeader first for a title.",
        {req("children"), opt("variant"), opt("direction"), opt("gap"), opt("align"), opt("justify"), opt("wrap")});
    add("CardHeader", "CardHeader(title?: string, subtitle?: string)", "Title and subtitle",
        {opt("title"), opt("subtitle")});
    add("Tabs", "Tabs(items: TabItem[], activeTab?: $binding<string>)", "Tabbed views; the tab strip sits on the touchscreen",
        {req("items", PropType::Array), bind("activeTab")});
    add("TabItem", "TabItem(value: string, trigger: string, content: Component[])", "One tab: id, label, content",
        {req("value"), opt("trigger"), req("content", PropType::Array)});
    add("Accordion", "Accordion(items: AccordionItem[])", "Collapsible sections, one open at a time",
        {req("items", PropType::Array)});
    add("AccordionItem", "AccordionItem(value: string, trigger: string, content: Component[])", "One section",
        {req("value"), opt("trigger"), req("content", PropType::Array)});
    add("Steps", "Steps(items: StepsItem[])", "Numbered step-by-step guide", {req("items", PropType::Array)});
    add("StepsItem", "StepsItem(title: string, details: string)", "One step", {req("title"), opt("details")});
    add("Carousel", "Carousel(children: Stack[], variant?: \"card\" | \"sunk\")", "Slides shown one at a time, with arrows on the touchscreen",
        {req("children", PropType::Array), opt("variant")});
    add("Separator", "Separator(orientation?: \"horizontal\" | \"vertical\", decorative?: boolean)", "Divider line",
        {opt("orientation"), opt("decorative")});
    add("Modal", "Modal(title: string, open: $binding<boolean>, children: Component[], size?: string)",
        "Dialog over the page while open is true; X or B closes it", {str("title", true), bind("open"), req("children", PropType::Array), opt("size")});

    // ---- Content ----
    add("TextContent", "TextContent(text: string, size?: \"small\" | \"default\" | \"large\" | \"small-heavy\" | \"large-heavy\")",
        "Text block; supports markdown", {req("text"), opt("size")});
    add("MarkDownRenderer", "MarkDownRenderer(textMarkdown: string, variant?: \"clear\" | \"card\" | \"sunk\")",
        "Markdown text", {req("textMarkdown"), opt("variant")});
    add("Callout", "Callout(variant: \"info\" | \"warning\" | \"error\" | \"success\" | \"neutral\", title: string, description?: string, visible?: $binding<boolean>)",
        "Highlighted message", {req("variant"), req("title"), opt("description"), bind("visible")});
    add("TextCallout", "TextCallout(variant?: \"neutral\" | \"info\" | \"warning\" | \"success\" | \"danger\", title?: string, description?: string)",
        "Text callout", {opt("variant"), opt("title"), opt("description")});
    add("Image", "Image(alt: string, src?: string)", "Image from a URL or data: URI (JPEG, PNG, GIF or BMP)",
        {req("alt"), opt("src")});
    add("ImageBlock", "ImageBlock(src: string, alt?: string)", "Image block", {req("src"), opt("alt")});
    add("ImageGallery", "ImageGallery(images: {src: string, alt?: string}[])", "Image grid", {req("images")});
    add("CodeBlock", "CodeBlock(language: string, codeString: string)", "Code snippet", {req("language"), opt("codeString")});
    add("InlineHeader", "InlineHeader(heading: string, description?: string)", "Compact heading", {req("heading"), opt("description")});
    add("Label", "Label(text: string)", "Small label", {req("text")});

    // ---- Tables & data display ----
    add("Table", "Table(columns: Col[], rows?: (string | number)[][], caption?: string)",
        "Data table. Either Col(label, data[]) columns, or column names plus rows.",
        {req("columns", PropType::Array), opt("rows"), opt("caption")});
    add("Col", "Col(label: string, data?: any[], type?: \"string\" | \"number\" | \"action\")", "Table column",
        {req("label"), opt("data"), opt("type")});
    add("TagBlock", "TagBlock(tags: string[], size?: \"sm\" | \"md\" | \"lg\")", "Row of tags", {req("tags", PropType::Array), opt("size")});
    add("Tag", "Tag(text: string, icon?: string, size?: \"sm\" | \"md\" | \"lg\", variant?: \"neutral\" | \"info\" | \"success\" | \"warning\" | \"danger\")",
        "Pill badge", {req("text"), opt("icon"), opt("size"), opt("variant")});
    add("ListBlock", "ListBlock(items: ListItem[], variant?: \"number\" | \"image\", size?: \"default\" | \"small\")",
        "List of rows", {req("items", PropType::Array), opt("variant"), opt("size")});
    add("ListItem", "ListItem(title: string, subtitle?: string, image?: {src: string, alt: string}, actionLabel?: string, action?: ActionExpression)",
        "List row; tappable when it has an action", {req("title"), opt("subtitle"), opt("image"), opt("actionLabel"), opt("action")});
    add("EntityList", "EntityList(rows: {left: string, right: string}[], size?: \"small\" | \"default\", header?: {left, right}, footer?: {left, right})",
        "Two-column name / value list", {req("rows", PropType::Array), opt("size"), opt("header"), opt("footer")});
    add("Stat", "Stat(label: string, value: string, change?: string, trend?: \"up\" | \"down\" | \"neutral\")",
        "KPI tile that pops out in 3D", {req("label"), req("value"), opt("change"), opt("trend")});

    // ---- Charts ----
    const char* barSig = "(labels: string[], series: Series[], variant?: \"grouped\" | \"stacked\", xLabel?: string, yLabel?: string, height?: number)";
    const char* lineSig = "(labels: string[], series: Series[], variant?: \"linear\" | \"natural\" | \"step\", xLabel?: string, yLabel?: string, height?: number)";
    auto chart2D = [&](const char* name, const char* sig, const char* desc) {
        add(name, (std::string(name) + sig).c_str(), desc,
            {req("labels", PropType::Array), req("series", PropType::Array), opt("variant"), opt("xLabel"), opt("yLabel"), opt("height")});
    };
    chart2D("BarChart", barSig, "Vertical bars comparing categories (3D depth bars)");
    chart2D("LineChart", lineSig, "Trend over categories");
    chart2D("AreaChart", lineSig, "Filled trend");
    chart2D("HorizontalBarChart", barSig, "Horizontal bars; good for long labels and rankings");
    add("RadarChart", "RadarChart(labels: string[], series: Series[])", "Compare several variables on one spider chart",
        {req("labels", PropType::Array), req("series", PropType::Array)});
    add("Series", "Series(category: string, values: number[])", "One data series", {req("category"), req("values", PropType::Array)});
    add("PieChart", "PieChart(labels: string[], values: number[], variant?: \"pie\" | \"donut\")", "Part-to-whole",
        {req("labels", PropType::Array), opt("values"), opt("variant"), opt("appearance")});
    add("RadialChart", "RadialChart(labels: string[], values: number[])", "Concentric arcs, one per value",
        {req("labels", PropType::Array), opt("values")});
    add("SingleStackedBarChart", "SingleStackedBarChart(labels: string[], values: number[])", "One stacked bar",
        {req("labels", PropType::Array), opt("values")});
    add("Slice", "Slice(category: string, value: number)", "One slice", {req("category"), req("value")});

    // ---- Forms ----
    add("Form", "Form(name: string, buttons: Buttons, fields: FormControl[])", "Form with validation and submit buttons",
        {str("name", true), opt("buttons"), opt("fields")});
    add("FormControl", "FormControl(label: string, input: Input | TextArea | Select | DatePicker | Slider | CheckBoxGroup | RadioGroup, hint?: string)",
        "Labelled field", {req("label"), mkProp("input", PropType::Component, true), opt("hint")});
    add("Input", "Input(name: string, placeholder?: string, type?: \"text\" | \"email\" | \"password\" | \"number\" | \"url\", rules?: {required?, email?, minLength?, ...}, value?: $binding<string>)",
        "Text field; opens the 3DS software keyboard", {str("name", true), opt("placeholder"), opt("type"), opt("rules"), bind("value")});
    add("TextArea", "TextArea(name: string, placeholder?: string, rows?: number, rules?: {}, value?: $binding<string>)",
        "Multi-line text field", {str("name", true), opt("placeholder"), opt("rows"), opt("rules"), bind("value")});
    add("Select", "Select(name: string, items: SelectItem[], placeholder?: string, rules?: {}, value?: $binding<string>)",
        "Option picker", {str("name", true), req("items", PropType::Array), opt("placeholder"), opt("rules"), bind("value"), opt("size")});
    add("SelectItem", "SelectItem(value: string, label: string)", "Option", {req("value"), req("label")});
    add("DatePicker", "DatePicker(name: string, mode?: \"single\" | \"range\", rules?: {}, value?: $binding<string>)",
        "Calendar date picker; range mode stores {from, to}", {str("name", true), opt("mode"), opt("rules"), bind("value")});
    add("Slider", "Slider(name: string, variant: \"continuous\" | \"discrete\", min: number, max: number, step?: number, defaultValue?: number[], label?: string, rules?: {}, value?: $binding<number>)",
        "Numeric slider (touch or D-pad)", {str("name", true), opt("variant"), opt("min"), opt("max"), opt("step"), opt("defaultValue"), opt("label"), opt("rules"), bind("value")});
    add("CheckBoxGroup", "CheckBoxGroup(name: string, items: CheckBoxItem[], rules?: {}, value?: $binding)", "Checkboxes",
        {str("name", true), req("items", PropType::Array), opt("rules"), bind("value")});
    add("CheckBoxItem", "CheckBoxItem(label: string, description: string, name: string, defaultChecked?: boolean)", "One checkbox",
        {req("label"), opt("description"), opt("name"), opt("defaultChecked")});
    add("RadioGroup", "RadioGroup(name: string, items: RadioItem[], defaultValue?: string, rules?: {}, value?: $binding<string>)",
        "Pick one option", {str("name", true), req("items", PropType::Array), opt("defaultValue"), opt("rules"), bind("value")});
    add("RadioItem", "RadioItem(label: string, description: string, value: string)", "One option",
        {req("label"), opt("description"), req("value")});
    add("SwitchGroup", "SwitchGroup(name: string, items: SwitchItem[], variant?: \"clear\" | \"card\" | \"sunk\", value?: $binding)", "Toggles",
        {str("name", true), req("items", PropType::Array), opt("variant"), bind("value")});
    add("SwitchItem", "SwitchItem(label?: string, description?: string, name?: string, defaultChecked?: boolean)", "One toggle",
        {opt("label"), opt("description"), opt("name"), opt("defaultChecked")});

    // ---- Buttons ----
    add("Button", "Button(label: string, action?: ActionExpression, variant?: \"primary\" | \"secondary\" | \"tertiary\", type?: \"normal\" | \"destructive\", size?: string)",
        "Button. Without an action it sends its label to the assistant.",
        {req("label"), act("action"), opt("variant"), opt("type"), opt("size")});
    add("Buttons", "Buttons(buttons: Button[], direction?: \"row\" | \"column\")", "Button group",
        {req("buttons", PropType::Array), opt("direction")});

    // ---- 3DS additions ----
    add("DualScreen", "DualScreen(top: Component[], bottom: Component[])",
        "3DS only: put components on the top (3D) and bottom (touch) screens explicitly",
        {mkProp("top", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("bottom", PropType::Array, true, false, {}, PropType::Component, true)});
    add("Header", "Header(title: string, subtitle?: string)", "3DS: large page header", {req("title"), opt("subtitle")});
    add("Text", "Text(text: string, variant?: \"body\" | \"heading\" | \"caption\" | \"bold\" | \"muted\")", "3DS: one line or paragraph of text",
        {req("text"), opt("variant"), opt("subtext"), opt("subtextVariant"), opt("size")});
    add("Metric", "Metric(label: string, value: any, delta?: string, trend?: \"up\" | \"down\" | \"neutral\")", "3DS: same as Stat",
        {req("label"), req("value"), opt("delta"), opt("trend")});
    add("ProgressBar", "ProgressBar(label: string, value: number, max?: number, color?: \"blue\" | \"green\" | \"amber\" | \"red\" | \"purple\")",
        "3DS: progress bar", {req("label"), req("value"), opt("max"), opt("color")});
    add("Switch", "Switch(name: string, label: string, value?: $binding<boolean>)", "3DS: single toggle",
        {str("name", true), req("label"), bind("value")});
    add("Row", "Row(children: Component[])", "Horizontal layout (also Row(title, badge?, action?) for compact list rows)",
        {req("title"), opt("badge"), opt("action")});
    add("Chart", "Chart(type: \"bar\" | \"line\" | \"area\" | \"pie\", labels: string[], series: {name: string, values: number[]}[], title?: string)",
        "Chart from plain data", {req("type"), req("labels", PropType::Array), req("series", PropType::Array), opt("title")});

    return lib;
}

} // namespace openui

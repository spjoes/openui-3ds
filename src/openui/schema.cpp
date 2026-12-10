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
       << "1. Output ONLY valid OpenUI Lang statements, one per line (`name = Expression`). No prose or explanation.\n"
       << "2. Arguments are STRICTLY POSITIONAL in the exact order shown in each signature. NEVER use named arguments (e.g. NEVER write `top: [...]` or `title=\"...\"`). Use `null` to skip an optional middle argument.\n"
       << "3. Write `root = " << (rootComponent.empty() ? "Stack" : rootComponent)
       << "(...)` on the VERY FIRST LINE so the UI streams immediately. Forward references (hoisting) are supported.\n"
       << "4. The 3DS automatically routes visual components (Header, Metric, BarChart, LineChart, PieChart, Table, Text, Tag, Callout, ProgressBar) to the 400x240 Stereoscopic 3D Top Screen, and interactive controls (Slider, Switch, Select, Input, Button, Buttons, Form, Tabs) to the 320x240 Bottom Touchscreen.\n"
       << "5. Prioritize rich interactive UI on the Bottom Touchscreen: use `$state` controls (Tabs, Select, Slider, Switch) and follow-up `Button(..., @ToAssistant(...))` actions so users can explore, filter, and ask follow-ups natively.\n"
       << "6. NEVER embed raw URLs or markdown links like `[site](https://...)` inside `Text(...)`. Reserve `@OpenUrl(\"https://...\")` strictly for optional external website links when relevant—never replace follow-up `@ToAssistant` buttons with `@OpenUrl`.\n\n"
       << "WORKING EXAMPLE:\n"
       << "root = Stack([hdr, kpis, chart, ctrl])\n"
       << "hdr = Header(\"Sales Overview\", \"Live 3DS Dashboard\")\n"
       << "$scale = 100\n"
       << "vals = @Round(@Each([12, 19, 15, 28], \"v\", v * $scale / 100), 1)\n"
       << "kpis = Stack([Metric(\"Total\", @Sum(vals)), Metric(\"Peak\", @Max(vals))], \"row\")\n"
       << "chart = BarChart([\"Q1\", \"Q2\", \"Q3\", \"Q4\"], [Series(\"Units\", vals)], \"Quarterly Units\")\n"
       << "ctrl = Card([Slider(\"Scale %\", 50, 200, 10, $scale), Buttons([Button(\"Reset\", @Reset($scale), \"secondary\"), Button(\"Drill Down\", @ToAssistant(\"Show monthly breakdown\"), \"primary\")])], \"Controls\")\n\n"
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

LibrarySpec createStandard3DSLibrary() {
    LibrarySpec lib;
    lib.id = "openui3ds";
    lib.version = "1.0.0";
    lib.rootComponent = "Stack";

    // Layout & Structure
    lib.addComponent({"DualScreen", "Explicitly splits children across the 3DS Top (3D) and Bottom (Touch) screens",
        "DualScreen(top: Component[], bottom: Component[])",
        {mkProp("top", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("bottom", PropType::Array, true, false, {}, PropType::Component, true)}});

    lib.addComponent({"Stack", "Lays out children vertically or horizontally",
        "Stack(children: Component[], direction?: \"column\" | \"row\", gap?: number)",
        {mkProp("children", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("direction", PropType::String, false, false, {"column", "row"}),
         mkProp("gap", PropType::Number, false)}});

    lib.addComponent({"Card", "A styled container card with optional title and 3D depth elevation",
        "Card(children: Component[], title?: string, variant?: \"default\" | \"elevated\" | \"accent\")",
        {mkProp("children", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("title", PropType::String, false),
         mkProp("variant", PropType::String, false, false, {"default", "elevated", "accent"})}});

    lib.addComponent({"CardHeader", "Title and optional subtitle header inside a Card",
        "CardHeader(title: string, subtitle?: string)",
        {mkProp("title", PropType::String, true),
         mkProp("subtitle", PropType::String, false)}});

    lib.addComponent({"Header", "Prominent section or page header",
        "Header(title: string, subtitle?: string)",
        {mkProp("title", PropType::String, true),
         mkProp("subtitle", PropType::String, false)}});

    lib.addComponent({"Separator", "Horizontal divider line",
        "Separator(label?: string)",
        {mkProp("label", PropType::String, false)}});

    lib.addComponent({"Tabs", "Tabbed view container",
        "Tabs(items: TabItem[], activeTab?: $binding<string>)",
        {mkProp("items", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("activeTab", PropType::String, false, true)}});

    lib.addComponent({"TabItem", "Single tab with value, label, and content",
        "TabItem(value: string, label: string, content: Component[])",
        {mkProp("value", PropType::String, true),
         mkProp("label", PropType::String, true),
         mkProp("content", PropType::Array, true, false, {}, PropType::Component, true)}});

    // Typography & Display
    lib.addComponent({"Text", "Text block with optional size/style variant",
        "Text(text: string, variant?: \"body\" | \"heading\" | \"caption\" | \"bold\" | \"muted\")",
        {mkProp("text", PropType::String, true),
         mkProp("variant", PropType::String, false, false, {"body", "heading", "caption", "bold", "muted"})}});

    lib.addComponent({"TextContent", "Standard OpenUI text content block",
        "TextContent(text: string, size?: \"small\" | \"default\" | \"large\" | \"large-heavy\" | \"small-heavy\")",
        {mkProp("text", PropType::String, true),
         mkProp("size", PropType::String, false, false, {"small", "default", "large", "large-heavy", "small-heavy"})}});

    lib.addComponent({"Tag", "Colored pill badge",
        "Tag(text: string, color?: \"gray\" | \"blue\" | \"green\" | \"red\" | \"amber\" | \"purple\")",
        {mkProp("text", PropType::String, true),
         mkProp("color", PropType::String, false, false, {"gray", "blue", "green", "red", "amber", "purple"})}});

    lib.addComponent({"TagBlock", "Horizontal group of tags",
        "TagBlock(tags: Tag[])",
        {mkProp("tags", PropType::Array, true, false, {}, PropType::Component, true)}});

    lib.addComponent({"Callout", "Highlighted info/warning/success/error banner",
        "Callout(variant: \"info\" | \"warning\" | \"success\" | \"error\", title: string, description?: string)",
        {mkProp("variant", PropType::String, true, false, {"info", "warning", "success", "error"}),
         mkProp("title", PropType::String, true),
         mkProp("description", PropType::String, false)}});

    lib.addComponent({"Metric", "KPI metric tile with stereoscopic 3D pop-out on 3DS top screen",
        "Metric(label: string, value: any, delta?: string, trend?: \"up\" | \"down\" | \"neutral\")",
        {mkProp("label", PropType::String, true),
         mkProp("value", PropType::Any, true),
         mkProp("delta", PropType::String, false),
         mkProp("trend", PropType::String, false, false, {"up", "down", "neutral"})}});

    lib.addComponent({"ProgressBar", "Horizontal progress indicator (0-100)",
        "ProgressBar(label: string, value: number, max?: number, color?: string)",
        {mkProp("label", PropType::String, true),
         mkProp("value", PropType::Number, true),
         mkProp("max", PropType::Number, false),
         mkProp("color", PropType::String, false)}});

    lib.addComponent({"CodeBlock", "Monospace code snippet block",
        "CodeBlock(code: string, language?: string)",
        {mkProp("code", PropType::String, true),
         mkProp("language", PropType::String, false)}});

    lib.addComponent({"ListBlock", "Structured list of ListItem rows",
        "ListBlock(items: ListItem[], title?: string)",
        {mkProp("items", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("title", PropType::String, false)}});

    lib.addComponent({"ListItem", "Row item with title, optional subtitle, trailing badge/text, and click action",
        "ListItem(title: string, subtitle?: string, trailing?: any, action?: ActionExpression)",
        {mkProp("title", PropType::String, true),
         mkProp("subtitle", PropType::String, false),
         mkProp("trailing", PropType::Any, false),
         mkProp("action", PropType::Action, false)}});

    lib.addComponent({"Row", "Compact horizontal row for @Each lists",
        "Row(title: string, badge?: any, action?: any)",
        {mkProp("title", PropType::String, true),
         mkProp("badge", PropType::Any, false),
         mkProp("action", PropType::Any, false)}});

    // Data Visualization (Stereoscopic 3D enhanced on 3DS Top Screen)
    lib.addComponent({"Series", "Data series for BarChart / LineChart",
        "Series(name: string, values: number[], color?: string)",
        {mkProp("name", PropType::String, true),
         mkProp("values", PropType::Array, true, false, {}, PropType::Number),
         mkProp("color", PropType::String, false)}});

    lib.addComponent({"BarChart", "Stereoscopic 3D-capable bar chart",
        "BarChart(labels: string[], series: Series[], title?: string)",
        {mkProp("labels", PropType::Array, true),
         mkProp("series", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("title", PropType::String, false)}});

    lib.addComponent({"LineChart", "Stereoscopic 3D-capable line chart",
        "LineChart(labels: string[], series: Series[], title?: string)",
        {mkProp("labels", PropType::Array, true),
         mkProp("series", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("title", PropType::String, false)}});

    lib.addComponent({"PieChart", "Stereoscopic 3D-capable pie/donut chart",
        "PieChart(slices: Slice[], title?: string)",
        {mkProp("slices", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("title", PropType::String, false)}});

    lib.addComponent({"Slice", "Single slice for PieChart",
        "Slice(label: string, value: number, color?: string)",
        {mkProp("label", PropType::String, true),
         mkProp("value", PropType::Number, true),
         mkProp("color", PropType::String, false)}});

    lib.addComponent({"Table", "Columnar data table",
        "Table(columns: Col[])",
        {mkProp("columns", PropType::Array, true, false, {}, PropType::Component, true)}});

    lib.addComponent({"Col", "Table column with header label and cell values",
        "Col(label: string, data?: any[])",
        {mkProp("label", PropType::String, true),
         mkProp("data", PropType::Array, false)}});

    // Interactive Controls & Forms (Touchscreen + D-Pad + Native 3DS swkbd)
    lib.addComponent({"Button", "Interactive button triggering OpenUI actions",
        "Button(label: string, action?: ActionExpression, variant?: \"primary\" | \"secondary\" | \"danger\")",
        {mkProp("label", PropType::String, true),
         mkProp("action", PropType::Action, false),
         mkProp("variant", PropType::String, false, false, {"primary", "secondary", "danger"})}});

    lib.addComponent({"Buttons", "Horizontal action button group",
        "Buttons(buttons: Button[])",
        {mkProp("buttons", PropType::Array, true, false, {}, PropType::Component, true)}});

    lib.addComponent({"Form", "Form container scoping inputs and validation",
        "Form(name: string, children: Component[], buttons?: Component)",
        {mkProp("name", PropType::String, true),
         mkProp("children", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("buttons", PropType::Any, false)}});

    lib.addComponent({"FormControl", "Labeled wrapper around an input control",
        "FormControl(label: string, input: Component, hint?: string)",
        {mkProp("label", PropType::String, true),
         mkProp("input", PropType::Component, true),
         mkProp("hint", PropType::String, false)}});

    lib.addComponent({"Input", "Text input (opens native 3DS Software Keyboard on tap/A)",
        "Input(name: string, placeholder?: string, type?: string, rules?: {}, value?: $binding<string>)",
        {mkProp("name", PropType::String, true),
         mkProp("placeholder", PropType::String, false),
         mkProp("type", PropType::String, false),
         mkProp("rules", PropType::Object, false),
         mkProp("value", PropType::String, false, true)}});

    lib.addComponent({"Select", "Interactive option picker",
        "Select(name: string, items: SelectItem[], placeholder?: string, rules?: {}, value?: $binding<string>)",
        {mkProp("name", PropType::String, true),
         mkProp("items", PropType::Array, true, false, {}, PropType::Component, true),
         mkProp("placeholder", PropType::String, false),
         mkProp("rules", PropType::Object, false),
         mkProp("value", PropType::String, false, true)}});

    lib.addComponent({"SelectItem", "Option inside a Select picker",
        "SelectItem(value: string, label: string)",
        {mkProp("value", PropType::String, true),
         mkProp("label", PropType::String, true)}});

    lib.addComponent({"Slider", "Touch/D-pad numeric slider",
        "Slider(name: string, min: number, max: number, step?: number, value?: $binding<number>)",
        {mkProp("name", PropType::String, true),
         mkProp("min", PropType::Number, true),
         mkProp("max", PropType::Number, true),
         mkProp("step", PropType::Number, false),
         mkProp("value", PropType::Number, false, true)}});

    lib.addComponent({"Switch", "Boolean toggle switch",
        "Switch(name: string, label: string, value?: $binding<boolean>)",
        {mkProp("name", PropType::String, true),
         mkProp("label", PropType::String, true),
         mkProp("value", PropType::Boolean, false, true)}});

    return lib;
}

} // namespace openui

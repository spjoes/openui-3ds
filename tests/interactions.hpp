#pragma once

// Level 2: interaction cases (spec/fixtures/1.0/README.md, "Action and form cases").
// Shared by two runners. test_conformance clicks and types through the Session, the way a
// widget would. test_render_stream draws each frame with the real renderer and taps the
// widget on the touchscreen. Both compare host events, state and tool calls the same way.

#include "openui/runtime.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace interactions {

namespace fs = std::filesystem;
using openui::Value;
using openui::ValueKind;

inline std::string readFile(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

inline bool jsonValuesEqual(const Value& a, const Value& b) {
    if (a.kind != b.kind) return a.isNull() && b.isNull();
    switch (a.kind) {
        case ValueKind::Null:
        case ValueKind::Unresolved:
            return true;
        case ValueKind::Bool:
            return a.boolVal == b.boolVal;
        case ValueKind::Number:
            return std::fabs(a.numVal - b.numVal) < 1e-9;
        case ValueKind::String:
            return a.strVal == b.strVal;
        case ValueKind::Array:
            if (!a.arrVal || !b.arrVal || a.arrVal->size() != b.arrVal->size()) return false;
            for (size_t i = 0; i < a.arrVal->size(); ++i) {
                if (!jsonValuesEqual((*a.arrVal)[i], (*b.arrVal)[i])) return false;
            }
            return true;
        case ValueKind::Object:
            if (!a.objVal || !b.objVal || a.objVal->size() != b.objVal->size()) return false;
            for (const auto& kv : *a.objVal) {
                const Value* bv = b.getField(kv.first);
                if (!bv || !jsonValuesEqual(kv.second, *bv)) return false;
            }
            return true;
        default:
            return a.toConformanceJson() == b.toConformanceJson();
    }
}

inline Value toJsonValue(const Value& v) {
    Value out;
    openui::parseJson(v.toJson(), out);
    return out;
}

// The fixtures' test library (library.json), with the custom @Upper function the fixtures
// README asks for.
inline bool loadFixtureLibrary(const fs::path& fixturesRoot, openui::LibrarySpec& lib, std::string& err) {
    if (!openui::LibrarySpec::fromJson(readFile(fixturesRoot / "library.json"), lib, &err)) return false;
    if (auto* fn = const_cast<openui::FunctionSchema*>(lib.findFunction("Upper"))) {
        fn->impl = [](const openui::Object& params, std::string&) -> Value {
            for (const auto& kv : params) {
                if (kv.first == "text") {
                    std::string s = kv.second.toDisplayString();
                    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    return Value::makeString(std::move(s));
                }
            }
            return Value::makeNull();
        };
    }
    return true;
}

// How a runner performs the user's side of a case. id is the statement name of a Button or Input.
class Driver {
public:
    virtual ~Driver() = default;
    virtual void mounted(openui::Session&) {}
    virtual bool click(openui::Session& s, const std::string& id, std::string& reason) = 0;
    virtual bool type(openui::Session& s, const std::string& id, const std::string& text, std::string& reason) = 0;
};

// Every case folder under the fixtures root that has an interactions.json, sorted.
inline std::vector<fs::path> findCases(const fs::path& fixturesRoot) {
    std::vector<fs::path> out;
    if (!fs::exists(fixturesRoot)) return out;
    for (const auto& e : fs::recursive_directory_iterator(fixturesRoot)) {
        if (e.path().filename() == "interactions.json") out.push_back(e.path().parent_path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

inline bool runCase(const fs::path& caseDir, const openui::LibrarySpec& lib, Driver& driver, std::string& reason) {
    Value doc;
    if (!openui::parseJson(readFile(caseDir / "interactions.json"), doc)) {
        reason = "bad interactions.json\n";
        return false;
    }
    const Value* steps = doc.getField("interactions");
    const Value* expected = doc.getField("expected");
    if (!steps || !steps->isArray() || !steps->arrVal || !expected) {
        reason = "interactions.json has no interactions or expected\n";
        return false;
    }

    openui::Session session(lib);
    auto toolResults = std::make_shared<std::map<std::string, Value>>();
    auto toolCalls = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
    auto setTool = [&](const std::string& name, const Value& result) {
        if (!toolResults->count(name)) {
            session.registerTool(name, [name, toolResults, toolCalls](const Value& args) {
                std::string a = args.toJson();
                if (toolCalls->empty() || toolCalls->back() != std::make_pair(name, a)) {
                    toolCalls->emplace_back(name, a);  // consecutive identical calls count once
                }
                return openui::ToolCallResult{true, toolResults->at(name), ""};
            });
        }
        (*toolResults)[name] = result;
    };

    // Tool results given before the first user interaction apply before the program mounts.
    size_t i = 0;
    for (; i < steps->arrVal->size(); ++i) {
        const Value& st = (*steps->arrVal)[i];
        const Value* tool = st.getField("tool");
        if (!tool) break;
        const Value* res = st.getField("result");
        setTool(tool->strVal, res ? *res : Value::makeNull());
    }
    session.setProgram(readFile(caseDir / "input.oui"));
    driver.mounted(session);

    for (; i < steps->arrVal->size(); ++i) {
        const Value& st = (*steps->arrVal)[i];
        if (const Value* tool = st.getField("tool")) {
            const Value* res = st.getField("result");
            setTool(tool->strVal, res ? *res : Value::makeNull());
        } else if (const Value* click = st.getField("click")) {
            if (!driver.click(session, click->strVal, reason)) return false;
        } else if (const Value* type = st.getField("type")) {
            if (!type->isArray() || !type->arrVal || type->arrVal->size() != 2) {
                reason += "bad type interaction\n";
                return false;
            }
            if (!driver.type(session, (*type->arrVal)[0].strVal, (*type->arrVal)[1].strVal, reason)) return false;
        }
    }

    bool ok = true;
    if (const Value* expEvents = expected->getField("events")) {
        const auto& got = session.emittedEvents();
        size_t n = expEvents->arrVal ? expEvents->arrVal->size() : 0;
        if (got.size() != n) {
            ok = false;
            reason += "expected " + std::to_string(n) + " events, got " + std::to_string(got.size()) + "\n";
        }
        for (size_t e = 0; e < std::min(n, got.size()); ++e) {
            const Value& exp = (*expEvents->arrVal)[e];
            const openui::HostEvent& ev = got[e];
            if (!exp.objVal) continue;
            for (const auto& kv : *exp.objVal) {  // compared on the keys it lists only
                bool match = true;
                if (kv.first == "type") match = kv.second.strVal == ev.type;
                else if (kv.first == "humanFriendlyMessage") match = kv.second.strVal == ev.humanFriendlyMessage;
                else if (kv.first == "formName") match = kv.second.isNull() ? ev.formName.empty() : kv.second.strVal == ev.formName;
                else if (kv.first == "params") match = jsonValuesEqual(toJsonValue(ev.params), kv.second);
                else if (kv.first == "formState") match = jsonValuesEqual(toJsonValue(ev.formState), kv.second);
                if (!match) {
                    ok = false;
                    reason += "event " + std::to_string(e) + " " + kv.first + ": expected " + kv.second.toJson() + "\n";
                }
            }
        }
    }
    if (const Value* expState = expected->getField("state")) {
        if (expState->objVal) {
            for (const auto& kv : *expState->objVal) {
                Value got = toJsonValue(session.getState(kv.first));
                if (!jsonValuesEqual(got, kv.second)) {
                    ok = false;
                    reason += "state " + kv.first + ": got " + got.toJson() + ", expected " + kv.second.toJson() + "\n";
                }
            }
        }
    }
    if (const Value* expCalls = expected->getField("toolCalls")) {
        size_t n = expCalls->arrVal ? expCalls->arrVal->size() : 0;
        if (toolCalls->size() != n) {
            ok = false;
            reason += "expected " + std::to_string(n) + " tool calls, got " + std::to_string(toolCalls->size()) + "\n";
        }
        for (size_t c = 0; c < std::min(n, toolCalls->size()); ++c) {
            const Value& exp = (*expCalls->arrVal)[c];
            Value gotArgs;
            openui::parseJson((*toolCalls)[c].second, gotArgs);
            const Value* expTool = exp.getField("tool");
            const Value* expArgs = exp.getField("args");
            if ((expTool && expTool->strVal != (*toolCalls)[c].first) || (expArgs && !jsonValuesEqual(gotArgs, *expArgs))) {
                ok = false;
                reason += "tool call " + std::to_string(c) + ": got " + (*toolCalls)[c].first + " " + (*toolCalls)[c].second + "\n";
            }
        }
    }
    return ok;
}

}  // namespace interactions

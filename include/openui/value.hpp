#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace openui {

struct Value;
struct ComponentInstance;
struct ActionCall;
struct ActionList;

using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>; // Insertion-ordered object

struct ActionCall {
    std::string name; // Without '@', e.g., "ToAssistant", "OpenUrl", "Set", "Reset", "Run", or custom
    std::vector<Value> args;
    std::vector<std::string> rawTargets; // For @Set, @Reset, @Run deferred targets
};

struct ActionList {
    std::vector<ActionCall> actions;
};

struct ComponentInstance {
    std::string type;
    std::string statementId;
    Object props;
};

struct BindingRef {
    std::string stateName; // Includes '$', e.g. "$query"
};

enum class ValueKind : uint8_t {
    Null,
    Bool,
    Number,
    String,
    Array,
    Object,
    Component,
    Action,
    Binding,
    Unresolved
};

struct Value {
    ValueKind kind = ValueKind::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::shared_ptr<Array> arrVal;
    std::shared_ptr<Object> objVal;
    std::shared_ptr<ComponentInstance> compVal;
    std::shared_ptr<ActionList> actVal;
    std::shared_ptr<BindingRef> bindVal;

    static Value makeNull() { return Value{}; }
    static Value makeUnresolved() {
        Value v;
        v.kind = ValueKind::Unresolved;
        return v;
    }
    static Value makeBool(bool b) {
        Value v;
        v.kind = ValueKind::Bool;
        v.boolVal = b;
        return v;
    }
    static Value makeNumber(double n) {
        Value v;
        v.kind = ValueKind::Number;
        v.numVal = (std::isnan(n) || std::isinf(n)) ? 0.0 : (n == 0.0 ? 0.0 : n);
        return v;
    }
    static Value makeString(std::string s) {
        Value v;
        v.kind = ValueKind::String;
        v.strVal = std::move(s);
        return v;
    }
    static Value makeArray(Array a = {}) {
        Value v;
        v.kind = ValueKind::Array;
        v.arrVal = std::make_shared<Array>(std::move(a));
        return v;
    }
    static Value makeObject(Object o = {}) {
        Value v;
        v.kind = ValueKind::Object;
        v.objVal = std::make_shared<Object>(std::move(o));
        return v;
    }
    static Value makeComponent(ComponentInstance c) {
        Value v;
        v.kind = ValueKind::Component;
        v.compVal = std::make_shared<ComponentInstance>(std::move(c));
        return v;
    }
    static Value makeAction(ActionList a) {
        Value v;
        v.kind = ValueKind::Action;
        v.actVal = std::make_shared<ActionList>(std::move(a));
        return v;
    }
    static Value makeBinding(std::string stateName) {
        Value v;
        v.kind = ValueKind::Binding;
        v.bindVal = std::make_shared<BindingRef>(BindingRef{std::move(stateName)});
        return v;
    }

    bool isNull() const { return kind == ValueKind::Null || kind == ValueKind::Unresolved; }
    bool isUnresolved() const { return kind == ValueKind::Unresolved; }
    bool isBool() const { return kind == ValueKind::Bool; }
    bool isNumber() const { return kind == ValueKind::Number; }
    bool isString() const { return kind == ValueKind::String; }
    bool isArray() const { return kind == ValueKind::Array; }
    bool isObject() const { return kind == ValueKind::Object; }
    bool isComponent() const { return kind == ValueKind::Component; }
    bool isAction() const { return kind == ValueKind::Action; }
    bool isBinding() const { return kind == ValueKind::Binding; }

    // Ordered object helpers
    const Value* getField(const std::string& key) const;
    Value* getFieldMut(const std::string& key);
    void setField(const std::string& key, Value val);
    bool hasField(const std::string& key) const;

    // Component prop helpers
    const Value* getProp(const std::string& key) const;
    std::string getPropString(const std::string& key, const std::string& fallback = "") const;
    double getPropNumber(const std::string& key, double fallback = 0.0) const;
    bool getPropBool(const std::string& key, bool fallback = false) const;

    // ECMA-262 compatible coercions (spec/language.md section 3.1)
    double toNumber() const;
    bool toBoolean() const;
    std::string toDisplayString() const;

    // Canonical JSON string representation (for conformance tests, debugging, host events)
    std::string toJson() const;
    // Canonical conformance summary JSON (per spec/fixtures/1.0/README.md)
    std::string toConformanceJson() const;
};

// ECMA-262 helpers
double jsStringToNumber(const std::string& s, bool* outIsNaN = nullptr);
std::string jsNumberToString(double n);
bool jsLooseEquals(const Value& a, const Value& b);
bool jsStrictEquals(const Value& a, const Value& b);
std::string escapeJsonString(const std::string& s);

// Minimal self-contained JSON parser (used for tool results, LibrarySpec, conformance fixtures, SSE chunks)
bool parseJson(const std::string& text, Value& out, std::string* errOut = nullptr);

} // namespace openui

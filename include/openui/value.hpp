#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openui {

struct Value;
struct ComponentInstance;
struct ActionCall;
struct Expr;
struct ActionList;

using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>; // Insertion-ordered object

struct ActionCall {
    std::string name; // Without '@', e.g., "ToAssistant", "OpenUrl", "Set", "Reset", "Run", or custom
    std::vector<Value> args;
    // @Set only: the value expression, evaluated again when the action runs (spec 6.3), and the
    // @Each variables in scope where it was written. args[1] holds its value at build time.
    std::shared_ptr<Expr> setValueExpr = nullptr;
    std::shared_ptr<const std::unordered_map<std::string, Value>> setLocals = nullptr;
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
    void setField(const std::string& key, Value val);

    // Component prop helpers
    const Value* getProp(const std::string& key) const;
    std::string getPropString(const std::string& key, const std::string& fallback = "") const;
    double getPropNumber(const std::string& key, double fallback = 0.0) const;
    bool getPropBool(const std::string& key, bool fallback = false) const;
    // The prop's elements when it is an array, else nullptr
    const Array* getPropArray(const std::string& key) const;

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
std::string escapeJsonString(const std::string& s);

// Decodes a \uXXXX escape whose hex digits start at s[pos] (just after "\u"), appending the
// character to out as UTF-8. A high surrogate followed by a \uXXXX low surrogate is combined
// into one code point; an unpaired surrogate becomes U+FFFD. Returns how many characters were
// read from pos (4, or 10 for a pair), or 0 if s[pos..pos+3] aren't four hex digits.
size_t decodeUnicodeEscape(const std::string& s, size_t pos, std::string& out);

// JSON parser for tool results, library.json, conformance fixtures and SSE chunks
bool parseJson(const std::string& text, Value& out, std::string* errOut = nullptr);

} // namespace openui

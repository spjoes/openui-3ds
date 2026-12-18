#pragma once

#include "openui/value.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace openui {

enum class PropType : uint8_t {
    Any,
    String,
    Number,
    Boolean,
    Array,
    Object,
    Component, // Accepts any component or specific $ref component
    Action     // ActionExpression or specific action $ref
};

struct PropSchema {
    std::string name;
    PropType type = PropType::Any;
    bool required = false;
    bool bindable = false; // e.g., $binding<string>
    std::vector<std::string> enumValues;
    bool hasDefault = false;
    Value defaultValue;
    bool itemComponentOnly = false; // an array whose items must be components
};

struct ComponentSchema {
    std::string name;
    std::string description;
    std::string signature;
    std::vector<PropSchema> props; // Ordered positionally

    std::string buildHint() const;
};

using CustomFunctionImpl = std::function<Value(const Object& params, std::string& errOut)>;

struct FunctionSchema {
    std::string name;
    std::vector<PropSchema> params;
    CustomFunctionImpl impl;
};

struct ActionSchema {
    std::string name;
    std::vector<PropSchema> params;
};

struct LibrarySpec {
    std::string rootComponent = "Stack";

    std::vector<std::string> componentOrder;
    std::unordered_map<std::string, ComponentSchema> components;
    std::unordered_map<std::string, FunctionSchema> functions;
    std::unordered_map<std::string, ActionSchema> actions;

    void addComponent(ComponentSchema schema);
    void addFunction(FunctionSchema schema);
    void addAction(ActionSchema schema);

    const ComponentSchema* findComponent(const std::string& name) const;
    const FunctionSchema* findFunction(const std::string& name) const;
    const ActionSchema* findAction(const std::string& name) const;

    // Parses an OpenUI 1.0 library.json document
    static bool fromJson(const std::string& jsonText, LibrarySpec& out, std::string* errOut = nullptr);

    // An LLM system prompt describing OpenUI Lang and this library's components
    std::string generateSystemPrompt() const;
};

// The library the 3DS renderer draws: the official openuiLibrary signatures, plus 3DS
// additions such as DualScreen.
LibrarySpec createStandard3DSLibrary();

bool isBuiltinFunction(const std::string& name);
bool isBuiltinAction(const std::string& name);

} // namespace openui

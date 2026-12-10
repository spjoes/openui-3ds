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
    // For arrays: item type & whether items are component-only slots
    PropType itemType = PropType::Any;
    bool itemComponentOnly = false;
    std::vector<std::string> allowedComponentRefs;
    bool componentOnly = false;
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
    std::string description;
    std::vector<PropSchema> params;
    PropType returnType = PropType::Any;
    CustomFunctionImpl impl;
};

struct ActionSchema {
    std::string name;
    std::string description;
    std::vector<PropSchema> params;
};

struct LibrarySpec {
    std::string id = "openui3ds";
    std::string version = "1.0.0";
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

    // Load a LibrarySpec from an OpenUI 1.0 library.json file/string
    static bool fromJson(const std::string& jsonText, LibrarySpec& out, std::string* errOut = nullptr);

    // Generate an LLM system prompt describing this component library and OpenUI Lang syntax
    std::string generateSystemPrompt() const;
};

// Built-in standard OpenUI 3DS component library (28 components covering layout, typography,
// charts with stereoscopic 3D depth, tables, interactive forms, and navigation).
LibrarySpec createStandard3DSLibrary();

// Built-in reserved name checks
bool isBuiltinFunction(const std::string& name);
bool isBuiltinAction(const std::string& name);
bool isReservedForm(const std::string& name);

} // namespace openui

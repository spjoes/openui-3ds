#pragma once

#include "openui/value.hpp"

namespace openui3ds {

// Rewrites an evaluated OpenUI tree into the component shapes the 3DS renderer draws.
//
// The parser accepts the official OpenUI component signatures (the React `openuiLibrary`,
// plus `Stat`, `Row([...])` and `Chart(...)` from the framework examples). Many of those
// differ from what the renderer draws, for example `CodeBlock(language, code)`,
// `PieChart(labels, values)` or `Form(name, buttons, fields)`. This pass maps them onto a
// smaller internal set (Stack, Card, Text, Callout, BarChart, Select, Switch, ...) so the
// renderer only has one shape per component. It also accepts the 3DS-only argument orders,
// told apart by argument types.
//
// Pure function: no drawing, no session access. Bindings and actions pass through untouched.
openui::Value normalizeTree(const openui::Value& node);

} // namespace openui3ds

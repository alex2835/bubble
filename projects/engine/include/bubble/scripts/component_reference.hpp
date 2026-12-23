#pragma once
#include "bubble/types/string.hpp"

namespace bubble
{
class App;

// docs/components.md: every component App describes, for a person to read -
// what it is, its fields with their types, defaults and tooltips, what
// scripts have of it besides -, by category, and the callbacks the engine
// calls. Made from the same descriptions the inspector shows, so the two
// never differ; a test keeps the file in step.
string WriteComponentReference( App& app );
}

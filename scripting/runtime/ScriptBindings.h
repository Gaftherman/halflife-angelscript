#pragma once

#include <string>

#include <angelscript.h>

namespace hl::scripting {

class ScriptRuntime;

inline constexpr asPWORD kScriptRuntimeUserDataId = 0x484C4153u;

int RegisterRuntimeBindings(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError);

}

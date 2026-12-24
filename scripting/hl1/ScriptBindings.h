#pragma once

#include <string>

#include <angelscript.h>

namespace hl::scripting {

class ScriptRuntime;

inline constexpr asPWORD kScriptRuntimeUserDataId = 0x484C4153u;
inline constexpr asDWORD kAccessUser = 0x1u;
inline constexpr asDWORD kAccessInternal = 0x2u;

int RegisterRuntimeBindings(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError);

} // namespace hl::scripting

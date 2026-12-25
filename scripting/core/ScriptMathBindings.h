#pragma once

#include <string>

#include <angelscript.h>

namespace hl::scripting {

int RegisterVectorType(asIScriptEngine& engine, std::string& outError);
int RegisterMathHelpers(asIScriptEngine& engine, std::string& outError);
int RegisterVectorAndMath(asIScriptEngine& engine, std::string& outError);

} // namespace hl::scripting

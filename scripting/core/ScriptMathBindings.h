#pragma once

#include <string>
#include <vector>

#include <angelscript.h>

namespace hl::scripting {

namespace jit {
struct Vec3IntrinsicConfig;
struct MathIntrinsicEntry;
struct PodCtorEntry;
} // namespace jit

int RegisterVectorType(asIScriptEngine& engine, std::string& outError);
int RegisterMathHelpers(asIScriptEngine& engine, std::string& outError);
int RegisterVectorAndMath(asIScriptEngine& engine, std::string& outError);

void FillVec3JitDescriptors(jit::Vec3IntrinsicConfig& outVec3, std::vector<jit::PodCtorEntry>& outPodCtors);
void FillMathJitDescriptors(std::vector<jit::MathIntrinsicEntry>& outMath);

} // namespace hl::scripting

#pragma once

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit {

bool EmitTier2Function(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats);

} // namespace hl::scripting::jit

#pragma once

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit {

struct Tier2CompileHooks {
    void* userData = nullptr;
    void (*registerInlineDep)(void* userData, asIScriptFunction* callee, asIScriptFunction* caller) = nullptr;
    JitInlineCacheSlot* (*allocPicSlot)(void* userData, asIScriptFunction* caller) = nullptr;
};

bool EmitTier2Function(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats, const Tier2CompileHooks* hooks = nullptr);

} // namespace hl::scripting::jit

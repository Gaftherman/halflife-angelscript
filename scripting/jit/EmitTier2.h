#pragma once

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit {

struct ThinCallTarget {
    void* thinVoidFn = nullptr;
    void* thinCallFn = nullptr;
    std::uint8_t argCount = 0;
    bool hasObj = false;
    bool returnsValue = false;
    bool returnsFloat = false;
    bool argIsFloat[2] = {false, false};
    bool argIsBool[2] = {false, false};
};

struct Tier2CompileHooks {
    void* userData = nullptr;
    std::uint32_t codeGeneration = 0;
    void (*registerInlineDep)(void* userData, asIScriptFunction* callee, asIScriptFunction* caller) = nullptr;
    void (*registerInlineModuleDep)(void* userData, asIScriptModule* depModule, asIScriptFunction* caller) = nullptr;
    JitInlineCacheSlot* (*allocPicSlot)(void* userData, asIScriptFunction* caller) = nullptr;
    void (*notifyAdaptiveGuardMiss)(void* userData, asIScriptFunction* func,
                                    std::uint32_t generation) noexcept = nullptr;
    bool (*lookupThinCall)(void* userData, asIScriptFunction* callee, ThinCallTarget& out) = nullptr;
    std::uint32_t (*getObservedReceiverFreq)(void* userData, asIScriptFunction* caller,
                                             void* receiverType) noexcept = nullptr;
};

using FastThinVoidFn = void (*)(void* obj);
using FastThinCallFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1);
using FastThinGuardedFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1, std::uint32_t* outRet);

bool EmitTier2Function(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats, const Tier2CompileHooks* hooks = nullptr);

bool EmitThinVoidFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                          const JitConfig& config, JitCompilerStats& stats);

bool EmitThinTypedFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                           const JitConfig& config, JitCompilerStats& stats);

bool EmitThinGuardedFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                             const JitConfig& config, JitCompilerStats& stats);

} // namespace hl::scripting::jit

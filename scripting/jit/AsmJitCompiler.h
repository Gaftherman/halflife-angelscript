#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <angelscript.h>
#include <asmjit/core/jit_runtime.h>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit {

class AsmJitCompiler;

struct Tier1OsrSlot {
    AsmJitCompiler* owner = nullptr;
    asIScriptFunction* func = nullptr;
    std::int32_t hotCounter = 0;
    std::int32_t failed = 0;
    asJITFunction tier2Fn = nullptr;
};

class AsmJitCompiler final : public asIJITCompilerV2 {
public:
    AsmJitCompiler(const JitConfig& config, asIScriptEngine& engine);
    ~AsmJitCompiler() override;

    AsmJitCompiler(const AsmJitCompiler&) = delete;
    AsmJitCompiler& operator=(const AsmJitCompiler&) = delete;

    void NewFunction(asIScriptFunction* scriptFunc) override;
    void CleanFunction(asIScriptFunction* scriptFunc, asJITFunction jitFunc) override;

    asDWORD HandleTier2Osr(asSVMRegisters* regs, Tier1OsrSlot* slot, asPWORD targetJitArg);

    JitCompilerStats GetStats() const noexcept;
    const CpuCapabilities& GetCpuCapabilities() const noexcept;
    std::string GetCpuSummary() const;
    bool IsSupported() const noexcept;
    const JitConfig& GetConfig() const noexcept;

    static void LazyCompileTrampoline(asSVMRegisters* regs, asPWORD jitArg);

private:
    struct CompiledEntry {
        asIScriptFunction* func = nullptr;
        asJITFunction code = nullptr;
        std::size_t codeSize = 0;
        bool isTier2 = false;
    };

    struct LazySlot {
        AsmJitCompiler* owner = nullptr;
        asIScriptFunction* func = nullptr;
        std::atomic<std::size_t> countdown{0};
        std::atomic<bool> resolved{false};
        std::vector<std::size_t> entryWordOffsets;
    };

    asJITFunction CompileTier1Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize, Tier1OsrSlot* osrSlot);
    asJITFunction CompileTier2Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize);
    void ReleaseEntryLocked(asJITFunction jitFunc) noexcept;
    static void RegisterInlineDepThunk(void* userData, asIScriptFunction* callee, asIScriptFunction* caller);
    static JitInlineCacheSlot* AllocPicSlotThunk(void* userData, asIScriptFunction* caller);
    void ClearPicRefsLocked(asIScriptFunction* targetFunc, asJITFunction targetJit) noexcept;
    void InvalidateInlineDependentsLocked(asIScriptFunction* calleeFunc);

    JitConfig m_config;
    asIScriptEngine& m_engine;
    CpuCapabilities m_caps;
    asmjit::JitRuntime m_runtime;
    JitCompilerStats m_stats;

    mutable std::mutex m_mutex;
    std::unordered_map<asJITFunction, CompiledEntry> m_entries;
    std::unordered_map<asIScriptFunction*, asJITFunction> m_tier1ByFunc;
    std::unordered_map<asIScriptFunction*, std::vector<asJITFunction>> m_retiredByFunc;
    std::unordered_map<asIScriptFunction*, LazySlot*> m_lazySlots;
    std::unordered_map<asIScriptFunction*, Tier1OsrSlot*> m_osrSlots;
    std::unordered_map<asIScriptFunction*, std::vector<asIScriptFunction*>> m_inlineDependents;
    std::unordered_map<asIScriptFunction*, std::vector<JitInlineCacheSlot*>> m_picSlotsByFunc;
};

} // namespace hl::scripting::jit

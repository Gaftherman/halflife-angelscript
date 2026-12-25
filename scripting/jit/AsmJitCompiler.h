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

#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit {

class AsmJitCompiler final : public asIJITCompilerV2 {
public:
    AsmJitCompiler(const JitConfig& config, asIScriptEngine& engine);
    ~AsmJitCompiler() override;

    AsmJitCompiler(const AsmJitCompiler&) = delete;
    AsmJitCompiler& operator=(const AsmJitCompiler&) = delete;

    void NewFunction(asIScriptFunction* scriptFunc) override;
    void CleanFunction(asIScriptFunction* scriptFunc, asJITFunction jitFunc) override;

    JitCompilerStats GetStats() const noexcept;
    const CpuCapabilities& GetCpuCapabilities() const noexcept;
    std::string GetCpuSummary() const;
    bool IsSupported() const noexcept;
    const JitConfig& GetConfig() const noexcept;

private:
    struct CompiledEntry {
        asIScriptFunction* func = nullptr;
        asJITFunction code = nullptr;
        std::size_t codeSize = 0;
        bool isLazyStub = false;
    };

    struct LazySlot {
        AsmJitCompiler* owner = nullptr;
        asIScriptFunction* func = nullptr;
        std::atomic<std::size_t> countdown{0};
        std::atomic<bool> resolved{false};
        std::vector<std::size_t> entryWordOffsets;
    };

    static void LazyCompileTrampoline(asSVMRegisters* regs, asPWORD jitArg);
    asJITFunction CompileFunctionImpl(asIScriptFunction* scriptFunc, std::size_t& outCodeSize);
    void ReleaseEntryLocked(asJITFunction jitFunc) noexcept;

    JitConfig m_config;
    asIScriptEngine& m_engine;
    CpuCapabilities m_caps;
    asmjit::JitRuntime m_runtime;
    JitCompilerStats m_stats;

    mutable std::mutex m_mutex;
    std::unordered_map<asJITFunction, CompiledEntry> m_entries;
    std::unordered_map<asIScriptFunction*, LazySlot*> m_lazySlots;
};

} // namespace hl::scripting::jit

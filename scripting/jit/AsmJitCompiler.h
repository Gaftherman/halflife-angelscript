#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <angelscript.h>
#include <asmjit/core/jit_runtime.h>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting::jit {

class AsmJitCompiler;
struct ThinCallTarget;

struct Tier1OsrSlot {
    AsmJitCompiler* owner = nullptr;
    asIScriptFunction* func = nullptr;
    std::int32_t hotCounter = 0;
    std::int32_t failed = 0;
    std::int32_t resetThreshold = 64;
    bool hardCompileFailed = false;
    asJITFunction tier2Fn = nullptr;
};

using FastThinVoidFn = void (*)(void* obj);
using FastThinCallFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1);
using FastThinGuardedFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1, std::uint32_t* outRet);
using FastThinArrayFn = std::uint32_t (*)(void* arrObj, std::uint32_t* outRet);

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
    std::uint64_t GetCodeEpoch() const noexcept {
        return m_codeEpoch.load(std::memory_order_acquire);
    }
    const std::atomic<std::uint64_t>* GetCodeEpochPtr() const noexcept {
        return &m_codeEpoch;
    }
    void NotifyFrameBoundary() noexcept;
    void SetSuppressPromotion(bool suppress) noexcept;
    void NotifyAdaptiveFault(asIScriptFunction* func) noexcept;
    void NotifyAdaptiveGuardMiss(asIScriptFunction* func) noexcept;
    void NotifyAdaptiveGuardMiss(asIScriptFunction* func, std::uint32_t generation) noexcept;
    void ReclaimRetiredCode() noexcept;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    FunctionJitStateSnapshot QueryFunctionJitState(asIScriptFunction* func) const noexcept;
    std::vector<BoundPicCacheSnapshot> QueryBoundPicSlotsForTest(asIScriptFunction* caller) const;
    std::uint32_t QueryObservedReceiverFreqForTest(asIScriptFunction* caller, void* receiverType) const noexcept;
    void MarkHardCompileFailedForTest(asIScriptFunction* func) noexcept;
#endif
    FastThinVoidFn LookupThinVoid(asIScriptFunction* func) const noexcept;
    FastThinCallFn LookupThinCall(asIScriptFunction* func) const noexcept;
    FastThinGuardedFn LookupThinGuarded(asIScriptFunction* func) const noexcept;
    FastThinArrayFn LookupThinArray(asIScriptFunction* func) const noexcept;
    void RecordThinEntry() noexcept {
        // Single-threaded engine execution invariant avoids locked RMW on hot thin calls.
        m_thinEntries.store(m_thinEntries.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }
    void RecordThinMiss() noexcept {
        m_thinMisses.store(m_thinMisses.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

    static void LazyCompileTrampoline(asSVMRegisters* regs, asPWORD jitArg);

private:
    struct CompiledEntry {
        asIScriptFunction* func = nullptr;
        asJITFunction code = nullptr;
        std::size_t codeSize = 0;
        bool isTier2 = false;
        FastThinVoidFn thinVoidFn = nullptr;
        std::size_t thinCodeSize = 0;
        FastThinCallFn thinCallFn = nullptr;
        std::size_t thinCallCodeSize = 0;
        FastThinGuardedFn thinGuardedFn = nullptr;
        std::size_t thinGuardedCodeSize = 0;
        FastThinArrayFn thinArrayFn = nullptr;
        std::size_t thinArrayCodeSize = 0;
        std::vector<JitInlineCacheSlot*> ownedPicSlots;
    };

    struct LazySlot {
        AsmJitCompiler* owner = nullptr;
        asIScriptFunction* func = nullptr;
        std::atomic<std::size_t> countdown{0};
        std::atomic<bool> resolved{false};
        std::vector<std::size_t> entryWordOffsets;
    };

    struct AdaptiveFuncState {
        std::uint64_t callCount = 0;
        std::uint64_t stableExecutions = 0;
        std::uint32_t guardMissCount = 0;
        std::uint64_t guardWindowStartFrame = 0;
        std::uint32_t codeGeneration = 0;
        std::uint32_t instabilityCount = 0;
        std::uint64_t cooldownUntilFrame = 0;
        bool promoted = false;
    };

    struct RetiredEntry {
        asJITFunction code = nullptr;
        std::uint64_t retiredAtFrame = 0;
        std::size_t codeSize = 0;
    };

    asJITFunction CompileTier1Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize, Tier1OsrSlot* osrSlot);
    asJITFunction CompileTier2Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                     const JitConfig* overrideCfg = nullptr, std::uint32_t codeGeneration = 0,
                                     std::vector<JitInlineCacheSlot*>* outPicSlots = nullptr);
    FastThinVoidFn CompileThinVoidLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                         const JitConfig* overrideCfg = nullptr);
    FastThinCallFn CompileThinCallLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                         const JitConfig* overrideCfg = nullptr);
    FastThinGuardedFn CompileThinGuardedLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                               const JitConfig* overrideCfg = nullptr);
    FastThinArrayFn CompileThinArrayLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                           const JitConfig* overrideCfg = nullptr);
    void ReleaseEntryLocked(asJITFunction jitFunc) noexcept;
    void RetireEntryLocked(asIScriptFunction* func, asJITFunction jitFunc) noexcept;
    void ReclaimRetiredLocked(std::uint64_t safeBeforeFrame) noexcept;
    void DemoteAdaptiveLocked(asIScriptFunction* func) noexcept;
    static void NotifyAdaptiveGuardMissThunk(void* userData, asIScriptFunction* func,
                                             std::uint32_t generation) noexcept;
    static void RegisterInlineDepThunk(void* userData, asIScriptFunction* callee, asIScriptFunction* caller);
    static void RegisterInlineModuleDepThunk(void* userData, asIScriptModule* depModule, asIScriptFunction* caller);
    static JitInlineCacheSlot* AllocPicSlotThunk(void* userData, asIScriptFunction* caller);
    static bool LookupThinCallThunk(void* userData, asIScriptFunction* callee, ThinCallTarget& out);
    static std::uint32_t GetObservedReceiverFreqThunk(void* userData, asIScriptFunction* caller,
                                                      void* receiverType) noexcept;
    enum class InlineInvalidationKind : std::uint8_t {
        PermanentUnload = 0,
        TransientAdaptive = 1,
    };
    void ClearPicRefsLocked(asIScriptFunction* targetFunc, asJITFunction targetJit) noexcept;
    void InvalidateInlineDependentsLocked(asIScriptFunction* calleeFunc, InlineInvalidationKind kind);
    void InvalidateInlineModuleDependentsLocked(asIScriptModule* depModule);

    JitConfig m_config;
    asIScriptEngine& m_engine;
    CpuCapabilities m_caps;
    asmjit::JitRuntime m_tier1Runtime;
    asmjit::JitRuntime m_hotRuntime;
    JitCompilerStats m_stats;
    alignas(64) std::atomic<std::uint64_t> m_codeEpoch{1};
    alignas(64) std::atomic<std::uint64_t> m_thinEntries{0};
    std::atomic<std::uint64_t> m_thinMisses{0};

    mutable std::mutex m_mutex;
    std::unordered_map<asJITFunction, CompiledEntry> m_entries;
    std::unordered_map<asIScriptFunction*, asJITFunction> m_tier1ByFunc;
    std::unordered_map<asIScriptFunction*, FastThinVoidFn> m_thinVoidByFunc;
    std::unordered_map<asIScriptFunction*, FastThinCallFn> m_thinCallByFunc;
    std::unordered_map<asIScriptFunction*, FastThinGuardedFn> m_thinGuardedByFunc;
    std::unordered_map<asIScriptFunction*, FastThinArrayFn> m_thinArrayByFunc;
    std::unordered_set<asIScriptFunction*> m_ssaTier2Funcs;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    struct ObsProvenance {
        JitBackendKind requestedBackend = JitBackendKind::None;
        JitBackendKind selectedBackend = JitBackendKind::None;
        JitIsaKind allowedIsa = JitIsaKind::None;
        JitIsaKind emittedTier2Isa = JitIsaKind::None;
        JitIsaKind emittedThinArrayIsa = JitIsaKind::None;
        bool ssaProfitableDecision = false;
        std::uint32_t ssaReductionLoopCount = 0;
        std::uint32_t ssaAvx2LoopCount = 0;
        std::uint32_t ssaSse2LoopCount = 0;
        std::uint32_t ssaUnrolledScalarLoopCount = 0;
        std::uint32_t ssaBoundsChecksEliminated = 0;
    };
    std::unordered_map<asIScriptFunction*, ObsProvenance> m_obsProvenance;
#endif
    std::unordered_map<asIScriptFunction*, std::vector<RetiredEntry>> m_retiredByFunc;
    std::unordered_map<asIScriptFunction*, LazySlot*> m_lazySlots;
    std::unordered_map<asIScriptFunction*, Tier1OsrSlot*> m_osrSlots;
    std::unordered_map<asIScriptFunction*, std::vector<asIScriptFunction*>> m_inlineDependents;
    std::unordered_map<asIScriptFunction*, std::vector<asIScriptFunction*>> m_calleesByCaller;
    std::unordered_map<asIScriptModule*, std::vector<asIScriptFunction*>> m_inlineModuleDeps;
    std::unordered_map<asIScriptFunction*, std::vector<asIScriptModule*>> m_modulesByCaller;
    std::unordered_map<asIScriptFunction*, std::vector<JitInlineCacheSlot*>> m_picSlotsByFunc;
    std::unordered_map<asIScriptFunction*, AdaptiveFuncState> m_adaptiveState;
    std::uint64_t m_frameIndex = 0;
    std::uint32_t m_promotionsThisFrame = 0;
    std::uint32_t m_maxPromotionsPerFrame = 2;
    bool m_suppressPromotion = false;
};

} // namespace hl::scripting::jit

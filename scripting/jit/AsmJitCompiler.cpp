#include "scripting/jit/AsmJitCompiler.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <unordered_set>

#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"
#include "scripting/jit/EmitTier2.h"
#include "scripting/jit/Emitter.h"
#include "scripting/jit/ir/SsaIr.h"

namespace hl::scripting::jit {

#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
namespace diag_dump_detail {
void DumpCodeHolder(const char* tier, asIScriptFunction* func, const asmjit::CodeHolder& code,
                    const asmjit::StringLogger& logger) {
    const char* path = std::getenv("HL_JIT_DIAG_DUMP_PATH");
    if (path == nullptr || path[0] == '\0' || func == nullptr) {
        return;
    }
    std::ofstream ofs(path, std::ios::app);
    if (!ofs.is_open()) {
        return;
    }
    const char* decl = func->GetDeclaration(true, true, true);
    ofs << "=== JIT_DUMP tier=" << tier << " code_bytes=" << code.code_size()
        << " func=" << (decl != nullptr ? decl : "<unknown>") << " ===\n";
    ofs << logger.data() << "\n";
}
} // namespace diag_dump_detail
#endif

extern "C" asDWORD JitTriggerTier2Osr(asSVMRegisters* regs, asPWORD slotPtr, asPWORD targetJitArg) {
    auto* slot = reinterpret_cast<Tier1OsrSlot*>(slotPtr);
    if (slot == nullptr || slot->owner == nullptr) {
        return 0u;
    }
    return slot->owner->HandleTier2Osr(regs, slot, targetJitArg);
}

namespace runtime_detail {
const asmjit::JitAllocator::CreateParams* GetRuntimeParams() noexcept {
    static const asmjit::JitAllocator::CreateParams kParams = []() {
        asmjit::JitAllocator::CreateParams params;
        params.options = asmjit::JitAllocatorOptions::kUseMultiplePools;
#if defined(__x86_64__) || defined(_M_X64)
        params.near_address = reinterpret_cast<std::uintptr_t>(&JitTriggerTier2Osr);
#endif
        return params;
    }();
    return &kParams;
}

enum class EnvSsaMode : std::uint8_t { Off = 0, Always = 1, Auto = 2 };

EnvSsaMode GetEnvSsaTier2Mode() noexcept {
    static const EnvSsaMode kMode = []() {
        const char* val = std::getenv("HL_JIT_USE_SSA_TIER2");
        if (val == nullptr || val[0] == '\0' || val[0] == '0') {
            return EnvSsaMode::Off;
        }
        if (val[0] == '1') {
            return EnvSsaMode::Always;
        }
        if (val[0] == 'a' || val[0] == 'A') {
            return EnvSsaMode::Auto;
        }
        return EnvSsaMode::Off;
    }();
    return kMode;
}
} // namespace runtime_detail

AsmJitCompiler::AsmJitCompiler(const JitConfig& config, asIScriptEngine& engine)
    : m_config(config), m_engine(engine), m_caps(DetectCpuCapabilities()),
      m_tier1Runtime(runtime_detail::GetRuntimeParams()), m_hotRuntime(runtime_detail::GetRuntimeParams()) {}

AsmJitCompiler::~AsmJitCompiler() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& kv : m_entries) {
        if (kv.second.code != nullptr) {
            (kv.second.isTier2 ? m_hotRuntime : m_tier1Runtime).release(kv.second.code);
            ++m_stats.releasedFunctions;
        }
        if (kv.second.thinVoidFn != nullptr) {
            m_hotRuntime.release(kv.second.thinVoidFn);
        }
        if (kv.second.thinCallFn != nullptr) {
            m_hotRuntime.release(kv.second.thinCallFn);
        }
        if (kv.second.thinGuardedFn != nullptr) {
            m_hotRuntime.release(kv.second.thinGuardedFn);
        }
        if (kv.second.thinArrayFn != nullptr) {
            m_hotRuntime.release(kv.second.thinArrayFn);
        }
    }
    m_entries.clear();
    m_thinVoidByFunc.clear();
    m_thinCallByFunc.clear();
    m_thinGuardedByFunc.clear();
    m_thinArrayByFunc.clear();
    m_ssaTier2Funcs.clear();
    m_retiredByFunc.clear();
    for (auto& kv : m_lazySlots) {
        delete kv.second;
    }
    m_lazySlots.clear();
    for (auto& kv : m_osrSlots) {
        delete kv.second;
    }
    m_osrSlots.clear();
    for (auto& kv : m_picSlotsByFunc) {
        for (JitInlineCacheSlot* slot : kv.second) {
            delete slot;
        }
    }
    m_picSlotsByFunc.clear();
    m_inlineDependents.clear();
    m_calleesByCaller.clear();
    m_inlineModuleDeps.clear();
    m_modulesByCaller.clear();
    m_tier1ByFunc.clear();
    m_stats.activeCodeBytes = 0;
}

bool AsmJitCompiler::IsSupported() const noexcept {
    return m_caps.hasSse2;
}

JitCompilerStats AsmJitCompiler::GetStats() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    JitCompilerStats out = m_stats;
    out.thinEntries = m_thinEntries.load(std::memory_order_relaxed);
    out.thinMisses = m_thinMisses.load(std::memory_order_relaxed);
    return out;
}

void AsmJitCompiler::NotifyFrameBoundary() noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_frameIndex;
    m_promotionsThisFrame = 0;
    if (asGetActiveContext() == nullptr) {
        ReclaimRetiredLocked(m_frameIndex);
    }
}

void AsmJitCompiler::ReclaimRetiredCode() noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (asGetActiveContext() == nullptr) {
        ReclaimRetiredLocked(m_frameIndex + 1);
    }
}

void AsmJitCompiler::RetireEntryLocked(asIScriptFunction* func, asJITFunction jitFunc) noexcept {
    if (func == nullptr || jitFunc == nullptr || jitFunc == &LazyCompileTrampoline) {
        return;
    }
    std::size_t bytes = 0;
    auto it = m_entries.find(jitFunc);
    if (it != m_entries.end()) {
        bytes = it->second.codeSize + it->second.thinCodeSize + it->second.thinCallCodeSize +
                it->second.thinGuardedCodeSize + it->second.thinArrayCodeSize;
    }
    auto& list = m_retiredByFunc[func];
    for (const RetiredEntry& existing : list) {
        if (existing.code == jitFunc) {
            return;
        }
    }
    list.push_back(RetiredEntry{jitFunc, m_frameIndex, bytes});
    ++m_stats.retiredFunctions;
    m_stats.retiredCodeBytes += bytes;
}

void AsmJitCompiler::ReclaimRetiredLocked(std::uint64_t safeBeforeFrame) noexcept {
    for (auto it = m_retiredByFunc.begin(); it != m_retiredByFunc.end();) {
        auto& list = it->second;
        for (std::size_t i = 0; i < list.size();) {
            if (list[i].retiredAtFrame < safeBeforeFrame) {
                const RetiredEntry ent = list[i];
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                if (m_stats.retiredFunctions > 0) {
                    --m_stats.retiredFunctions;
                }
                if (m_stats.retiredCodeBytes >= ent.codeSize) {
                    m_stats.retiredCodeBytes -= ent.codeSize;
                } else {
                    m_stats.retiredCodeBytes = 0;
                }
                ClearPicRefsLocked(nullptr, ent.code);
                ReleaseEntryLocked(ent.code);
            } else {
                ++i;
            }
        }
        if (list.empty()) {
            it = m_retiredByFunc.erase(it);
        } else {
            ++it;
        }
    }
}

void AsmJitCompiler::SetSuppressPromotion(bool suppress) noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_suppressPromotion = suppress;
}

void AsmJitCompiler::DemoteAdaptiveLocked(asIScriptFunction* func) noexcept {
    auto& st = m_adaptiveState[func];
    ++st.instabilityCount;
    st.guardMissCount = 0;
    st.guardWindowStartFrame = m_frameIndex;
    const std::uint32_t shift = std::min<std::uint32_t>(st.instabilityCount > 0u ? st.instabilityCount - 1u : 0u, 4u);
    const std::uint64_t baseCd = m_config.adaptiveCooldownFrames > 0u ? m_config.adaptiveCooldownFrames : 60u;
    st.cooldownUntilFrame = m_frameIndex + (baseCd << shift);
    auto osrIt = m_osrSlots.find(func);
    asJITFunction activeTier2 =
        (osrIt != m_osrSlots.end() && osrIt->second != nullptr) ? osrIt->second->tier2Fn : nullptr;
    if (!st.promoted && activeTier2 == nullptr) {
        return;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    asJITFunction fallbackTier1 = nullptr;
    auto t1It = m_tier1ByFunc.find(func);
    if (t1It != m_tier1ByFunc.end()) {
        fallbackTier1 = t1It->second;
    }
    if (activeTier2 != nullptr && activeTier2 != fallbackTier1) {
        RetireEntryLocked(func, activeTier2);
    }
    ClearPicRefsLocked(func, activeTier2);
    InvalidateInlineDependentsLocked(func, InlineInvalidationKind::TransientAdaptive);
    m_thinVoidByFunc.erase(func);
    m_thinCallByFunc.erase(func);
    m_thinGuardedByFunc.erase(func);
    m_thinArrayByFunc.erase(func);
    m_ssaTier2Funcs.erase(func);
    if (impl->scriptData != nullptr) {
        impl->scriptData->jitFunction = fallbackTier1;
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
        impl->scriptData->jitThinFunction = nullptr;
        impl->scriptData->jitMetaFlags = 0u;
#endif
    }
    if (osrIt != m_osrSlots.end() && osrIt->second != nullptr) {
        osrIt->second->tier2Fn = nullptr;
        if (!osrIt->second->hardCompileFailed) {
            std::atomic_ref<std::int32_t> hotRef(osrIt->second->hotCounter);
            hotRef.store(osrIt->second->resetThreshold, std::memory_order_relaxed);
            std::atomic_ref<std::int32_t> failedRef(osrIt->second->failed);
            failedRef.store(0, std::memory_order_release);
        }
    }
    ++st.codeGeneration;
    st.promoted = false;
    ++m_stats.autoDemotions;
    m_codeEpoch.fetch_add(1, std::memory_order_release);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    RecordExecEvent(JitExecEventKind::Demotion, func, st.codeGeneration, 0u, 0u, JitFallbackReason::AdaptiveDemotion);
#endif
}

void AsmJitCompiler::NotifyAdaptiveFault(asIScriptFunction* func) noexcept {
    if (func == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_config.adaptiveAuto) {
        return;
    }
    DemoteAdaptiveLocked(func);
}

void AsmJitCompiler::NotifyAdaptiveGuardMiss(asIScriptFunction* func) noexcept {
    NotifyAdaptiveGuardMiss(func, 0u);
}

void AsmJitCompiler::NotifyAdaptiveGuardMiss(asIScriptFunction* func, std::uint32_t generation) noexcept {
    if (func == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_config.adaptiveAuto) {
        return;
    }
    auto it = m_adaptiveState.find(func);
    if (it == m_adaptiveState.end() || !it->second.promoted) {
        return;
    }
    if (generation != 0u && it->second.codeGeneration != generation) {
        return;
    }
    ++m_stats.guardExits;
    const std::uint32_t window = m_config.adaptiveGuardWindowFrames > 0u ? m_config.adaptiveGuardWindowFrames : 16u;
    const std::uint32_t threshold =
        m_config.adaptiveGuardMissThreshold > 0u ? m_config.adaptiveGuardMissThreshold : 16u;
    if (it->second.guardMissCount == 0u || (m_frameIndex - it->second.guardWindowStartFrame) >= window) {
        it->second.guardMissCount = 0u;
        it->second.guardWindowStartFrame = m_frameIndex;
    }
    ++it->second.guardMissCount;
    if (it->second.guardMissCount >= threshold) {
        DemoteAdaptiveLocked(func);
    }
}

void AsmJitCompiler::NotifyAdaptiveGuardMissThunk(void* userData, asIScriptFunction* func,
                                                  std::uint32_t generation) noexcept {
    if (userData != nullptr) {
        static_cast<AsmJitCompiler*>(userData)->NotifyAdaptiveGuardMiss(func, generation);
    }
}

FastThinVoidFn AsmJitCompiler::LookupThinVoid(asIScriptFunction* func) const noexcept {
    if (func == nullptr) {
        return nullptr;
    }
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
    auto* impl = static_cast<asCScriptFunction*>(func);
    return (impl->scriptData != nullptr) ? reinterpret_cast<FastThinVoidFn>(impl->scriptData->jitThinFunction)
                                         : nullptr;
#else
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_thinVoidByFunc.find(func);
    return (it != m_thinVoidByFunc.end()) ? it->second : nullptr;
#endif
}

FastThinCallFn AsmJitCompiler::LookupThinCall(asIScriptFunction* func) const noexcept {
    if (func == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_thinCallByFunc.find(func);
    return (it != m_thinCallByFunc.end()) ? it->second : nullptr;
}

FastThinGuardedFn AsmJitCompiler::LookupThinGuarded(asIScriptFunction* func) const noexcept {
    if (func == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_thinGuardedByFunc.find(func);
    return (it != m_thinGuardedByFunc.end()) ? it->second : nullptr;
}

FastThinArrayFn AsmJitCompiler::LookupThinArray(asIScriptFunction* func) const noexcept {
    if (func == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_thinArrayByFunc.find(func);
    return (it != m_thinArrayByFunc.end()) ? it->second : nullptr;
}

const CpuCapabilities& AsmJitCompiler::GetCpuCapabilities() const noexcept {
    return m_caps;
}

std::string AsmJitCompiler::GetCpuSummary() const {
    return m_caps.Summary();
}

const JitConfig& AsmJitCompiler::GetConfig() const noexcept {
    return m_config;
}

asJITFunction AsmJitCompiler::CompileTier1Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                 Tier1OsrSlot* osrSlot) {
    const auto tStart = std::chrono::steady_clock::now();
    outCodeSize = 0;
    if (!m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }

    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, m_config, analysis) || analysis.jitEntries.empty()) {
        return nullptr;
    }

    asmjit::CodeHolder code;
    if (code.init(m_tier1Runtime.environment(), m_tier1Runtime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }

    asmjit::x86::Compiler cc(&code);
    JitEmitter emitter(cc, scriptFunc, bc, analysis, m_config, m_caps, m_stats, osrSlot);
    if (!emitter.Emit()) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }

    asJITFunction nativeFn = nullptr;
    const asmjit::Error err = m_tier1Runtime.add(&nativeFn, &code);
    if (err != asmjit::Error::kOk || nativeFn == nullptr) {
        return nullptr;
    }

    for (const auto& entry : analysis.jitEntries) {
        WriteBcPtrArg(bc + entry.wordOffset, entry.jitArg, 1);
    }

    m_ssaTier2Funcs.erase(scriptFunc);
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return nativeFn;
}

void AsmJitCompiler::RegisterInlineDepThunk(void* userData, asIScriptFunction* callee, asIScriptFunction* caller) {
    auto* self = static_cast<AsmJitCompiler*>(userData);
    if (self == nullptr || callee == nullptr || caller == nullptr) {
        return;
    }
    auto& deps = self->m_inlineDependents[callee];
    for (asIScriptFunction* existing : deps) {
        if (existing == caller) {
            return;
        }
    }
    deps.push_back(caller);
    auto& rev = self->m_calleesByCaller[caller];
    for (asIScriptFunction* existing : rev) {
        if (existing == callee) {
            return;
        }
    }
    rev.push_back(callee);
}

void AsmJitCompiler::RegisterInlineModuleDepThunk(void* userData, asIScriptModule* depModule,
                                                  asIScriptFunction* caller) {
    auto* self = static_cast<AsmJitCompiler*>(userData);
    if (self == nullptr || depModule == nullptr || caller == nullptr) {
        return;
    }
    auto& deps = self->m_inlineModuleDeps[depModule];
    for (asIScriptFunction* existing : deps) {
        if (existing == caller) {
            return;
        }
    }
    deps.push_back(caller);
    auto& rev = self->m_modulesByCaller[caller];
    for (asIScriptModule* existing : rev) {
        if (existing == depModule) {
            return;
        }
    }
    rev.push_back(depModule);
}

JitInlineCacheSlot* AsmJitCompiler::AllocPicSlotThunk(void* userData, asIScriptFunction* caller) {
    auto* self = static_cast<AsmJitCompiler*>(userData);
    if (self == nullptr || caller == nullptr) {
        return nullptr;
    }
    auto* slot = new JitInlineCacheSlot();
    self->m_picSlotsByFunc[caller].push_back(slot);
    return slot;
}

std::uint32_t AsmJitCompiler::GetObservedReceiverFreqThunk(void* userData, asIScriptFunction* caller,
                                                           void* receiverType) noexcept {
    if (userData == nullptr || caller == nullptr || receiverType == nullptr) {
        return 0u;
    }
    auto* self = static_cast<AsmJitCompiler*>(userData);
    auto it = self->m_picSlotsByFunc.find(caller);
    if (it == self->m_picSlotsByFunc.end()) {
        return 0u;
    }
    std::uint32_t total = 0u;
    for (const JitInlineCacheSlot* slot : it->second) {
        if (slot == nullptr) {
            continue;
        }
        for (std::size_t w = 0; w < JitInlineCacheSlot::kPicWays; ++w) {
            if (slot->cachedType[w] == receiverType) {
                total += slot->hitCount[w];
            }
        }
    }
    return total;
}

bool AsmJitCompiler::LookupThinCallThunk(void* userData, asIScriptFunction* callee, ThinCallTarget& out) {
    out = ThinCallTarget{};
    if (userData == nullptr || callee == nullptr) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(callee);
    if (impl->funcType != asFUNC_SCRIPT || impl->scriptData == nullptr || impl->DoesReturnOnStack() ||
        impl->parameterTypes.GetLength() > 2) {
        return false;
    }
    auto* self = static_cast<AsmJitCompiler*>(userData);
    FastThinVoidFn tv = nullptr;
    FastThinCallFn tc = nullptr;
    if (auto it = self->m_thinVoidByFunc.find(callee); it != self->m_thinVoidByFunc.end()) {
        tv = it->second;
    }
    if (tv == nullptr) {
        if (auto it = self->m_thinCallByFunc.find(callee); it != self->m_thinCallByFunc.end()) {
            tc = it->second;
        }
    }
    if (tv == nullptr && tc == nullptr) {
        return false;
    }
    const asCDataType& rt = impl->returnType;
    const bool retIsVoid = (rt.GetTokenType() == ttVoid);
    out.thinVoidFn = reinterpret_cast<void*>(tv);
    out.thinCallFn = reinterpret_cast<void*>(tc);
    out.argCount = static_cast<std::uint8_t>(impl->parameterTypes.GetLength());
    out.hasObj = (impl->objectType != nullptr);
    out.returnsValue = !retIsVoid;
    out.returnsFloat = rt.IsFloatType();
    for (asUINT i = 0; i < impl->parameterTypes.GetLength(); ++i) {
        out.argIsFloat[i] = impl->parameterTypes[i].IsFloatType();
        out.argIsBool[i] = impl->parameterTypes[i].IsBooleanType();
    }
    return true;
}

void AsmJitCompiler::ClearPicRefsLocked(asIScriptFunction* targetFunc, asJITFunction targetJit) noexcept {
    for (auto& kv : m_picSlotsByFunc) {
        for (JitInlineCacheSlot* slot : kv.second) {
            if (slot == nullptr) {
                continue;
            }
            for (std::size_t i = 0; i < JitInlineCacheSlot::kPicWays; ++i) {
                if ((targetFunc != nullptr && slot->cachedFunc[i] == targetFunc) ||
                    (targetJit != nullptr && slot->cachedJit[i] == targetJit)) {
                    slot->cachedType[i] = nullptr;
                    slot->cachedFunc[i] = nullptr;
                    slot->cachedJit[i] = nullptr;
                    slot->cachedVarSpace[i] = 0;
                    slot->cachedStackNeed[i] = 0;
                    slot->cachedBc[i] = nullptr;
                    if (i == 0) {
                        slot->cachedBoundId = -1;
                    }
                }
            }
        }
    }
}

void AsmJitCompiler::InvalidateInlineDependentsLocked(asIScriptFunction* calleeFunc, InlineInvalidationKind kind) {
    if (calleeFunc == nullptr) {
        return;
    }
    std::vector<asIScriptFunction*> queue;
    std::unordered_set<asIScriptFunction*> visited;
    queue.push_back(calleeFunc);
    visited.insert(calleeFunc);
    bool invalidatedAny = false;
    while (!queue.empty()) {
        asIScriptFunction* cur = queue.back();
        queue.pop_back();
        auto depIt = m_inlineDependents.find(cur);
        if (depIt == m_inlineDependents.end()) {
            continue;
        }
        std::vector<asIScriptFunction*> callers = std::move(depIt->second);
        m_inlineDependents.erase(depIt);
        for (asIScriptFunction* caller : callers) {
            if (caller != nullptr) {
                if (auto revIt = m_calleesByCaller.find(caller); revIt != m_calleesByCaller.end()) {
                    auto& rev = revIt->second;
                    for (std::size_t ri = 0; ri < rev.size();) {
                        if (rev[ri] == cur) {
                            rev.erase(rev.begin() + static_cast<std::ptrdiff_t>(ri));
                        } else {
                            ++ri;
                        }
                    }
                    if (rev.empty()) {
                        m_calleesByCaller.erase(revIt);
                    }
                }
            }
            if (caller == nullptr || !visited.insert(caller).second) {
                continue;
            }
            queue.push_back(caller);
            m_thinVoidByFunc.erase(caller);
            m_thinCallByFunc.erase(caller);
            m_thinGuardedByFunc.erase(caller);
            m_thinArrayByFunc.erase(caller);
            m_ssaTier2Funcs.erase(caller);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            m_obsProvenance.erase(caller);
#endif
            auto* impl = static_cast<asCScriptFunction*>(caller);
            if (impl->scriptData == nullptr) {
                continue;
            }
            asJITFunction curJit = impl->scriptData->jitFunction;
            auto eIt = m_entries.find(curJit);
            if (eIt == m_entries.end() || !eIt->second.isTier2 || eIt->second.func != caller) {
                continue;
            }
            ClearPicRefsLocked(caller, curJit);
            RetireEntryLocked(caller, curJit);
            asJITFunction fallback = nullptr;
            if (auto t1It = m_tier1ByFunc.find(caller); t1It != m_tier1ByFunc.end()) {
                fallback = t1It->second;
            }
            impl->scriptData->jitFunction = fallback;
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
            impl->scriptData->jitThinFunction = nullptr;
            impl->scriptData->jitMetaFlags = 0u;
#endif
            invalidatedAny = true;
            if (auto osrIt = m_osrSlots.find(caller); osrIt != m_osrSlots.end() && osrIt->second != nullptr) {
                osrIt->second->tier2Fn = nullptr;
                if (kind == InlineInvalidationKind::TransientAdaptive && !osrIt->second->hardCompileFailed) {
                    std::atomic_ref<std::int32_t> hotRef(osrIt->second->hotCounter);
                    hotRef.store(osrIt->second->resetThreshold, std::memory_order_relaxed);
                    std::atomic_ref<std::int32_t> failRef(osrIt->second->failed);
                    failRef.store(0, std::memory_order_release);
                } else {
                    std::atomic_ref<std::int32_t> hotRef(osrIt->second->hotCounter);
                    hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
                    std::atomic_ref<std::int32_t> failRef(osrIt->second->failed);
                    failRef.store(1, std::memory_order_release);
                }
            }
            std::uint32_t newGen = 0u;
            if (auto aIt = m_adaptiveState.find(caller); aIt != m_adaptiveState.end()) {
                aIt->second.promoted = false;
                aIt->second.guardMissCount = 0u;
                aIt->second.guardWindowStartFrame = m_frameIndex;
                ++aIt->second.codeGeneration;
                if (kind == InlineInvalidationKind::TransientAdaptive) {
                    const std::uint64_t cdUntil = m_frameIndex + m_config.adaptiveCooldownFrames;
                    if (cdUntil > aIt->second.cooldownUntilFrame) {
                        aIt->second.cooldownUntilFrame = cdUntil;
                    }
                }
                newGen = aIt->second.codeGeneration;
            }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            RecordExecEvent(JitExecEventKind::InlineInvalidation, caller, newGen, static_cast<std::uint32_t>(kind));
#else
            (void)newGen;
#endif
        }
    }
    if (invalidatedAny) {
        m_codeEpoch.fetch_add(1, std::memory_order_release);
    }
}

void AsmJitCompiler::InvalidateInlineModuleDependentsLocked(asIScriptModule* depModule) {
    if (depModule == nullptr) {
        return;
    }
    auto depIt = m_inlineModuleDeps.find(depModule);
    if (depIt == m_inlineModuleDeps.end()) {
        return;
    }
    std::vector<asIScriptFunction*> callers = std::move(depIt->second);
    m_inlineModuleDeps.erase(depIt);
    bool invalidatedAny = false;
    for (asIScriptFunction* caller : callers) {
        if (caller == nullptr) {
            continue;
        }
        if (auto revIt = m_modulesByCaller.find(caller); revIt != m_modulesByCaller.end()) {
            auto& rev = revIt->second;
            for (std::size_t ri = 0; ri < rev.size();) {
                if (rev[ri] == depModule) {
                    rev.erase(rev.begin() + static_cast<std::ptrdiff_t>(ri));
                } else {
                    ++ri;
                }
            }
            if (rev.empty()) {
                m_modulesByCaller.erase(revIt);
            }
        }
        m_thinVoidByFunc.erase(caller);
        m_thinCallByFunc.erase(caller);
        m_thinGuardedByFunc.erase(caller);
        m_thinArrayByFunc.erase(caller);
        m_ssaTier2Funcs.erase(caller);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        m_obsProvenance.erase(caller);
#endif
        auto* impl = static_cast<asCScriptFunction*>(caller);
        if (impl->scriptData != nullptr) {
            asJITFunction curJit = impl->scriptData->jitFunction;
            auto eIt = m_entries.find(curJit);
            if (eIt != m_entries.end() && eIt->second.isTier2 && eIt->second.func == caller) {
                ClearPicRefsLocked(caller, curJit);
                RetireEntryLocked(caller, curJit);
                asJITFunction fallback = nullptr;
                if (auto t1It = m_tier1ByFunc.find(caller); t1It != m_tier1ByFunc.end()) {
                    fallback = t1It->second;
                }
                impl->scriptData->jitFunction = fallback;
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
                impl->scriptData->jitThinFunction = nullptr;
                impl->scriptData->jitMetaFlags = 0u;
#endif
                invalidatedAny = true;
                if (auto osrIt = m_osrSlots.find(caller); osrIt != m_osrSlots.end() && osrIt->second != nullptr) {
                    osrIt->second->tier2Fn = nullptr;
                    std::atomic_ref<std::int32_t> hotRef(osrIt->second->hotCounter);
                    hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
                    std::atomic_ref<std::int32_t> failRef(osrIt->second->failed);
                    failRef.store(1, std::memory_order_release);
                }
                if (auto aIt = m_adaptiveState.find(caller); aIt != m_adaptiveState.end()) {
                    aIt->second.promoted = false;
                    aIt->second.guardMissCount = 0u;
                    ++aIt->second.codeGeneration;
                }
            }
        }
        InvalidateInlineDependentsLocked(caller, InlineInvalidationKind::PermanentUnload);
    }
    if (invalidatedAny) {
        m_codeEpoch.fetch_add(1, std::memory_order_release);
    }
}

FastThinVoidFn AsmJitCompiler::CompileThinVoidLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                     const JitConfig* overrideCfg) {
    const JitConfig& effectiveCfg = (overrideCfg != nullptr) ? *overrideCfg : m_config;
    outCodeSize = 0;
    if (!effectiveCfg.enableThinEntry || !m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }
    const auto tStart = std::chrono::steady_clock::now();
    asmjit::CodeHolder code;
    if (code.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    asmjit::StringLogger diagLogger;
    diagLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
    code.set_logger(&diagLogger);
#endif
    asmjit::x86::Compiler cc(&code);
    if (!EmitThinVoidFunction(cc, scriptFunc, bc, bcLen, effectiveCfg, m_stats)) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    diag_dump_detail::DumpCodeHolder("thin", scriptFunc, code, diagLogger);
#endif
    FastThinVoidFn thinFn = nullptr;
    const asmjit::Error err = m_hotRuntime.add(&thinFn, &code);
    if (err != asmjit::Error::kOk || thinFn == nullptr) {
        return nullptr;
    }
    m_ssaTier2Funcs.erase(scriptFunc);
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return thinFn;
}

FastThinCallFn AsmJitCompiler::CompileThinCallLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                     const JitConfig* overrideCfg) {
    const JitConfig& effectiveCfg = (overrideCfg != nullptr) ? *overrideCfg : m_config;
    outCodeSize = 0;
    if (!effectiveCfg.enableThinEntry || !m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }
    const auto tStart = std::chrono::steady_clock::now();
    asmjit::CodeHolder code;
    if (code.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    asmjit::StringLogger diagLogger;
    diagLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
    code.set_logger(&diagLogger);
#endif
    asmjit::x86::Compiler cc(&code);
    if (!EmitThinTypedFunction(cc, scriptFunc, bc, bcLen, effectiveCfg, m_stats)) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    diag_dump_detail::DumpCodeHolder("thin_typed", scriptFunc, code, diagLogger);
#endif
    FastThinCallFn thinFn = nullptr;
    const asmjit::Error err = m_hotRuntime.add(&thinFn, &code);
    if (err != asmjit::Error::kOk || thinFn == nullptr) {
        return nullptr;
    }
    m_ssaTier2Funcs.erase(scriptFunc);
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return thinFn;
}

FastThinGuardedFn AsmJitCompiler::CompileThinGuardedLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                           const JitConfig* overrideCfg) {
    const JitConfig& effectiveCfg = (overrideCfg != nullptr) ? *overrideCfg : m_config;
    outCodeSize = 0;
    if (!effectiveCfg.enableThinEntry || !effectiveCfg.entVars.IsValid() || !m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }
    const auto tStart = std::chrono::steady_clock::now();
    asmjit::CodeHolder code;
    if (code.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    asmjit::StringLogger diagLogger;
    diagLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
    code.set_logger(&diagLogger);
#endif
    asmjit::x86::Compiler cc(&code);
    if (!EmitThinGuardedFunction(cc, scriptFunc, bc, bcLen, effectiveCfg, m_stats)) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    diag_dump_detail::DumpCodeHolder("thin_guarded", scriptFunc, code, diagLogger);
#endif
    FastThinGuardedFn thinFn = nullptr;
    const asmjit::Error err = m_hotRuntime.add(&thinFn, &code);
    if (err != asmjit::Error::kOk || thinFn == nullptr) {
        return nullptr;
    }
    m_ssaTier2Funcs.erase(scriptFunc);
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return thinFn;
}

FastThinArrayFn AsmJitCompiler::CompileThinArrayLocked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                       const JitConfig* overrideCfg) {
    const JitConfig& effectiveCfg = (overrideCfg != nullptr) ? *overrideCfg : m_config;
    outCodeSize = 0;
    if (!effectiveCfg.enableThinEntry || !effectiveCfg.arrayAccessFastPath || !effectiveCfg.arrayAccess.IsValid() ||
        !m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }
    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, effectiveCfg, analysis) || analysis.jitEntries.empty()) {
        return nullptr;
    }
    const auto tStart = std::chrono::steady_clock::now();
    asmjit::CodeHolder code;
    if (code.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    asmjit::StringLogger diagLogger;
    diagLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
    code.set_logger(&diagLogger);
#endif
    asmjit::x86::Compiler cc(&code);
    ir::SsaOptStats taStats;
    if (!ir::EmitThinArraySsaFunction(cc, scriptFunc, bc, analysis, effectiveCfg, m_caps, &taStats)) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    diag_dump_detail::DumpCodeHolder(m_caps.hasAvx2 && effectiveCfg.allowAvx2 ? "thin_array_avx2" : "thin_array",
                                     scriptFunc, code, diagLogger);
#endif
    FastThinArrayFn thinFn = nullptr;
    const asmjit::Error err = m_hotRuntime.add(&thinFn, &code);
    if (err != asmjit::Error::kOk || thinFn == nullptr) {
        return nullptr;
    }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    {
        auto& prov = m_obsProvenance[scriptFunc];
        prov.allowedIsa = (m_caps.hasAvx2 && effectiveCfg.allowAvx2)
                              ? JitIsaKind::Avx2
                              : (m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);
        prov.emittedThinArrayIsa = (taStats.avx2ReductionLoops > 0)
                                       ? JitIsaKind::Avx2
                                       : (m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);
    }
#endif
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return thinFn;
}

asJITFunction AsmJitCompiler::CompileTier2Locked(asIScriptFunction* scriptFunc, std::size_t& outCodeSize,
                                                 const JitConfig* overrideCfg, std::uint32_t codeGeneration,
                                                 std::vector<JitInlineCacheSlot*>* outPicSlots) {
    const JitConfig& effectiveCfg = (overrideCfg != nullptr) ? *overrideCfg : m_config;
    const auto tStart = std::chrono::steady_clock::now();
    outCodeSize = 0;
    if (!m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }
    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }
    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }

    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, effectiveCfg, analysis) || analysis.jitEntries.empty()) {
        return nullptr;
    }

    asmjit::CodeHolder code;
    if (code.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }

    const std::size_t prevPicCount = m_picSlotsByFunc[scriptFunc].size();
    const std::size_t prevPicSites = m_stats.picSites;
    const std::size_t prevInlined = m_stats.inlinedCallees;
    const std::size_t prevDirectJit = m_stats.directJitCalls;
    const std::size_t prevDirectNative = m_stats.directNativeCalls;
    const std::size_t prevIntrinsics = m_stats.intrinsicHits;
    const std::size_t prevHoisted = m_stats.hoistedGuards;

    auto rollbackPartial = [&]() {
        auto& slots = m_picSlotsByFunc[scriptFunc];
        while (slots.size() > prevPicCount) {
            delete slots.back();
            slots.pop_back();
        }
        if (slots.empty()) {
            m_picSlotsByFunc.erase(scriptFunc);
        }
        if (auto revIt = m_calleesByCaller.find(scriptFunc); revIt != m_calleesByCaller.end()) {
            for (asIScriptFunction* callee : revIt->second) {
                auto it = m_inlineDependents.find(callee);
                if (it == m_inlineDependents.end()) {
                    continue;
                }
                auto& vec = it->second;
                for (std::size_t idx = 0; idx < vec.size();) {
                    if (vec[idx] == scriptFunc) {
                        vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(idx));
                    } else {
                        ++idx;
                    }
                }
                if (vec.empty()) {
                    m_inlineDependents.erase(it);
                }
            }
            m_calleesByCaller.erase(revIt);
        }
        if (auto revIt = m_modulesByCaller.find(scriptFunc); revIt != m_modulesByCaller.end()) {
            for (asIScriptModule* depMod : revIt->second) {
                auto it = m_inlineModuleDeps.find(depMod);
                if (it == m_inlineModuleDeps.end()) {
                    continue;
                }
                auto& vec = it->second;
                for (std::size_t idx = 0; idx < vec.size();) {
                    if (vec[idx] == scriptFunc) {
                        vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(idx));
                    } else {
                        ++idx;
                    }
                }
                if (vec.empty()) {
                    m_inlineModuleDeps.erase(it);
                }
            }
            m_modulesByCaller.erase(revIt);
        }
        m_stats.picSites = prevPicSites;
        m_stats.inlinedCallees = prevInlined;
        m_stats.directJitCalls = prevDirectJit;
        m_stats.directNativeCalls = prevDirectNative;
        m_stats.intrinsicHits = prevIntrinsics;
        m_stats.hoistedGuards = prevHoisted;
    };

    Tier2CompileHooks hooks;
    hooks.userData = this;
    hooks.codeGeneration = codeGeneration;
    hooks.registerInlineDep = &AsmJitCompiler::RegisterInlineDepThunk;
    hooks.registerInlineModuleDep = &AsmJitCompiler::RegisterInlineModuleDepThunk;
    hooks.allocPicSlot = &AsmJitCompiler::AllocPicSlotThunk;
    hooks.notifyAdaptiveGuardMiss = effectiveCfg.adaptiveAuto ? &AsmJitCompiler::NotifyAdaptiveGuardMissThunk : nullptr;
    hooks.lookupThinCall = effectiveCfg.enableThinEntry ? &AsmJitCompiler::LookupThinCallThunk : nullptr;
    hooks.getObservedReceiverFreq = &AsmJitCompiler::GetObservedReceiverFreqThunk;

    const runtime_detail::EnvSsaMode envSsa = runtime_detail::GetEnvSsaTier2Mode();
    const bool trySsa =
        effectiveCfg.useSsaTier2 || effectiveCfg.ssaAutoProfitable || envSsa != runtime_detail::EnvSsaMode::Off;
    const bool requireProfitable = !effectiveCfg.useSsaTier2 && envSsa != runtime_detail::EnvSsaMode::Always &&
                                   (effectiveCfg.ssaAutoProfitable || envSsa == runtime_detail::EnvSsaMode::Auto);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    const JitBackendKind obsReqBackend =
        !trySsa ? JitBackendKind::LegacyTier2
                : (requireProfitable ? JitBackendKind::SsaAutoTier2 : JitBackendKind::SsaAlwaysTier2);
    const JitIsaKind obsAllowedIsa = (m_caps.hasAvx2 && effectiveCfg.allowAvx2)
                                         ? JitIsaKind::Avx2
                                         : (m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);
    ObsProvenance obsSsaProv;
    obsSsaProv.requestedBackend = obsReqBackend;
    obsSsaProv.allowedIsa = obsAllowedIsa;
    bool obsRanSsa = false;
#endif
    if (trySsa) {
        asmjit::CodeHolder ssaCode;
        if (ssaCode.init(m_hotRuntime.environment(), m_hotRuntime.cpu_features()) == asmjit::Error::kOk) {
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
            asmjit::StringLogger ssaLogger;
            ssaLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
            ssaCode.set_logger(&ssaLogger);
#endif
            asmjit::x86::Compiler ssaCc(&ssaCode);
            ir::SsaOptStats ssaStats;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            obsRanSsa = true;
#endif
            const bool ssaOk = ir::EmitTier2SsaFunction(ssaCc, scriptFunc, bc, analysis, effectiveCfg, m_caps, m_stats,
                                                        &ssaStats, hooks.codeGeneration, requireProfitable) &&
                               ssaCc.finalize() == asmjit::Error::kOk;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            obsSsaProv.ssaProfitableDecision = ssaStats.profitableDecision;
            obsSsaProv.ssaReductionLoopCount = static_cast<std::uint32_t>(ssaStats.reductionLoopsTotal);
            obsSsaProv.ssaAvx2LoopCount = static_cast<std::uint32_t>(ssaStats.avx2ReductionLoops);
            obsSsaProv.ssaSse2LoopCount = static_cast<std::uint32_t>(ssaStats.sse2ReductionLoops);
            obsSsaProv.ssaUnrolledScalarLoopCount = static_cast<std::uint32_t>(ssaStats.scalarUnrolledLoops);
            obsSsaProv.ssaBoundsChecksEliminated = static_cast<std::uint32_t>(ssaStats.boundsChecksEliminated);
#endif
            if (ssaOk) {
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
                diag_dump_detail::DumpCodeHolder(ssaStats.avx2ReductionLoops > 0 ? "tier2_ssa_avx2" : "tier2_ssa",
                                                 scriptFunc, ssaCode, ssaLogger);
#endif
                asJITFunction ssaFn = nullptr;
                const asmjit::Error ssaErr = m_hotRuntime.add(&ssaFn, &ssaCode);
                if (ssaErr == asmjit::Error::kOk && ssaFn != nullptr) {
                    for (const auto& entry : analysis.jitEntries) {
                        WriteBcPtrArg(bc + entry.wordOffset, entry.jitArg, 1);
                    }
                    if (outPicSlots != nullptr) {
                        outPicSlots->clear();
                    }
                    m_ssaTier2Funcs.insert(scriptFunc);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    obsSsaProv.selectedBackend =
                        requireProfitable ? JitBackendKind::SsaAutoTier2 : JitBackendKind::SsaAlwaysTier2;
                    obsSsaProv.emittedTier2Isa = (ssaStats.avx2ReductionLoops > 0)
                                                     ? JitIsaKind::Avx2
                                                     : (m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);
                    auto prevIt = m_obsProvenance.find(scriptFunc);
                    if (prevIt != m_obsProvenance.end()) {
                        obsSsaProv.emittedThinArrayIsa = prevIt->second.emittedThinArrayIsa;
                    }
                    m_obsProvenance[scriptFunc] = obsSsaProv;
#endif
                    outCodeSize = ssaCode.code_size();
                    const auto tEnd = std::chrono::steady_clock::now();
                    m_stats.compileUs += static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
                    return ssaFn;
                }
            }
        }
    }

    asmjit::x86::Compiler cc(&code);
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    asmjit::StringLogger diagLogger;
    diagLogger.add_flags(asmjit::FormatFlags::kMachineCode | asmjit::FormatFlags::kExplainImms);
    code.set_logger(&diagLogger);
#endif
    if (!EmitTier2Function(cc, scriptFunc, bc, analysis, effectiveCfg, m_caps, m_stats, &hooks)) {
        rollbackPartial();
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        rollbackPartial();
        return nullptr;
    }
#if defined(HL_JIT_DIAG_DUMP) && HL_JIT_DIAG_DUMP
    diag_dump_detail::DumpCodeHolder("tier2", scriptFunc, code, diagLogger);
#endif

    asJITFunction nativeFn = nullptr;
    const asmjit::Error err = m_hotRuntime.add(&nativeFn, &code);
    if (err != asmjit::Error::kOk || nativeFn == nullptr) {
        rollbackPartial();
        return nullptr;
    }

    for (const auto& entry : analysis.jitEntries) {
        WriteBcPtrArg(bc + entry.wordOffset, entry.jitArg, 1);
    }

    if (outPicSlots != nullptr) {
        outPicSlots->clear();
        auto picIt = m_picSlotsByFunc.find(scriptFunc);
        if (picIt != m_picSlotsByFunc.end() && picIt->second.size() > prevPicCount) {
            outPicSlots->assign(picIt->second.begin() + static_cast<std::ptrdiff_t>(prevPicCount), picIt->second.end());
        }
    }

    m_ssaTier2Funcs.erase(scriptFunc);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    (void)obsRanSsa;
    obsSsaProv.selectedBackend = JitBackendKind::LegacyTier2;
    obsSsaProv.emittedTier2Isa = m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar;
    if (auto prevIt = m_obsProvenance.find(scriptFunc); prevIt != m_obsProvenance.end()) {
        obsSsaProv.emittedThinArrayIsa = prevIt->second.emittedThinArrayIsa;
    }
    m_obsProvenance[scriptFunc] = obsSsaProv;
#endif
    outCodeSize = code.code_size();
    const auto tEnd = std::chrono::steady_clock::now();
    m_stats.compileUs +=
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count());
    return nativeFn;
}

asDWORD AsmJitCompiler::HandleTier2Osr(asSVMRegisters* regs, Tier1OsrSlot* slot, asPWORD targetJitArg) {
    if (slot == nullptr || slot->func == nullptr) {
        return 0u;
    }
    asJITFunction tier2 = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_osrSlots.find(slot->func);
        if (it == m_osrSlots.end() || it->second != slot) {
            return 0u;
        }
        std::atomic_ref<std::int32_t> failedRef(slot->failed);
        if (slot->tier2Fn != nullptr) {
            tier2 = slot->tier2Fn;
            if (targetJitArg == 0) {
                std::atomic_ref<std::int32_t> hotRef(slot->hotCounter);
                hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
                failedRef.store(1, std::memory_order_release);
                return 0u;
            }
        } else if (failedRef.load(std::memory_order_acquire) != 0) {
            return 0u;
        } else {
            auto* impl = static_cast<asCScriptFunction*>(slot->func);
            JitConfig promoCfg = m_config;
            const JitConfig* cfgPtr = nullptr;
            if (m_config.adaptiveAuto) {
                auto& st = m_adaptiveState[slot->func];
                ++st.callCount;
                if (m_suppressPromotion || m_frameIndex < st.cooldownUntilFrame ||
                    m_promotionsThisFrame >= m_maxPromotionsPerFrame) {
                    std::atomic_ref<std::int32_t> hotRef(slot->hotCounter);
                    hotRef.store(slot->resetThreshold, std::memory_order_relaxed);
                    return 0u;
                }
                promoCfg.enablePolyInline = (st.instabilityCount < 2u);
                promoCfg.enableZeroBookkeepingNative = true;
                promoCfg.enableArrayLicm = true;
                promoCfg.enableRefcountElision = true;
                promoCfg.enableThinEntry = true;
                promoCfg.thinAllowCalls = true;
                promoCfg.ignoreSuspend = false;
                promoCfg.backedgeSuspendPoll = true;
                promoCfg.entVarsUnchecked = false;
                cfgPtr = &promoCfg;
            }
            std::uint32_t promoGen = 0u;
            if (m_config.adaptiveAuto) {
                auto& st = m_adaptiveState[slot->func];
                promoGen = st.codeGeneration + 1u;
            }
            std::size_t codeSize = 0;
            std::vector<JitInlineCacheSlot*> ownedPicSlots;
            tier2 = CompileTier2Locked(slot->func, codeSize, cfgPtr, promoGen, &ownedPicSlots);
            if (tier2 != nullptr) {
                asJITFunction oldFn = impl->scriptData != nullptr ? impl->scriptData->jitFunction : nullptr;
                asJITFunction retainedTier1 = nullptr;
                if (m_config.adaptiveAuto) {
                    auto t1It = m_tier1ByFunc.find(slot->func);
                    if (t1It != m_tier1ByFunc.end()) {
                        retainedTier1 = t1It->second;
                    }
                }
                if (oldFn != nullptr && oldFn != &LazyCompileTrampoline && oldFn != tier2 && oldFn != retainedTier1) {
                    RetireEntryLocked(slot->func, oldFn);
                    auto t1Erase = m_tier1ByFunc.find(slot->func);
                    if (t1Erase != m_tier1ByFunc.end() && t1Erase->second == oldFn) {
                        m_tier1ByFunc.erase(t1Erase);
                    }
                }
                ClearPicRefsLocked(slot->func, oldFn);
                std::size_t thinCodeSize = 0;
                FastThinVoidFn thinFn = CompileThinVoidLocked(slot->func, thinCodeSize, cfgPtr);
                if (thinFn != nullptr) {
                    m_thinVoidByFunc[slot->func] = thinFn;
                    m_stats.totalCodeBytes += thinCodeSize;
                    m_stats.activeCodeBytes += thinCodeSize;
                }
                std::size_t thinCallCodeSize = 0;
                FastThinCallFn thinCallFn =
                    (thinFn == nullptr) ? CompileThinCallLocked(slot->func, thinCallCodeSize, cfgPtr) : nullptr;
                if (thinCallFn != nullptr) {
                    m_thinCallByFunc[slot->func] = thinCallFn;
                    m_stats.totalCodeBytes += thinCallCodeSize;
                    m_stats.activeCodeBytes += thinCallCodeSize;
                }
                std::size_t thinGuardedCodeSize = 0;
                FastThinGuardedFn thinGuardedFn =
                    (thinFn == nullptr && thinCallFn == nullptr)
                        ? CompileThinGuardedLocked(slot->func, thinGuardedCodeSize, cfgPtr)
                        : nullptr;
                if (thinGuardedFn != nullptr) {
                    m_thinGuardedByFunc[slot->func] = thinGuardedFn;
                    m_stats.totalCodeBytes += thinGuardedCodeSize;
                    m_stats.activeCodeBytes += thinGuardedCodeSize;
                }
                std::size_t thinArrayCodeSize = 0;
                FastThinArrayFn thinArrayFn = (thinFn == nullptr && thinCallFn == nullptr && thinGuardedFn == nullptr)
                                                  ? CompileThinArrayLocked(slot->func, thinArrayCodeSize, cfgPtr)
                                                  : nullptr;
                if (thinArrayFn != nullptr) {
                    m_thinArrayByFunc[slot->func] = thinArrayFn;
                    m_stats.totalCodeBytes += thinArrayCodeSize;
                    m_stats.activeCodeBytes += thinArrayCodeSize;
                }
                m_entries[tier2] = CompiledEntry{slot->func,
                                                 tier2,
                                                 codeSize,
                                                 true,
                                                 thinFn,
                                                 thinCodeSize,
                                                 thinCallFn,
                                                 thinCallCodeSize,
                                                 thinGuardedFn,
                                                 thinGuardedCodeSize,
                                                 thinArrayFn,
                                                 thinArrayCodeSize,
                                                 std::move(ownedPicSlots)};
                ++m_stats.compiledFunctions;
                ++m_stats.tier2Functions;
                ++m_stats.osrUpgrades;
                if (m_config.adaptiveAuto) {
                    auto& st = m_adaptiveState[slot->func];
                    st.codeGeneration = promoGen;
                    st.guardMissCount = 0u;
                    st.guardWindowStartFrame = m_frameIndex;
                    st.promoted = true;
                    ++m_promotionsThisFrame;
                    ++m_stats.autoPromotions;
                }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                RecordExecEvent(JitExecEventKind::OsrUpgrade, slot->func, promoGen, 0u);
#endif
                m_stats.totalCodeBytes += codeSize;
                m_stats.activeCodeBytes += codeSize;
                slot->tier2Fn = tier2;
                if (impl->scriptData != nullptr) {
                    // Single-threaded engine execution invariant: VM and FastCallBridge read jitFunction unlocked.
                    impl->scriptData->jitFunction = tier2;
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
                    impl->scriptData->jitThinFunction = reinterpret_cast<void*>(thinFn);
                    impl->scriptData->jitMetaFlags = (thinFn != nullptr) ? 1u : 0u;
#endif
                }
                if (targetJitArg == 0) {
                    std::atomic_ref<std::int32_t> hotRef(slot->hotCounter);
                    hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
                    failedRef.store(1, std::memory_order_release);
                }
                m_codeEpoch.fetch_add(1, std::memory_order_release);
            } else {
                slot->hardCompileFailed = true;
                std::atomic_ref<std::int32_t> hotRef(slot->hotCounter);
                hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
                failedRef.store(1, std::memory_order_release);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                RecordExecEvent(JitExecEventKind::FallbackBail, slot->func, 0u, 0u, 0u,
                                JitFallbackReason::Tier1CompileFallback);
#endif
                return 0u;
            }
        }
    }

    if (tier2 != nullptr && targetJitArg != 0) {
        tier2(regs, targetJitArg);
        return 1u;
    }
    return 0u;
}

void AsmJitCompiler::LazyCompileTrampoline(asSVMRegisters* regs, asPWORD jitArg) {
    auto* slot = reinterpret_cast<LazySlot*>(jitArg);
    if (slot == nullptr || slot->owner == nullptr || slot->func == nullptr) {
        regs->programPointer += (1 + kPtrWords);
        return;
    }

    if (!slot->resolved.load(std::memory_order_acquire)) {
        std::size_t rem = slot->countdown.load(std::memory_order_relaxed);
        while (rem > 0) {
            if (slot->countdown.compare_exchange_weak(rem, rem - 1, std::memory_order_relaxed)) {
                regs->programPointer += (1 + kPtrWords);
                return;
            }
        }
    }

    AsmJitCompiler* owner = slot->owner;
    asIScriptFunction* func = slot->func;
    asJITFunction compiled = nullptr;
    {
        std::lock_guard<std::mutex> lock(owner->m_mutex);
        auto it = owner->m_lazySlots.find(func);
        if (it == owner->m_lazySlots.end() || it->second != slot) {
            regs->programPointer += (1 + kPtrWords);
            return;
        }
        auto* impl = static_cast<asCScriptFunction*>(func);
        if (slot->resolved.load(std::memory_order_relaxed)) {
            asJITFunction existing = impl->scriptData != nullptr ? impl->scriptData->jitFunction : nullptr;
            compiled = (existing != &LazyCompileTrampoline) ? existing : nullptr;
        } else {
            Tier1OsrSlot* osrSlot = nullptr;
            if (owner->m_config.enableTieredOsr) {
                osrSlot = new Tier1OsrSlot();
                osrSlot->owner = owner;
                osrSlot->func = func;
                osrSlot->resetThreshold = static_cast<std::int32_t>(
                    owner->m_config.tier2EntryThreshold > 0 ? owner->m_config.tier2EntryThreshold : 16);
                osrSlot->hotCounter = osrSlot->resetThreshold;
                owner->m_osrSlots[func] = osrSlot;
            }
            std::size_t codeSize = 0;
            compiled = owner->CompileTier1Locked(func, codeSize, osrSlot);
            if (compiled != nullptr) {
                owner->m_entries[compiled] = CompiledEntry{func, compiled, codeSize, false};
                owner->m_tier1ByFunc[func] = compiled;
                ++owner->m_stats.compiledFunctions;
                ++owner->m_stats.tier1Functions;
                owner->m_stats.totalCodeBytes += codeSize;
                owner->m_stats.activeCodeBytes += codeSize;
                impl->scriptData->jitFunction = compiled;
                owner->m_codeEpoch.fetch_add(1, std::memory_order_release);
            } else {
                if (osrSlot != nullptr) {
                    owner->m_osrSlots.erase(func);
                    delete osrSlot;
                }
                asUINT bcLen = 0;
                asDWORD* bc = impl->GetByteCode(&bcLen);
                if (bc != nullptr) {
                    for (const std::size_t off : slot->entryWordOffsets) {
                        if (off + 1 + static_cast<std::size_t>(kPtrWords) <= bcLen) {
                            WriteBcPtrArg(bc + off, 0, 1);
                        }
                    }
                }
                impl->scriptData->jitFunction = nullptr;
                ++owner->m_stats.fallbackFunctions;
            }
            slot->resolved.store(true, std::memory_order_release);
        }
    }

    if (compiled != nullptr) {
        compiled(regs, 1);
    } else {
        regs->programPointer += (1 + kPtrWords);
    }
}

void AsmJitCompiler::NewFunction(asIScriptFunction* scriptFunc) {
    if (!m_caps.hasSse2 || scriptFunc == nullptr) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.fallbackFunctions;
        return;
    }

    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return;
    }

    if (m_config.eagerTier2) {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::size_t codeSize = 0;
        std::vector<JitInlineCacheSlot*> ownedPicSlots;
        asJITFunction compiled = CompileTier2Locked(scriptFunc, codeSize, nullptr, 0, &ownedPicSlots);
        if (compiled != nullptr) {
            std::size_t thinCodeSize = 0;
            FastThinVoidFn thinFn = CompileThinVoidLocked(scriptFunc, thinCodeSize);
            if (thinFn != nullptr) {
                m_thinVoidByFunc[scriptFunc] = thinFn;
                m_stats.totalCodeBytes += thinCodeSize;
                m_stats.activeCodeBytes += thinCodeSize;
            }
            std::size_t thinCallCodeSize = 0;
            FastThinCallFn thinCallFn =
                (thinFn == nullptr) ? CompileThinCallLocked(scriptFunc, thinCallCodeSize) : nullptr;
            if (thinCallFn != nullptr) {
                m_thinCallByFunc[scriptFunc] = thinCallFn;
                m_stats.totalCodeBytes += thinCallCodeSize;
                m_stats.activeCodeBytes += thinCallCodeSize;
            }
            std::size_t thinGuardedCodeSize = 0;
            FastThinGuardedFn thinGuardedFn = (thinFn == nullptr && thinCallFn == nullptr)
                                                  ? CompileThinGuardedLocked(scriptFunc, thinGuardedCodeSize)
                                                  : nullptr;
            if (thinGuardedFn != nullptr) {
                m_thinGuardedByFunc[scriptFunc] = thinGuardedFn;
                m_stats.totalCodeBytes += thinGuardedCodeSize;
                m_stats.activeCodeBytes += thinGuardedCodeSize;
            }
            std::size_t thinArrayCodeSize = 0;
            FastThinArrayFn thinArrayFn = (thinFn == nullptr && thinCallFn == nullptr && thinGuardedFn == nullptr)
                                              ? CompileThinArrayLocked(scriptFunc, thinArrayCodeSize)
                                              : nullptr;
            if (thinArrayFn != nullptr) {
                m_thinArrayByFunc[scriptFunc] = thinArrayFn;
                m_stats.totalCodeBytes += thinArrayCodeSize;
                m_stats.activeCodeBytes += thinArrayCodeSize;
            }
            impl->scriptData->jitFunction = compiled;
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
            impl->scriptData->jitThinFunction = reinterpret_cast<void*>(thinFn);
            impl->scriptData->jitMetaFlags = (thinFn != nullptr) ? 1u : 0u;
#endif
            m_entries[compiled] = CompiledEntry{scriptFunc,
                                                compiled,
                                                codeSize,
                                                true,
                                                thinFn,
                                                thinCodeSize,
                                                thinCallFn,
                                                thinCallCodeSize,
                                                thinGuardedFn,
                                                thinGuardedCodeSize,
                                                thinArrayFn,
                                                thinArrayCodeSize,
                                                std::move(ownedPicSlots)};
            ++m_stats.compiledFunctions;
            ++m_stats.tier2Functions;
            m_stats.totalCodeBytes += codeSize;
            m_stats.activeCodeBytes += codeSize;
            m_codeEpoch.fetch_add(1, std::memory_order_release);
            return;
        }
        compiled = CompileTier1Locked(scriptFunc, codeSize, nullptr);
        if (compiled != nullptr) {
            impl->scriptData->jitFunction = compiled;
            m_entries[compiled] = CompiledEntry{scriptFunc, compiled, codeSize, false};
            m_tier1ByFunc[scriptFunc] = compiled;
            ++m_stats.compiledFunctions;
            ++m_stats.tier1Functions;
            m_stats.totalCodeBytes += codeSize;
            m_stats.activeCodeBytes += codeSize;
            m_codeEpoch.fetch_add(1, std::memory_order_release);
            return;
        }
        ++m_stats.fallbackFunctions;
        return;
    }

    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, m_config, analysis) || analysis.jitEntries.empty()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.fallbackFunctions;
        return;
    }

    if (m_config.eager || m_config.hitsBeforeCompile == 0 || analysis.hasBackedges) {
        std::lock_guard<std::mutex> lock(m_mutex);
        Tier1OsrSlot* osrSlot = nullptr;
        if (m_config.enableTieredOsr) {
            osrSlot = new Tier1OsrSlot();
            osrSlot->owner = this;
            osrSlot->func = scriptFunc;
            const std::size_t thresh =
                analysis.hasBackedges ? m_config.tier2BackedgeThreshold : m_config.tier2EntryThreshold;
            osrSlot->resetThreshold = static_cast<std::int32_t>(thresh > 0 ? thresh : 64);
            osrSlot->hotCounter = osrSlot->resetThreshold;
            m_osrSlots[scriptFunc] = osrSlot;
        }
        std::size_t codeSize = 0;
        asJITFunction compiled = CompileTier1Locked(scriptFunc, codeSize, osrSlot);
        if (compiled == nullptr) {
            if (osrSlot != nullptr) {
                m_osrSlots.erase(scriptFunc);
                delete osrSlot;
            }
            ++m_stats.fallbackFunctions;
            return;
        }
        impl->scriptData->jitFunction = compiled;
        m_entries[compiled] = CompiledEntry{scriptFunc, compiled, codeSize, false};
        m_tier1ByFunc[scriptFunc] = compiled;
        ++m_stats.compiledFunctions;
        ++m_stats.tier1Functions;
        m_stats.totalCodeBytes += codeSize;
        m_stats.activeCodeBytes += codeSize;
        m_codeEpoch.fetch_add(1, std::memory_order_release);
        return;
    }

    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr) {
        return;
    }

    auto* slot = new LazySlot();
    slot->owner = this;
    slot->func = scriptFunc;
    slot->countdown.store(m_config.hitsBeforeCompile, std::memory_order_relaxed);
    slot->entryWordOffsets.reserve(analysis.jitEntries.size());
    for (const auto& entry : analysis.jitEntries) {
        slot->entryWordOffsets.push_back(entry.wordOffset);
        WriteBcPtrArg(bc + entry.wordOffset, 0, 1);
    }
    WriteBcPtrArg(bc + analysis.jitEntries[0].wordOffset, reinterpret_cast<asPWORD>(slot), 1);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_lazySlots[scriptFunc] = slot;
    impl->scriptData->jitFunction = &LazyCompileTrampoline;
}

void AsmJitCompiler::ReleaseEntryLocked(asJITFunction jitFunc) noexcept {
    auto it = m_entries.find(jitFunc);
    if (it == m_entries.end()) {
        return;
    }
    if (it->second.thinVoidFn != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.thinCodeSize) {
            m_stats.activeCodeBytes -= it->second.thinCodeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        m_hotRuntime.release(it->second.thinVoidFn);
        if (it->second.func != nullptr) {
            auto tfIt = m_thinVoidByFunc.find(it->second.func);
            if (tfIt != m_thinVoidByFunc.end() && tfIt->second == it->second.thinVoidFn) {
                m_thinVoidByFunc.erase(tfIt);
            }
        }
    }
    if (it->second.thinCallFn != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.thinCallCodeSize) {
            m_stats.activeCodeBytes -= it->second.thinCallCodeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        m_hotRuntime.release(it->second.thinCallFn);
        if (it->second.func != nullptr) {
            auto tcIt = m_thinCallByFunc.find(it->second.func);
            if (tcIt != m_thinCallByFunc.end() && tcIt->second == it->second.thinCallFn) {
                m_thinCallByFunc.erase(tcIt);
            }
        }
    }
    if (it->second.thinGuardedFn != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.thinGuardedCodeSize) {
            m_stats.activeCodeBytes -= it->second.thinGuardedCodeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        m_hotRuntime.release(it->second.thinGuardedFn);
        if (it->second.func != nullptr) {
            auto tgIt = m_thinGuardedByFunc.find(it->second.func);
            if (tgIt != m_thinGuardedByFunc.end() && tgIt->second == it->second.thinGuardedFn) {
                m_thinGuardedByFunc.erase(tgIt);
            }
        }
    }
    if (it->second.thinArrayFn != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.thinArrayCodeSize) {
            m_stats.activeCodeBytes -= it->second.thinArrayCodeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        m_hotRuntime.release(it->second.thinArrayFn);
        if (it->second.func != nullptr) {
            auto taIt = m_thinArrayByFunc.find(it->second.func);
            if (taIt != m_thinArrayByFunc.end() && taIt->second == it->second.thinArrayFn) {
                m_thinArrayByFunc.erase(taIt);
            }
        }
    }
    if (it->second.code != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.codeSize) {
            m_stats.activeCodeBytes -= it->second.codeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        (it->second.isTier2 ? m_hotRuntime : m_tier1Runtime).release(it->second.code);
        ++m_stats.releasedFunctions;
    }
    if (!it->second.ownedPicSlots.empty() && it->second.func != nullptr) {
        auto picIt = m_picSlotsByFunc.find(it->second.func);
        if (picIt != m_picSlotsByFunc.end()) {
            auto& vec = picIt->second;
            for (JitInlineCacheSlot* slot : it->second.ownedPicSlots) {
                for (std::size_t idx = 0; idx < vec.size(); ++idx) {
                    if (vec[idx] == slot) {
                        vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(idx));
                        delete slot;
                        break;
                    }
                }
            }
            if (vec.empty()) {
                m_picSlotsByFunc.erase(picIt);
            }
        }
    }
    m_entries.erase(it);
}

void AsmJitCompiler::CleanFunction(asIScriptFunction* scriptFunc, asJITFunction jitFunc) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_codeEpoch.fetch_add(1, std::memory_order_release);
    m_thinVoidByFunc.erase(scriptFunc);
    m_thinCallByFunc.erase(scriptFunc);
    m_thinGuardedByFunc.erase(scriptFunc);
    m_thinArrayByFunc.erase(scriptFunc);
    m_ssaTier2Funcs.erase(scriptFunc);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    m_obsProvenance.erase(scriptFunc);
#endif
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
    if (scriptFunc != nullptr) {
        auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
        if (impl->scriptData != nullptr) {
            impl->scriptData->jitThinFunction = nullptr;
            impl->scriptData->jitMetaFlags = 0u;
        }
    }
#endif
    asIScriptModule* depMod = (scriptFunc != nullptr) ? scriptFunc->GetModule() : nullptr;
    ClearPicRefsLocked(scriptFunc, jitFunc);
    InvalidateInlineDependentsLocked(scriptFunc, InlineInvalidationKind::PermanentUnload);
    InvalidateInlineModuleDependentsLocked(depMod);
    if (auto revIt = m_calleesByCaller.find(scriptFunc); revIt != m_calleesByCaller.end()) {
        for (asIScriptFunction* callee : revIt->second) {
            auto it = m_inlineDependents.find(callee);
            if (it == m_inlineDependents.end()) {
                continue;
            }
            auto& vec = it->second;
            for (std::size_t i = 0; i < vec.size();) {
                if (vec[i] == scriptFunc) {
                    vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    ++i;
                }
            }
            if (vec.empty()) {
                m_inlineDependents.erase(it);
            }
        }
        m_calleesByCaller.erase(revIt);
    }
    if (auto revIt = m_modulesByCaller.find(scriptFunc); revIt != m_modulesByCaller.end()) {
        for (asIScriptModule* m : revIt->second) {
            auto it = m_inlineModuleDeps.find(m);
            if (it == m_inlineModuleDeps.end()) {
                continue;
            }
            auto& vec = it->second;
            for (std::size_t i = 0; i < vec.size();) {
                if (vec[i] == scriptFunc) {
                    vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    ++i;
                }
            }
            if (vec.empty()) {
                m_inlineModuleDeps.erase(it);
            }
        }
        m_modulesByCaller.erase(revIt);
    }
    auto picIt = m_picSlotsByFunc.find(scriptFunc);
    if (picIt != m_picSlotsByFunc.end()) {
        for (JitInlineCacheSlot* slot : picIt->second) {
            delete slot;
        }
        m_picSlotsByFunc.erase(picIt);
    }
    auto t1It = m_tier1ByFunc.find(scriptFunc);
    if (t1It != m_tier1ByFunc.end()) {
        asJITFunction t1Fn = t1It->second;
        m_tier1ByFunc.erase(t1It);
        if (t1Fn != nullptr && t1Fn != jitFunc && t1Fn != &LazyCompileTrampoline) {
            bool alreadyRetired = false;
            auto retChk = m_retiredByFunc.find(scriptFunc);
            if (retChk != m_retiredByFunc.end()) {
                for (const RetiredEntry& oldEnt : retChk->second) {
                    if (oldEnt.code == t1Fn) {
                        alreadyRetired = true;
                        break;
                    }
                }
            }
            if (!alreadyRetired) {
                ReleaseEntryLocked(t1Fn);
            }
        }
    }
    m_adaptiveState.erase(scriptFunc);
    auto slotIt = m_lazySlots.find(scriptFunc);
    if (slotIt != m_lazySlots.end()) {
        delete slotIt->second;
        m_lazySlots.erase(slotIt);
    }
    auto osrIt = m_osrSlots.find(scriptFunc);
    if (osrIt != m_osrSlots.end()) {
        delete osrIt->second;
        m_osrSlots.erase(osrIt);
    }
    auto retIt = m_retiredByFunc.find(scriptFunc);
    if (retIt != m_retiredByFunc.end()) {
        for (const RetiredEntry& oldEnt : retIt->second) {
            if (m_stats.retiredFunctions > 0) {
                --m_stats.retiredFunctions;
            }
            if (m_stats.retiredCodeBytes >= oldEnt.codeSize) {
                m_stats.retiredCodeBytes -= oldEnt.codeSize;
            } else {
                m_stats.retiredCodeBytes = 0;
            }
            ClearPicRefsLocked(nullptr, oldEnt.code);
            ReleaseEntryLocked(oldEnt.code);
        }
        m_retiredByFunc.erase(retIt);
    }
    if (jitFunc != nullptr && jitFunc != &LazyCompileTrampoline) {
        ReleaseEntryLocked(jitFunc);
    }
}

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
FunctionJitStateSnapshot AsmJitCompiler::QueryFunctionJitState(asIScriptFunction* func) const noexcept {
    FunctionJitStateSnapshot snap;
    if (func == nullptr) {
        return snap;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto* impl = static_cast<asCScriptFunction*>(func);
    if (impl->scriptData != nullptr && impl->scriptData->jitFunction != nullptr &&
        impl->scriptData->jitFunction != &LazyCompileTrampoline) {
        snap.hasRawJitPtr = true;
        auto eIt = m_entries.find(impl->scriptData->jitFunction);
        if (eIt != m_entries.end()) {
            snap.rawJitPtrRegistered = true;
            snap.activeTier = eIt->second.isTier2 ? 2 : 1;
        }
    }
    if (auto aIt = m_adaptiveState.find(func); aIt != m_adaptiveState.end()) {
        snap.codeGeneration = aIt->second.codeGeneration;
        snap.promoted = aIt->second.promoted;
        snap.cooldownUntilFrame = aIt->second.cooldownUntilFrame;
        snap.guardMissCount = aIt->second.guardMissCount;
        snap.instabilityCount = aIt->second.instabilityCount;
    }
    if (auto osrIt = m_osrSlots.find(func); osrIt != m_osrSlots.end() && osrIt->second != nullptr) {
        std::atomic_ref<std::int32_t> failRef(osrIt->second->failed);
        snap.osrFailed = (failRef.load(std::memory_order_acquire) != 0);
        snap.hardCompileFailed = osrIt->second->hardCompileFailed;
    }
    snap.hasThinVoid = (m_thinVoidByFunc.find(func) != m_thinVoidByFunc.end());
    snap.hasThinCall = (m_thinCallByFunc.find(func) != m_thinCallByFunc.end());
    snap.hasThinGuarded = (m_thinGuardedByFunc.find(func) != m_thinGuardedByFunc.end());
    snap.hasThinArray = (m_thinArrayByFunc.find(func) != m_thinArrayByFunc.end());
    snap.hasThinEntry = snap.hasThinVoid || snap.hasThinCall || snap.hasThinGuarded || snap.hasThinArray;
    snap.usedSsaTier2 = (m_ssaTier2Funcs.find(func) != m_ssaTier2Funcs.end());
    if (auto pIt = m_obsProvenance.find(func); pIt != m_obsProvenance.end()) {
        const auto& prov = pIt->second;
        snap.requestedBackend = prov.requestedBackend;
        snap.selectedBackend = prov.selectedBackend;
        snap.allowedIsa = prov.allowedIsa;
        snap.emittedTier2Isa = prov.emittedTier2Isa;
        snap.emittedThinArrayIsa = prov.emittedThinArrayIsa;
        snap.ssaProfitableDecision = prov.ssaProfitableDecision;
        snap.ssaReductionLoopCount = prov.ssaReductionLoopCount;
        snap.ssaAvx2LoopCount = prov.ssaAvx2LoopCount;
        snap.ssaSse2LoopCount = prov.ssaSse2LoopCount;
        snap.ssaUnrolledScalarLoopCount = prov.ssaUnrolledScalarLoopCount;
        snap.ssaBoundsChecksEliminated = prov.ssaBoundsChecksEliminated;
    } else if (snap.activeTier == 1) {
        snap.requestedBackend = JitBackendKind::Tier1;
        snap.selectedBackend = JitBackendKind::Tier1;
        snap.allowedIsa = m_caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar;
    }
    return snap;
}

std::vector<BoundPicCacheSnapshot> AsmJitCompiler::QueryBoundPicSlotsForTest(asIScriptFunction* caller) const {
    std::vector<BoundPicCacheSnapshot> out;
    if (caller == nullptr) {
        return out;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_picSlotsByFunc.find(caller);
    if (it == m_picSlotsByFunc.end()) {
        return out;
    }
    out.reserve(it->second.size());
    for (const JitInlineCacheSlot* slot : it->second) {
        if (slot == nullptr) {
            continue;
        }
        out.push_back(
            BoundPicCacheSnapshot{slot->cachedBoundId, slot->cachedFunc[0] != nullptr, slot->cachedJit[0] != nullptr});
    }
    return out;
}

std::uint32_t AsmJitCompiler::QueryObservedReceiverFreqForTest(asIScriptFunction* caller,
                                                               void* receiverType) const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return GetObservedReceiverFreqThunk(const_cast<AsmJitCompiler*>(this), caller, receiverType);
}

void AsmJitCompiler::MarkHardCompileFailedForTest(asIScriptFunction* func) noexcept {
    if (func == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (auto osrIt = m_osrSlots.find(func); osrIt != m_osrSlots.end() && osrIt->second != nullptr) {
        osrIt->second->hardCompileFailed = true;
        std::atomic_ref<std::int32_t> hotRef(osrIt->second->hotCounter);
        hotRef.store(INT_MAX / 2, std::memory_order_relaxed);
        std::atomic_ref<std::int32_t> failRef(osrIt->second->failed);
        failRef.store(1, std::memory_order_release);
    }
}
#endif

} // namespace hl::scripting::jit

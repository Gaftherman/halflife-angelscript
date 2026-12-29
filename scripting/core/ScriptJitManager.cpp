#include "scripting/core/ScriptJitManager.h"

#include <cstddef>
#include <cstring>
#include <sstream>

#ifdef HL_ENABLE_JIT
#include <scriptarray/scriptarray.h>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/FastCallBridge.h"
#include "scripting/jit/JitCpuFeatures.h"
#endif
#include "scripting/core/ScriptContextPool.h"

namespace hl::scripting {

#ifdef HL_ENABLE_JIT
namespace jit_manager_detail {

struct ArrayLayoutProbe : CScriptArray {
    static auto BufferMember() {
        return &ArrayLayoutProbe::buffer;
    }
};

bool ComputeScriptArrayLayout(jit::ArrayAccessLayout& out) {
    asIScriptEngine* probeEngine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    if (probeEngine == nullptr) {
        return false;
    }
    RegisterScriptArray(probeEngine, true);
    asITypeInfo* type = probeEngine->GetTypeInfoByDecl("array<int>");
    if (type == nullptr) {
        probeEngine->ShutDownAndRelease();
        return false;
    }
    CScriptArray* sample = CScriptArray::Create(type, asUINT{3});
    if (sample == nullptr) {
        probeEngine->ShutDownAndRelease();
        return false;
    }

    struct BufferHeader {
        asDWORD capacity;
        asDWORD count;
    };

    auto& buffer = (*sample).*ArrayLayoutProbe::BufferMember();
    const asPWORD countOffset = offsetof(BufferHeader, count);
    sample->Reserve(8);
    const asPWORD dataOffset = reinterpret_cast<asPWORD>(sample->At(0)) - reinterpret_cast<asPWORD>(buffer);
    asUINT count = 0;
    std::memcpy(&count, reinterpret_cast<const char*>(buffer) + countOffset, sizeof(count));

    const bool ok = (dataOffset >= sizeof(BufferHeader)) && (count == sample->GetSize());
    const asPWORD bufferOffset = reinterpret_cast<asPWORD>(&buffer) - reinterpret_cast<asPWORD>(sample);

    sample->Release();
    probeEngine->ShutDownAndRelease();

    if (!ok) {
        return false;
    }
    out.templateName = "array";
    out.templateNamespace = "";
    out.indexMethod = "opIndex";
    out.bufferOffset = bufferOffset;
    out.countOffset = countOffset;
    out.dataOffset = dataOffset;
    return true;
}

const jit::ArrayAccessLayout& CachedArrayLayout() {
    static jit::ArrayAccessLayout cached{};
    static const bool valid = ComputeScriptArrayLayout(cached);
    (void)valid;
    return cached;
}

JitStats CopyStats(const jit::JitCompilerStats& src) noexcept {
    JitStats dst;
    dst.compiledFunctions = src.compiledFunctions;
    dst.tier1Functions = src.tier1Functions;
    dst.tier2Functions = src.tier2Functions;
    dst.osrUpgrades = src.osrUpgrades;
    dst.releasedFunctions = src.releasedFunctions;
    dst.fallbackFunctions = src.fallbackFunctions;
    dst.totalCodeBytes = src.totalCodeBytes;
    dst.activeCodeBytes = src.activeCodeBytes;
    dst.intrinsicHits = src.intrinsicHits;
    dst.directNativeCalls = src.directNativeCalls;
    dst.directJitCalls = src.directJitCalls;
    dst.picSites = src.picSites;
    dst.inlinedCallees = src.inlinedCallees;
    dst.hoistedGuards = src.hoistedGuards;
    dst.fastEntries = static_cast<std::size_t>(jit::GetFastEntryCount());
    dst.compileUs = src.compileUs;
    dst.thinEntries = src.thinEntries;
    dst.thinMisses = src.thinMisses;
    dst.guardExits = src.guardExits;
    dst.autoPromotions = src.autoPromotions;
    dst.autoDemotions = src.autoDemotions;
    dst.retiredFunctions = src.retiredFunctions;
    dst.retiredCodeBytes = src.retiredCodeBytes;
    return dst;
}

} // namespace jit_manager_detail
using namespace jit_manager_detail;
#endif

ScriptJitManager::ScriptJitManager() noexcept = default;
ScriptJitManager::~ScriptJitManager() noexcept {
    ResetAfterEngineShutdown();
}

JitOptions ScriptJitManager::MakePreset(JitMode mode) noexcept {
    JitOptions opts;
    opts.mode = mode;
    if (mode == JitMode::Off) {
        opts.registerLocals = false;
        opts.directNativeCall = false;
        opts.directNativeNoThrow = false;
        opts.fastScriptReturn = false;
        opts.arrayAccessFastPath = false;
        opts.stackElision = false;
        opts.ignoreSuspend = false;
        opts.ignoreContextInspect = false;
        opts.backedgeSuspendPoll = false;
        opts.vec3Intrinsic = false;
        opts.mathIntrinsic = false;
        opts.entVarsUnchecked = false;
        opts.podCtorIntrinsic = false;
        opts.scalarReplaceVec3 = false;
        opts.hoistLoopGuards = false;
        opts.inlineEntVarsRefcount = false;
        opts.inlineSmallCallees = false;
        opts.enableThinEntry = false;
        opts.enablePolyInline = false;
        opts.enableZeroBookkeepingNative = false;
        opts.enableArrayLicm = false;
        opts.enableRefcountElision = false;
        opts.adaptiveAuto = false;
        opts.enableTieredOsr = false;
        opts.eager = false;
        opts.eagerTier2 = false;
        opts.hitsBeforeCompile = 0;
        opts.tier2EntryThreshold = 0;
        opts.tier2BackedgeThreshold = 0;
    } else if (mode == JitMode::SafeFast) {
        opts.registerLocals = true;
        opts.directNativeCall = true;
        opts.directNativeNoThrow = true;
        opts.fastScriptReturn = true;
        opts.arrayAccessFastPath = true;
        opts.stackElision = true;
        opts.ignoreSuspend = false;
        opts.ignoreContextInspect = false;
        opts.backedgeSuspendPoll = true;
        opts.vec3Intrinsic = true;
        opts.mathIntrinsic = true;
        opts.entVarsUnchecked = false;
        opts.podCtorIntrinsic = true;
        opts.scalarReplaceVec3 = true;
        opts.hoistLoopGuards = true;
        opts.inlineEntVarsRefcount = true;
        opts.inlineSmallCallees = true;
        opts.enableThinEntry = false;
        opts.enablePolyInline = false;
        opts.enableZeroBookkeepingNative = false;
        opts.enableArrayLicm = false;
        opts.enableRefcountElision = false;
        opts.adaptiveAuto = false;
        opts.enableTieredOsr = true;
        opts.eager = false;
        opts.eagerTier2 = false;
        opts.hitsBeforeCompile = 4;
        opts.tier2EntryThreshold = 16;
        opts.tier2BackedgeThreshold = 64;
    } else if (mode == JitMode::AdaptiveAuto) {
        opts.registerLocals = true;
        opts.directNativeCall = true;
        opts.directNativeNoThrow = true;
        opts.fastScriptReturn = true;
        opts.arrayAccessFastPath = true;
        opts.stackElision = true;
        opts.ignoreSuspend = false;
        opts.ignoreContextInspect = false;
        opts.backedgeSuspendPoll = true;
        opts.vec3Intrinsic = true;
        opts.mathIntrinsic = true;
        opts.entVarsUnchecked = false;
        opts.podCtorIntrinsic = true;
        opts.scalarReplaceVec3 = true;
        opts.hoistLoopGuards = true;
        opts.inlineEntVarsRefcount = true;
        opts.inlineSmallCallees = true;
        opts.enableThinEntry = false;
        opts.enablePolyInline = false;
        opts.enableZeroBookkeepingNative = false;
        opts.enableArrayLicm = false;
        opts.enableRefcountElision = false;
        opts.adaptiveAuto = true;
        opts.adaptiveGuardMissThreshold = 16;
        opts.adaptiveGuardWindowFrames = 16;
        opts.adaptiveCooldownFrames = 60;
        opts.enableTieredOsr = true;
        opts.eager = false;
        opts.eagerTier2 = false;
        opts.hitsBeforeCompile = 4;
        opts.tier2EntryThreshold = 16;
        opts.tier2BackedgeThreshold = 64;
        opts.backedgePollStride = 4096;
    } else {
        opts.registerLocals = true;
        opts.directNativeCall = true;
        opts.directNativeNoThrow = true;
        opts.fastScriptReturn = true;
        opts.arrayAccessFastPath = true;
        opts.stackElision = true;
        opts.ignoreSuspend = true;
        opts.ignoreContextInspect = true;
        opts.backedgeSuspendPoll = false;
        opts.vec3Intrinsic = true;
        opts.mathIntrinsic = true;
        opts.entVarsUnchecked = true;
        opts.podCtorIntrinsic = true;
        opts.scalarReplaceVec3 = true;
        opts.hoistLoopGuards = true;
        opts.inlineEntVarsRefcount = true;
        opts.inlineSmallCallees = true;
        opts.enableThinEntry = true;
        opts.enablePolyInline = true;
        opts.enableZeroBookkeepingNative = true;
        opts.enableArrayLicm = true;
        opts.enableRefcountElision = true;
        opts.adaptiveAuto = false;
        opts.enableTieredOsr = false;
        opts.eager = true;
        opts.eagerTier2 = true;
        opts.hitsBeforeCompile = 0;
        opts.tier2EntryThreshold = 0;
        opts.tier2BackedgeThreshold = 0;
    }
    return opts;
}

const char* ScriptJitManager::BackendName() noexcept {
#ifdef HL_ENABLE_JIT
#if defined(__x86_64__) || defined(_M_X64)
    return "asmjit-x64";
#else
    return "asmjit-x86";
#endif
#else
    return "disabled";
#endif
}

bool ScriptJitManager::HasNativeJitBackend() noexcept {
#ifdef HL_ENABLE_JIT
    return jit::DetectCpuCapabilities().hasSse2;
#else
    return false;
#endif
}

bool ScriptJitManager::Attach(asIScriptEngine& engine, const JitOptions& options, std::string& outError,
                              const JitIntrinsicDescriptors* descriptors) {
    outError.clear();
    if (m_jitHandle != nullptr || m_engine != nullptr) {
        DetachBeforeEngineShutdown();
        ResetAfterEngineShutdown();
    }
    m_options = options;
    m_lastStats = JitStats{};

    if (options.mode == JitMode::Off) {
        m_engine = &engine;
        return true;
    }

#ifndef HL_ENABLE_JIT
    m_engine = &engine;
    outError = "JIT support was not compiled into this binary (HL_ENABLE_JIT=OFF)";
    return true;
#else
    const jit::CpuCapabilities caps = jit::DetectCpuCapabilities();
    if (!caps.hasSse2) {
        m_engine = &engine;
        outError = "SSE2 CPU feature not detected; falling back to AngelScript VM";
        return true;
    }

    int rc = engine.SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);
    if (rc < 0) {
        outError = "Failed to set asEP_INCLUDE_JIT_INSTRUCTIONS: " + std::to_string(rc);
        return false;
    }
    rc = engine.SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
    if (rc < 0) {
        outError = "Failed to set asEP_JIT_INTERFACE_VERSION=2: " + std::to_string(rc);
        return false;
    }
    if (options.ignoreSuspend) {
        rc = engine.SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, 1);
        if (rc < 0) {
            outError = "Failed to set asEP_BUILD_WITHOUT_LINE_CUES=1: " + std::to_string(rc);
            return false;
        }
    }

    const bool fastPathsAllowed = (options.ignoreSuspend || options.backedgeSuspendPoll);

    jit::JitConfig cfg;
    cfg.eager = options.eager;
    cfg.eagerTier2 = options.eagerTier2;
    cfg.hitsBeforeCompile = options.hitsBeforeCompile;
    cfg.tier2EntryThreshold = options.tier2EntryThreshold;
    cfg.tier2BackedgeThreshold = options.tier2BackedgeThreshold;
    cfg.enableTieredOsr = options.enableTieredOsr;
    cfg.registerLocals = options.registerLocals;
    cfg.directNativeCall = options.directNativeCall;
    cfg.directNativeNoThrow =
        options.directNativeNoThrow || (descriptors != nullptr && descriptors->directNativeNoThrow);
    cfg.fastScriptReturn = options.fastScriptReturn;
    cfg.backedgeSuspendPoll = options.backedgeSuspendPoll;
    cfg.ignoreSuspend = options.ignoreSuspend;
    cfg.vec3Intrinsic = options.vec3Intrinsic && fastPathsAllowed;
    cfg.mathIntrinsic = options.mathIntrinsic && fastPathsAllowed;
    cfg.podCtorIntrinsic = options.podCtorIntrinsic && fastPathsAllowed;
    cfg.scalarReplaceVec3 = options.scalarReplaceVec3 && fastPathsAllowed;
    cfg.hoistLoopGuards = options.hoistLoopGuards && fastPathsAllowed;
    cfg.inlineEntVarsRefcount = options.inlineEntVarsRefcount && fastPathsAllowed;
    cfg.entVarsUnchecked = options.entVarsUnchecked;
    cfg.inlineSmallCallees = options.inlineSmallCallees && fastPathsAllowed;
    cfg.enableThinEntry = options.enableThinEntry && fastPathsAllowed;
    cfg.thinAllowCalls = cfg.enableThinEntry && options.ignoreSuspend;
    cfg.enablePolyInline = options.enablePolyInline && fastPathsAllowed;
    cfg.enableZeroBookkeepingNative = options.enableZeroBookkeepingNative && fastPathsAllowed;
    cfg.enableArrayLicm = options.enableArrayLicm && fastPathsAllowed;
    cfg.enableRefcountElision = options.enableRefcountElision && fastPathsAllowed;
    cfg.adaptiveAuto = options.adaptiveAuto;
    cfg.useSsaTier2 = options.useSsaTier2;
    cfg.ssaAutoProfitable = options.ssaAutoProfitable;
    cfg.allowAvx2 = options.allowAvx2;
    cfg.adaptiveGuardMissThreshold = options.adaptiveGuardMissThreshold;
    cfg.adaptiveGuardWindowFrames = options.adaptiveGuardWindowFrames;
    cfg.adaptiveCooldownFrames = options.adaptiveCooldownFrames;
    cfg.backedgePollStride = options.backedgePollStride > 0 ? options.backedgePollStride : 256u;
    cfg.arrayAccessFastPath = options.arrayAccessFastPath && fastPathsAllowed;
    if (cfg.arrayAccessFastPath) {
        cfg.arrayAccess = CachedArrayLayout();
    }
    if (descriptors != nullptr && fastPathsAllowed) {
        if (cfg.vec3Intrinsic) {
            cfg.vec3 = descriptors->vec3;
        }
        if (cfg.mathIntrinsic) {
            cfg.mathIntrinsics = descriptors->mathIntrinsics;
        }
        if (cfg.podCtorIntrinsic) {
            cfg.podCtors = descriptors->podCtors;
        }
        cfg.pureNoEntityDestroyFuncs = descriptors->pureNoEntityDestroyFuncs;
        for (const std::string& decl : descriptors->pureNoEntityDestroyDecls) {
            asIScriptFunction* fn = engine.GetGlobalFunctionByDecl(decl.c_str());
            asPWORD fp = 0;
            if (jit::ResolveSystemFunctionAddress(fn, fp)) {
                cfg.pureNoEntityDestroyFuncs.push_back(fp);
            }
        }
        cfg.nativeEffectFlags = descriptors->nativeEffectFlags;
        for (const auto& entry : descriptors->nativeEffectDecls) {
            asIScriptFunction* fn = engine.GetGlobalFunctionByDecl(entry.first.c_str());
            if (fn != nullptr) {
                cfg.nativeEffectFlags[fn->GetId()] |= entry.second;
            }
        }
        if (descriptors->entVars.IsValid()) {
            cfg.entVars = descriptors->entVars;
            cfg.entVars.unchecked = options.entVarsUnchecked;
            cfg.entVars.inlineRefcount = options.inlineEntVarsRefcount;
        }
    }

    auto* jitPtr = new jit::AsmJitCompiler(cfg, engine);
    rc = engine.SetJITCompiler(jitPtr);
    if (rc < 0) {
        delete jitPtr;
        outError = "SetJITCompiler failed with code " + std::to_string(rc);
        return false;
    }

    if (options.backedgeSuspendPoll && !options.ignoreSuspend) {
        jit::SetPollStepsCallback(&ScriptContextPool::JitPollStepsTrampoline);
    }

    m_jitHandle = jitPtr;
    m_engine = &engine;
    return true;
#endif
}

void ScriptJitManager::DetachBeforeEngineShutdown() noexcept {
    if (m_engine != nullptr) {
#ifdef HL_ENABLE_JIT
        if (m_jitHandle != nullptr) {
            auto* jitPtr = static_cast<jit::AsmJitCompiler*>(m_jitHandle);
            m_lastStats = CopyStats(jitPtr->GetStats());
            if (m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
                jit::SetPollStepsCallback(nullptr);
            }
        }
#endif
    }
}

void ScriptJitManager::ResetAfterEngineShutdown() noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        auto* jitPtr = static_cast<jit::AsmJitCompiler*>(m_jitHandle);
        m_lastStats = CopyStats(jitPtr->GetStats());
        if (m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
            jit::SetPollStepsCallback(nullptr);
        }
        delete jitPtr;
        m_jitHandle = nullptr;
    }
#endif
    m_engine = nullptr;
}

bool ScriptJitManager::IsAttached() const noexcept {
#ifdef HL_ENABLE_JIT
    return m_jitHandle != nullptr;
#else
    return false;
#endif
}

JitMode ScriptJitManager::GetMode() const noexcept {
    return m_options.mode;
}

const JitOptions& ScriptJitManager::GetOptions() const noexcept {
    return m_options;
}

JitStats ScriptJitManager::GetStats() const noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        return CopyStats(static_cast<const jit::AsmJitCompiler*>(m_jitHandle)->GetStats());
    }
#endif
    return m_lastStats;
}

std::string ScriptJitManager::CpuIsaSummary() const {
#ifdef HL_ENABLE_JIT
    return jit::DetectCpuCapabilities().Summary();
#else
    return "disabled";
#endif
}

void ScriptJitManager::NotifyFrameBoundary() noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->NotifyFrameBoundary();
    }
#endif
}

void ScriptJitManager::SetSuppressPromotion(bool suppress) noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->SetSuppressPromotion(suppress);
    }
#endif
}

void ScriptJitManager::NotifyAdaptiveFault(asIScriptFunction* func) noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->NotifyAdaptiveFault(func);
    }
#endif
}

void ScriptJitManager::NotifyAdaptiveGuardMiss(asIScriptFunction* func) noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->NotifyAdaptiveGuardMiss(func);
    }
#endif
}

void ScriptJitManager::NotifyAdaptiveGuardMiss(asIScriptFunction* func, std::uint32_t generation) noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->NotifyAdaptiveGuardMiss(func, generation);
    }
#endif
}

void ScriptJitManager::ReclaimRetiredCode() noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->ReclaimRetiredCode();
    }
#endif
}

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
jit::FunctionJitStateSnapshot ScriptJitManager::QueryFunctionJitState(asIScriptFunction* func) const noexcept {
    if (m_jitHandle != nullptr) {
        return static_cast<jit::AsmJitCompiler*>(m_jitHandle)->QueryFunctionJitState(func);
    }
    return {};
}

void ScriptJitManager::MarkHardCompileFailedForTest(asIScriptFunction* func) noexcept {
    if (m_jitHandle != nullptr) {
        static_cast<jit::AsmJitCompiler*>(m_jitHandle)->MarkHardCompileFailedForTest(func);
    }
}
#endif

void ScriptJitManager::AdaptiveFaultTrampoline(void* userData, asIScriptFunction* func) noexcept {
    if (userData != nullptr) {
        static_cast<ScriptJitManager*>(userData)->NotifyAdaptiveFault(func);
    }
}

std::string ScriptJitManager::FormatStatus() const {
    const JitStats s = GetStats();
    std::ostringstream oss;
    oss << "[hl_as] jit"
        << " backend=" << BackendName() << " isa=" << CpuIsaSummary() << " attached=" << (IsAttached() ? 1 : 0)
        << " mode=" << static_cast<int>(m_options.mode) << " compiled_funcs=" << s.compiledFunctions
        << " tier1_funcs=" << s.tier1Functions << " tier2_funcs=" << s.tier2Functions
        << " osr_upgrades=" << s.osrUpgrades << " released_funcs=" << s.releasedFunctions
        << " fallback_funcs=" << s.fallbackFunctions << " code_bytes=" << s.totalCodeBytes
        << " active_code_bytes=" << s.activeCodeBytes << " intrinsics=" << s.intrinsicHits
        << " direct_native=" << s.directNativeCalls << " direct_jit_calls=" << s.directJitCalls
        << " pic_sites=" << s.picSites << " inlined_callees=" << s.inlinedCallees
        << " hoisted_guards=" << s.hoistedGuards << " fast_entries=" << s.fastEntries << " compile_us=" << s.compileUs
        << " thin_entries=" << s.thinEntries << " thin_misses=" << s.thinMisses << " guard_exits=" << s.guardExits
        << " auto_promotions=" << s.autoPromotions << " auto_demotions=" << s.autoDemotions
        << " retired_funcs=" << s.retiredFunctions << " retired_bytes=" << s.retiredCodeBytes;
    return oss.str();
}

} // namespace hl::scripting

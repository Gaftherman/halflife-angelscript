#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <angelscript.h>

#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting {

struct EntVarsLayoutDesc;

struct JitIntrinsicDescriptors {
    jit::Vec3IntrinsicConfig vec3;
    std::vector<jit::MathIntrinsicEntry> mathIntrinsics;
    std::vector<jit::PodCtorEntry> podCtors;
    std::vector<asPWORD> pureNoEntityDestroyFuncs;
    std::vector<std::string> pureNoEntityDestroyDecls;
    std::unordered_map<int, std::uint32_t> nativeEffectFlags;
    std::vector<std::pair<std::string, std::uint32_t>> nativeEffectDecls;
    jit::EntVarsIntrinsicConfig entVars;
    bool directNativeNoThrow = false;
};

enum class JitMode { Off = 0, SafeFast = 1, MaxPerf = 2, AdaptiveAuto = 3 };

struct JitOptions {
    JitMode mode = JitMode::SafeFast;
    bool registerLocals = true;
    bool directNativeCall = true;
    bool directNativeNoThrow = false;
    bool fastScriptReturn = true;
    bool arrayAccessFastPath = false;
    bool stackElision = false;
    bool ignoreSuspend = false;
    bool ignoreContextInspect = false;
    bool backedgeSuspendPoll = false;
    bool vec3Intrinsic = false;
    bool mathIntrinsic = false;
    bool entVarsUnchecked = false;
    bool podCtorIntrinsic = false;
    bool scalarReplaceVec3 = false;
    bool hoistLoopGuards = false;
    bool inlineEntVarsRefcount = false;
    bool inlineSmallCallees = true;
    bool enableThinEntry = false;
    bool enablePolyInline = false;
    bool enableZeroBookkeepingNative = false;
    bool enableArrayLicm = false;
    bool enableRefcountElision = false;
    bool adaptiveAuto = false;
    bool useSsaTier2 = false;
    bool ssaAutoProfitable = false;
    bool allowAvx2 = true;
    std::uint32_t adaptiveGuardMissThreshold = 16;
    std::uint32_t adaptiveGuardWindowFrames = 16;
    std::uint32_t adaptiveCooldownFrames = 60;
    bool enableTieredOsr = true;
    bool eager = false;
    bool eagerTier2 = false;
    std::size_t hitsBeforeCompile = 4;
    std::size_t tier2EntryThreshold = 16;
    std::size_t tier2BackedgeThreshold = 64;
    std::uint32_t backedgePollStride = 256;
};

struct JitStats {
    std::size_t compiledFunctions = 0;
    std::size_t tier1Functions = 0;
    std::size_t tier2Functions = 0;
    std::size_t osrUpgrades = 0;
    std::size_t releasedFunctions = 0;
    std::size_t fallbackFunctions = 0;
    std::size_t totalCodeBytes = 0;
    std::size_t activeCodeBytes = 0;
    std::size_t intrinsicHits = 0;
    std::size_t directNativeCalls = 0;
    std::size_t directJitCalls = 0;
    std::size_t picSites = 0;
    std::size_t inlinedCallees = 0;
    std::size_t hoistedGuards = 0;
    std::size_t fastEntries = 0;
    std::uint64_t compileUs = 0;
    std::uint64_t thinEntries = 0;
    std::uint64_t thinMisses = 0;
    std::uint64_t guardExits = 0;
    std::size_t autoPromotions = 0;
    std::size_t autoDemotions = 0;
    std::size_t retiredFunctions = 0;
    std::size_t retiredCodeBytes = 0;
};

class ScriptJitManager {
public:
    ScriptJitManager() noexcept;
    ~ScriptJitManager() noexcept;

    ScriptJitManager(const ScriptJitManager&) = delete;
    ScriptJitManager& operator=(const ScriptJitManager&) = delete;

    static JitOptions MakePreset(JitMode mode) noexcept;
    static const char* BackendName() noexcept;
    static bool HasNativeJitBackend() noexcept;

    bool Attach(asIScriptEngine& engine, const JitOptions& options, std::string& outError,
                const JitIntrinsicDescriptors* descriptors = nullptr);
    void DetachBeforeEngineShutdown() noexcept;
    void ResetAfterEngineShutdown() noexcept;

    bool IsAttached() const noexcept;
    JitMode GetMode() const noexcept;
    const JitOptions& GetOptions() const noexcept;
    JitStats GetStats() const noexcept;
    std::string CpuIsaSummary() const;
    void NotifyFrameBoundary() noexcept;
    void SetSuppressPromotion(bool suppress) noexcept;
    void NotifyAdaptiveFault(asIScriptFunction* func) noexcept;
    void NotifyAdaptiveGuardMiss(asIScriptFunction* func) noexcept;
    void NotifyAdaptiveGuardMiss(asIScriptFunction* func, std::uint32_t generation) noexcept;
    void ReclaimRetiredCode() noexcept;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    jit::FunctionJitStateSnapshot QueryFunctionJitState(asIScriptFunction* func) const noexcept;
    void MarkHardCompileFailedForTest(asIScriptFunction* func) noexcept;
#endif
    static void AdaptiveFaultTrampoline(void* userData, asIScriptFunction* func) noexcept;

    std::string FormatStatus() const;

private:
    asIScriptEngine* m_engine = nullptr;
    JitOptions m_options;
    JitStats m_lastStats;
    void* m_jitHandle = nullptr;
};

} // namespace hl::scripting

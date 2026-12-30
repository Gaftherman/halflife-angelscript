#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <angelscript.h>
#ifdef HL_ENABLE_JIT
#include "scripting/jit/FastCallBridge.h"
#endif

namespace hl::scripting {

class IGoldSrcHost;

enum class ExecutionStatus { Ok = 0, PrepareFailed, DepthExceeded, PoolExhausted, Exception, Timeout, EngineError };

struct ExecutionResult {
    ExecutionStatus status = ExecutionStatus::Ok;
    int asResult = asSUCCESS;
    std::uint64_t stepsUsed = 0;
    std::string diagnostic;
};

struct BudgetConfig {
    int budgetMs = 10;
    std::uint64_t budgetSteps = 250000;
    std::size_t maxPooled = 16;
    std::size_t maxReentryDepth = 8;
};

struct PoolStats {
    std::size_t activeContexts = 0;
    std::size_t pooledContexts = 0;
    std::size_t peakActiveContexts = 0;
    std::uint64_t totalCreated = 0;
    std::uint64_t totalDestroyed = 0;
    std::uint64_t exceptionCount = 0;
    std::uint64_t timeoutCount = 0;
    std::uint64_t internalContextBorrows = 0;
    std::uint64_t maxInvocationUs = 0;
    std::uint64_t lastFrameDispatchUs = 0;
    std::uint64_t maxFrameDispatchUs = 0;
    std::uint64_t totalFrameDispatchUs = 0;
    std::uint64_t frameCount = 0;
    std::uint64_t gcRuns = 0;
    std::uint64_t totalGcUs = 0;
    std::uint64_t maxGcUs = 0;
};

struct ProfilePercentiles {
    std::size_t samples = 0;
    std::uint64_t avgUs = 0;
    std::uint64_t p50Us = 0;
    std::uint64_t p95Us = 0;
    std::uint64_t p99Us = 0;
    std::uint64_t maxUs = 0;
};

struct ProfilePercentilesNs {
    std::size_t samples = 0;
    std::uint64_t avgNs = 0;
    std::uint64_t p50Ns = 0;
    std::uint64_t p95Ns = 0;
    std::uint64_t p99Ns = 0;
    std::uint64_t maxNs = 0;
};

struct ActiveBudgetState {
    std::chrono::steady_clock::time_point deadline;
    std::uint64_t stepsRemaining = 0;
    std::uint64_t stepsUsed = 0;
    std::uint32_t clockCheckTick = 0;
    bool deadlineInitialized = false;
    bool timedOut = false;
    bool deadlineExceeded = false;
    bool stepLimitExceeded = false;
};

class ScriptContextPool {
public:
    ScriptContextPool() = default;
    ~ScriptContextPool();

    ScriptContextPool(const ScriptContextPool&) = delete;
    ScriptContextPool& operator=(const ScriptContextPool&) = delete;

    bool Attach(asIScriptEngine& engine, IGoldSrcHost& host, const BudgetConfig& config, std::string& outError);
    void EnterShutdownMode() noexcept;
    void ResetAfterEngineShutdown() noexcept;
    void DetachCallbacks() noexcept;
    void DrainAndRelease() noexcept;
    void UpdateBudget(int budgetMs, std::uint64_t budgetSteps) noexcept;

    class LoadingScope {
    public:
        explicit LoadingScope(ScriptContextPool& pool) noexcept : m_pool(&pool) {
            ++m_pool->m_loadingOverrideDepth;
            m_pool->RefreshLoadingByte();
        }
        ~LoadingScope() noexcept {
            if (m_pool != nullptr && m_pool->m_loadingOverrideDepth > 0) {
                --m_pool->m_loadingOverrideDepth;
                m_pool->RefreshLoadingByte();
            }
        }
        LoadingScope(const LoadingScope&) = delete;
        LoadingScope& operator=(const LoadingScope&) = delete;

    private:
        ScriptContextPool* m_pool = nullptr;
    };

    std::size_t GetDepth() const noexcept;
    std::size_t GetMaxReentryDepth() const noexcept;
    const PoolStats& GetStats() const noexcept;
    void RecordFrameDispatch(std::uint64_t elapsedUs) noexcept;
    void RecordInvocationSample(std::uint64_t elapsedUs) noexcept;
    void RecordFrameDispatchNs(std::uint64_t elapsedNs) noexcept;
    void RecordInvocationSampleNs(std::uint64_t elapsedNs) noexcept;
    ProfilePercentiles ComputeFramePercentiles() const noexcept;
    ProfilePercentiles ComputeInvocationPercentiles() const noexcept;
    ProfilePercentilesNs ComputeFramePercentilesNs() const noexcept;
    ProfilePercentilesNs ComputeInvocationPercentilesNs() const noexcept;
    void ResetProfileSamples() noexcept;
    std::string FormatProfileReport(const char* prefix = "[hl_as]") const;
    std::string FormatProfileReportNs(const char* prefix = "[hl_as]") const;

    std::uint64_t GetCurrentModuleId() const noexcept;
    bool IsCurrentModuleLoading() const noexcept;
    const std::uint8_t* GetLoadingBytePtr() const noexcept {
        return &m_isLoadingByte;
    }
    bool IsScriptMessageOpen() const noexcept {
        return m_scriptMsgOpen;
    }
    void SetScriptMessageOpen(bool open) noexcept {
        m_scriptMsgOpen = open;
        if (open) {
            m_fastGateMask |= kGateMsgOpen;
        } else {
            m_fastGateMask &= ~kGateMsgOpen;
        }
    }

    ExecutionResult ExecuteFunction(asIScriptFunction& function, std::uint64_t moduleId, bool isLoading,
                                    const std::function<void(asIScriptContext&)>& prepareArgs = {},
                                    const std::function<void(asIScriptContext&)>& captureReturn = {});

    ExecutionStatus ExecuteVoidNoArgFast(asIScriptFunction& function, asIScriptObject* obj, std::uint64_t moduleId);

#ifdef HL_ENABLE_JIT
    ExecutionStatus ExecutePreparedFastCall(const jit::PreparedFastCall& prepared, asIScriptObject* obj,
                                            std::uint64_t moduleId, const jit::FastJitArg* fastArgs,
                                            jit::FastJitReturn* fastRet, bool allowThinGuarded = true);
#endif

    ExecutionStatus ExecuteFastCall(asIScriptFunction& function, asIScriptObject* obj, std::uint64_t moduleId,
                                    const void* fastArgs, std::size_t argCount, void* fastRet,
                                    const std::function<void(asIScriptContext&)>& prepareFallback = {},
                                    const std::function<void(asIScriptContext&)>& captureFallback = {});

    ExecutionResult ResetGlobalVars(asIScriptModule& module, std::uint64_t moduleId, bool isLoading);

    std::uint32_t RunBoundedGC(std::uint32_t maxPasses = 4);
    void DiscardModuleBounded(const std::string& moduleName);

    static std::string FormatExceptionDiagnostic(asIScriptContext& ctx);
    void AttachUserRuntime(void* runtime) noexcept {
        m_userRuntime = runtime;
    }
    void SetFastJitPolicy(bool enabled, bool allowSuspendPoll) noexcept {
        m_fastJitEnabled = enabled;
        m_fastSuspendPoll = allowSuspendPoll;
        if (enabled) {
            m_fastGateMask &= ~kGateFastDisabled;
        } else {
            m_fastGateMask |= kGateFastDisabled;
        }
    }
    using AdaptiveFaultFn = void (*)(void* userData, asIScriptFunction* func) noexcept;
    void SetAdaptiveFaultCallback(void* userData, AdaptiveFaultFn fn) noexcept {
        m_adaptiveFaultUserData = userData;
        m_adaptiveFaultFn = fn;
    }
#if defined(HL_ENABLE_JIT) && defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    std::size_t CountStaleFastCacheEntriesForTest() const noexcept;
#endif
    static void* GetActiveUserRuntime() noexcept;
    static void JitPollStepsTrampoline(asIScriptContext* ctx, asDWORD steps) noexcept;

private:
    struct FrameGuard;
    struct InvocationScope;

    static asIScriptContext* RequestContextTrampoline(asIScriptEngine* engine, void* param);
    static void ReturnContextTrampoline(asIScriptEngine* engine, asIScriptContext* ctx, void* param);
    static void LineCallbackTrampoline(asIScriptContext* ctx, void* param);

    asIScriptContext* BorrowRawContext(bool isInternal);
    void ReturnRawContext(asIScriptContext* ctx, bool forceDestroy) noexcept;
    void EnsureBudgetForActiveContext(asIScriptContext* ctx, bool isInternal) noexcept;
    void OnLineCallback(asIScriptContext* ctx) noexcept;
    void OnJitPollSteps(asIScriptContext* ctx, asDWORD steps) noexcept;

    static constexpr std::uint32_t kGateFastDisabled = 1u << 0;
    static constexpr std::uint32_t kGateMsgOpen = 1u << 1;
    static constexpr std::uint32_t kGateReject = 1u << 2;
    static constexpr std::uint32_t kGateBudgetActive = 1u << 3;
    static constexpr std::uint32_t kGateDepthNonZero = 1u << 4;
    static constexpr std::uint32_t kGateDetached = 1u << 5;
    static constexpr std::uint32_t kThinBlockedMask =
        kGateFastDisabled | kGateMsgOpen | kGateReject | kGateBudgetActive | kGateDepthNonZero | kGateDetached;

    asIScriptEngine* m_engine = nullptr;
    IGoldSrcHost* m_host = nullptr;
    asIScriptContext* m_fastCtx = nullptr;
    std::uint32_t m_fastGateMask = kGateFastDisabled | kGateDetached;
    bool m_fastJitEnabled = false;
    bool m_fastSuspendPoll = true;
#ifdef HL_ENABLE_JIT
    static constexpr std::size_t kFastCacheSets = 16;
    static constexpr std::size_t kFastCacheWays = 4;
    static constexpr std::size_t kFastCacheSetMask = kFastCacheSets - 1;
    struct FastCacheSlot {
        asIScriptFunction* func = nullptr;
        const void* objType = nullptr;
        jit::PreparedFastCall prepared;
    };
    static std::size_t FastCacheSetIndex(const void* fn, const void* ot) noexcept {
        const std::uintptr_t h1 = reinterpret_cast<std::uintptr_t>(fn) >> 4;
        const std::uintptr_t h2 = reinterpret_cast<std::uintptr_t>(ot) >> 4;
        std::uint64_t h = static_cast<std::uint64_t>(h1) ^ (static_cast<std::uint64_t>(h2) * 0x9E3779B97F4A7C15ULL);
        h ^= h >> 30;
        h *= 0xBF58476D1CE4E5B9ULL;
        h ^= h >> 27;
        return static_cast<std::size_t>(h) & kFastCacheSetMask;
    }
    void* m_cachedCompilerOwner = nullptr;
    const std::atomic<std::uint64_t>* m_cachedCodeEpochPtr = nullptr;
    std::array<std::array<FastCacheSlot, kFastCacheWays>, kFastCacheSets> m_fastCallCache{};
    std::array<std::array<FastCacheSlot, kFastCacheWays>, kFastCacheSets> m_voidFastCache{};
    std::array<std::uint8_t, kFastCacheSets> m_fastCallVictim{};
    std::array<std::uint8_t, kFastCacheSets> m_voidFastVictim{};
    void ClearFastCaches() noexcept {
        m_cachedCompilerOwner = nullptr;
        m_cachedCodeEpochPtr = nullptr;
        for (auto& set : m_fastCallCache) {
            for (auto& s : set) {
                s.func = nullptr;
                s.objType = nullptr;
                s.prepared.Clear();
            }
        }
        for (auto& set : m_voidFastCache) {
            for (auto& s : set) {
                s.func = nullptr;
                s.objType = nullptr;
                s.prepared.Clear();
            }
        }
        m_fastCallVictim.fill(0);
        m_voidFastVictim.fill(0);
    }
    void RefreshCompilerCache() noexcept;
#endif
    BudgetConfig m_config;
    PoolStats m_stats;
    std::vector<asIScriptContext*> m_pool;
    static constexpr std::size_t kMaxInlineStack = 32;
    std::array<std::uint64_t, kMaxInlineStack> m_moduleStack{};
    std::array<std::uint8_t, kMaxInlineStack> m_loadingStack{};
    std::size_t m_stackDepth = 0;
    std::size_t m_depth = 0;
    ActiveBudgetState* m_activeBudget = nullptr;
    ActiveBudgetState m_ownedBudget;
    void RefreshLoadingByte() noexcept {
        m_isLoadingByte =
            (m_loadingOverrideDepth > 0 || (m_stackDepth > 0 && m_loadingStack[m_stackDepth - 1] != 0)) ? 1u : 0u;
    }

    std::size_t m_loadingOverrideDepth = 0;
    std::uint8_t m_isLoadingByte = 0;
    bool m_scriptMsgOpen = false;
    void* m_userRuntime = nullptr;
    ScriptContextPool* m_internalPrevTlsPool = nullptr;
    void* m_internalPrevTlsRuntime = nullptr;
    bool m_internalOwnsBudget = false;
    bool m_rejectContextRequests = false;
    bool m_callbacksInstalled = false;
    void* m_adaptiveFaultUserData = nullptr;
    AdaptiveFaultFn m_adaptiveFaultFn = nullptr;

    static constexpr std::size_t kProfileCapacity = 4096;
    std::array<std::uint32_t, kProfileCapacity> m_frameSamples{};
    std::size_t m_frameSampleWrite = 0;
    std::size_t m_frameSampleCount = 0;
    std::array<std::uint32_t, kProfileCapacity> m_invSamples{};
    std::size_t m_invSampleWrite = 0;
    std::size_t m_invSampleCount = 0;
    std::array<std::uint64_t, kProfileCapacity> m_frameSamplesNs{};
    std::size_t m_frameSampleNsWrite = 0;
    std::size_t m_frameSampleNsCount = 0;
    std::array<std::uint64_t, kProfileCapacity> m_invSamplesNs{};
    std::size_t m_invSampleNsWrite = 0;
    std::size_t m_invSampleNsCount = 0;
};

} // namespace hl::scripting

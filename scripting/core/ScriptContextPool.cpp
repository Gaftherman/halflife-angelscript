#include "scripting/core/ScriptContextPool.h"

#include <algorithm>
#include <limits>
#include <sstream>

#ifdef HL_ENABLE_JIT
#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/FastCallBridge.h"
#endif
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

namespace context_pool_detail {
thread_local ScriptContextPool* g_tlsActivePool = nullptr;
thread_local void* g_tlsActiveUserRuntime = nullptr;

struct TlsPoolGuard {
    ScriptContextPool* prevPool = nullptr;
    void* prevUserRuntime = nullptr;

    TlsPoolGuard(ScriptContextPool* pool, void* userRuntime) noexcept
        : prevPool(g_tlsActivePool), prevUserRuntime(g_tlsActiveUserRuntime) {
        g_tlsActivePool = pool;
        g_tlsActiveUserRuntime = userRuntime;
    }

    ~TlsPoolGuard() noexcept {
        g_tlsActivePool = prevPool;
        g_tlsActiveUserRuntime = prevUserRuntime;
    }
};
} // namespace context_pool_detail
using namespace context_pool_detail;

struct ScriptContextPool::FrameGuard {
    ScriptContextPool* pool = nullptr;
    ScriptContextPool* prevPool = nullptr;
    void* prevUserRuntime = nullptr;
    bool ownsBudget = false;
    bool pushed = false;
    std::uint64_t savedModuleId = 0;

    FrameGuard(ScriptContextPool* p, std::uint64_t moduleId, bool isLoading) noexcept
        : pool(p), prevPool(g_tlsActivePool), prevUserRuntime(g_tlsActiveUserRuntime) {
        g_tlsActivePool = p;
        g_tlsActiveUserRuntime = p->m_userRuntime;
        if (pool->m_activeBudget == nullptr) {
            ownsBudget = true;
            ActiveBudgetState& b = pool->m_ownedBudget;
            b.stepsRemaining = pool->m_config.budgetSteps;
            b.stepsUsed = 0;
            b.clockCheckTick = 0;
            b.deadlineInitialized = false;
            b.timedOut = false;
            b.deadlineExceeded = false;
            b.stepLimitExceeded = false;
            pool->m_activeBudget = &b;
            pool->m_fastGateMask |= ScriptContextPool::kGateBudgetActive;
        }
        if (pool->m_stackDepth < ScriptContextPool::kMaxInlineStack) {
            pool->m_moduleStack[pool->m_stackDepth] = moduleId;
            pool->m_loadingStack[pool->m_stackDepth] = isLoading ? 1u : 0u;
            ++pool->m_stackDepth;
            pushed = true;
        }
        pool->RefreshLoadingByte();
        ++pool->m_depth;
        pool->m_fastGateMask |= ScriptContextPool::kGateDepthNonZero;
    }

    ~FrameGuard() noexcept {
        --pool->m_depth;
        if (pool->m_depth == 0) {
            pool->m_fastGateMask &= ~ScriptContextPool::kGateDepthNonZero;
        }
        if (pushed && pool->m_stackDepth > 0) {
            --pool->m_stackDepth;
        }
        pool->RefreshLoadingByte();
        if (ownsBudget) {
            pool->m_activeBudget = nullptr;
            pool->m_fastGateMask &= ~ScriptContextPool::kGateBudgetActive;
        }
        g_tlsActivePool = prevPool;
        g_tlsActiveUserRuntime = prevUserRuntime;
    }
};

ScriptContextPool::~ScriptContextPool() {
    DetachCallbacks();
    DrainAndRelease();
}

bool ScriptContextPool::Attach(asIScriptEngine& engine, IGoldSrcHost& host, const BudgetConfig& config,
                               std::string& outError) {
    outError.clear();
    m_engine = &engine;
    m_host = &host;
    m_config = config;
    if (m_config.budgetMs < 1) {
        m_config.budgetMs = 1;
    }
    if (m_config.budgetSteps < 100) {
        m_config.budgetSteps = 100;
    }
    if (m_config.maxPooled < 1) {
        m_config.maxPooled = 1;
    }
    if (m_config.maxReentryDepth < 1) {
        m_config.maxReentryDepth = 1;
    }

    int rc = m_engine->SetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, 0);
    if (rc < 0) {
        outError = "Failed to disable automatic global initialization: " + std::to_string(rc);
        return false;
    }

    rc = m_engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT, 0);
    if (rc < 0) {
        outError = "Failed to disable automatic garbage collection: " + std::to_string(rc);
        return false;
    }

    rc = m_engine->SetContextCallbacks(RequestContextTrampoline, ReturnContextTrampoline, this);
    if (rc < 0) {
        outError = "SetContextCallbacks failed: " + std::to_string(rc);
        return false;
    }
    m_callbacksInstalled = true;
    m_fastGateMask &= ~(kGateDetached | kGateReject);
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
    RefreshCompilerCache();
#endif
    return true;
}

#ifdef HL_ENABLE_JIT
void ScriptContextPool::RefreshCompilerCache() noexcept {
    if (m_engine == nullptr) {
        m_cachedCompilerOwner = nullptr;
        m_cachedCodeEpochPtr = nullptr;
        return;
    }
    auto* compiler = static_cast<jit::AsmJitCompiler*>(m_engine->GetJITCompiler());
    m_cachedCompilerOwner = compiler;
    m_cachedCodeEpochPtr = (compiler != nullptr) ? compiler->GetCodeEpochPtr() : nullptr;
}
#endif

void ScriptContextPool::EnterShutdownMode() noexcept {
    m_rejectContextRequests = true;
    m_fastGateMask |= kGateReject;
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
#endif
}

void ScriptContextPool::ResetAfterEngineShutdown() noexcept {
    if (m_internalOwnsBudget) {
        g_tlsActivePool = m_internalPrevTlsPool;
        g_tlsActiveUserRuntime = m_internalPrevTlsRuntime;
        m_internalPrevTlsPool = nullptr;
        m_internalPrevTlsRuntime = nullptr;
    }
    m_engine = nullptr;
    m_callbacksInstalled = false;
    m_rejectContextRequests = false;
    m_activeBudget = nullptr;
    m_internalOwnsBudget = false;
    m_fastGateMask = (m_fastGateMask & ~(kGateReject | kGateBudgetActive | kGateDepthNonZero)) | kGateDetached;
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
#endif
}

void ScriptContextPool::DetachCallbacks() noexcept {
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
#endif
    if (m_engine != nullptr && m_callbacksInstalled) {
        m_engine->SetContextCallbacks(nullptr, nullptr, nullptr);
        m_callbacksInstalled = false;
    }
}

void ScriptContextPool::DrainAndRelease() noexcept {
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
#endif
    if (m_fastCtx != nullptr) {
        m_fastCtx->ClearLineCallback();
        m_fastCtx->Release();
        m_fastCtx = nullptr;
        ++m_stats.totalDestroyed;
    }
    for (asIScriptContext* ctx : m_pool) {
        if (ctx != nullptr) {
            ctx->ClearLineCallback();
            ctx->Release();
            ++m_stats.totalDestroyed;
        }
    }
    m_pool.clear();
    m_stats.pooledContexts = 0;
}

void ScriptContextPool::UpdateBudget(int budgetMs, std::uint64_t budgetSteps) noexcept {
    m_config.budgetMs = budgetMs >= 1 ? budgetMs : 1;
    m_config.budgetSteps = budgetSteps >= 100 ? budgetSteps : 100;
}

std::size_t ScriptContextPool::GetDepth() const noexcept {
    return m_depth;
}

std::size_t ScriptContextPool::GetMaxReentryDepth() const noexcept {
    return m_config.maxReentryDepth;
}

const PoolStats& ScriptContextPool::GetStats() const noexcept {
    return m_stats;
}

void ScriptContextPool::RecordFrameDispatch(std::uint64_t elapsedUs) noexcept {
    m_stats.lastFrameDispatchUs = elapsedUs;
    m_stats.totalFrameDispatchUs += elapsedUs;
    ++m_stats.frameCount;
    if (elapsedUs > m_stats.maxFrameDispatchUs) {
        m_stats.maxFrameDispatchUs = elapsedUs;
    }
    const auto clamped = static_cast<std::uint32_t>(
        elapsedUs > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max() : elapsedUs);
    m_frameSamples[m_frameSampleWrite] = clamped;
    m_frameSampleWrite = (m_frameSampleWrite + 1) % kProfileCapacity;
    if (m_frameSampleCount < kProfileCapacity) {
        ++m_frameSampleCount;
    }
}

void ScriptContextPool::RecordInvocationSample(std::uint64_t elapsedUs) noexcept {
    if (elapsedUs > m_stats.maxInvocationUs) {
        m_stats.maxInvocationUs = elapsedUs;
    }
    const auto clamped = static_cast<std::uint32_t>(
        elapsedUs > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max() : elapsedUs);
    m_invSamples[m_invSampleWrite] = clamped;
    m_invSampleWrite = (m_invSampleWrite + 1) % kProfileCapacity;
    if (m_invSampleCount < kProfileCapacity) {
        ++m_invSampleCount;
    }
}

void ScriptContextPool::RecordFrameDispatchNs(std::uint64_t elapsedNs) noexcept {
    m_frameSamplesNs[m_frameSampleNsWrite] = elapsedNs;
    m_frameSampleNsWrite = (m_frameSampleNsWrite + 1) % kProfileCapacity;
    if (m_frameSampleNsCount < kProfileCapacity) {
        ++m_frameSampleNsCount;
    }
}

void ScriptContextPool::RecordInvocationSampleNs(std::uint64_t elapsedNs) noexcept {
    m_invSamplesNs[m_invSampleNsWrite] = elapsedNs;
    m_invSampleNsWrite = (m_invSampleNsWrite + 1) % kProfileCapacity;
    if (m_invSampleNsCount < kProfileCapacity) {
        ++m_invSampleNsCount;
    }
}

namespace context_pool_detail {

ProfilePercentiles SummarizeRing(const std::array<std::uint32_t, 4096>& ring, std::size_t count) noexcept {
    ProfilePercentiles out;
    out.samples = count;
    if (count == 0) {
        return out;
    }
    std::array<std::uint32_t, 4096> sorted{};
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
        sorted[i] = ring[i];
        sum += ring[i];
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
    auto pick = [&](std::size_t pct) -> std::uint64_t {
        const std::size_t idx = ((count - 1) * pct) / 100;
        return sorted[idx];
    };
    out.avgUs = sum / count;
    out.p50Us = pick(50);
    out.p95Us = pick(95);
    out.p99Us = pick(99);
    out.maxUs = sorted[count - 1];
    return out;
}

ProfilePercentilesNs SummarizeRingNs(const std::array<std::uint64_t, 4096>& ring, std::size_t count) noexcept {
    ProfilePercentilesNs out;
    out.samples = count;
    if (count == 0) {
        return out;
    }
    std::array<std::uint64_t, 4096> sorted{};
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
        sorted[i] = ring[i];
        sum += ring[i];
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
    auto pick = [&](std::size_t pct) -> std::uint64_t {
        const std::size_t idx = ((count - 1) * pct) / 100;
        return sorted[idx];
    };
    out.avgNs = sum / count;
    out.p50Ns = pick(50);
    out.p95Ns = pick(95);
    out.p99Ns = pick(99);
    out.maxNs = sorted[count - 1];
    return out;
}

} // namespace context_pool_detail

ProfilePercentiles ScriptContextPool::ComputeFramePercentiles() const noexcept {
    return SummarizeRing(m_frameSamples, m_frameSampleCount);
}

ProfilePercentiles ScriptContextPool::ComputeInvocationPercentiles() const noexcept {
    return SummarizeRing(m_invSamples, m_invSampleCount);
}

ProfilePercentilesNs ScriptContextPool::ComputeFramePercentilesNs() const noexcept {
    return SummarizeRingNs(m_frameSamplesNs, m_frameSampleNsCount);
}

ProfilePercentilesNs ScriptContextPool::ComputeInvocationPercentilesNs() const noexcept {
    return SummarizeRingNs(m_invSamplesNs, m_invSampleNsCount);
}

void ScriptContextPool::ResetProfileSamples() noexcept {
    m_frameSampleWrite = 0;
    m_frameSampleCount = 0;
    m_invSampleWrite = 0;
    m_invSampleCount = 0;
    m_frameSampleNsWrite = 0;
    m_frameSampleNsCount = 0;
    m_invSampleNsWrite = 0;
    m_invSampleNsCount = 0;
    m_stats.maxInvocationUs = 0;
    m_stats.lastFrameDispatchUs = 0;
    m_stats.maxFrameDispatchUs = 0;
    m_stats.totalFrameDispatchUs = 0;
    m_stats.frameCount = 0;
    m_stats.gcRuns = 0;
    m_stats.totalGcUs = 0;
    m_stats.maxGcUs = 0;
}

std::string ScriptContextPool::FormatProfileReport(const char* prefix) const {
    const ProfilePercentiles f = ComputeFramePercentiles();
    const ProfilePercentiles inv = ComputeInvocationPercentiles();
    std::ostringstream oss;
    oss << prefix << " profile"
        << " frame_n=" << f.samples << " frame_avg_us=" << f.avgUs << " frame_p50_us=" << f.p50Us
        << " frame_p95_us=" << f.p95Us << " frame_p99_us=" << f.p99Us << " frame_max_us=" << f.maxUs
        << " inv_n=" << inv.samples << " inv_avg_us=" << inv.avgUs << " inv_p50_us=" << inv.p50Us
        << " inv_p95_us=" << inv.p95Us << " inv_p99_us=" << inv.p99Us << " inv_max_us=" << inv.maxUs
        << " gc_runs=" << m_stats.gcRuns << " gc_total_us=" << m_stats.totalGcUs << " gc_max_us=" << m_stats.maxGcUs
        << " ctx_peak=" << m_stats.peakActiveContexts << " exceptions=" << m_stats.exceptionCount
        << " timeouts=" << m_stats.timeoutCount;
    return oss.str();
}

std::string ScriptContextPool::FormatProfileReportNs(const char* prefix) const {
    const ProfilePercentilesNs f = ComputeFramePercentilesNs();
    const ProfilePercentilesNs inv = ComputeInvocationPercentilesNs();
    std::ostringstream oss;
    oss << prefix << " profile_ns"
        << " frame_n=" << f.samples << " frame_avg_ns=" << f.avgNs << " frame_p50_ns=" << f.p50Ns
        << " frame_p95_ns=" << f.p95Ns << " frame_p99_ns=" << f.p99Ns << " frame_max_ns=" << f.maxNs
        << " inv_n=" << inv.samples << " inv_avg_ns=" << inv.avgNs << " inv_p50_ns=" << inv.p50Ns
        << " inv_p95_ns=" << inv.p95Ns << " inv_p99_ns=" << inv.p99Ns << " inv_max_ns=" << inv.maxNs;
    return oss.str();
}

std::uint64_t ScriptContextPool::GetCurrentModuleId() const noexcept {
    return m_stackDepth == 0 ? 0 : m_moduleStack[m_stackDepth - 1];
}

bool ScriptContextPool::IsCurrentModuleLoading() const noexcept {
    return m_loadingOverrideDepth > 0 || (m_stackDepth > 0 && m_loadingStack[m_stackDepth - 1] != 0);
}

ExecutionResult ScriptContextPool::ExecuteFunction(asIScriptFunction& function, std::uint64_t moduleId, bool isLoading,
                                                   const std::function<void(asIScriptContext&)>& prepareArgs,
                                                   const std::function<void(asIScriptContext&)>& captureReturn) {
    ExecutionResult result;
    if (m_engine == nullptr) {
        result.status = ExecutionStatus::EngineError;
        result.diagnostic = "ScriptContextPool is not attached";
        return result;
    }

    if (m_depth >= m_config.maxReentryDepth || m_stackDepth >= kMaxInlineStack) {
        result.status = ExecutionStatus::DepthExceeded;
        result.asResult = asERROR;
        result.diagnostic = "Maximum script reentry depth exceeded (" + std::to_string(m_config.maxReentryDepth) + ")";
        if (m_host != nullptr) {
            m_host->LogError("[hl_as][depth] " + result.diagnostic);
        }
        return result;
    }

    FrameGuard guard(this, moduleId, isLoading);
    const auto invStart = std::chrono::steady_clock::now();

    asIScriptContext* ctx = BorrowRawContext(false);
    if (ctx == nullptr) {
        result.status = ExecutionStatus::PoolExhausted;
        result.asResult = asOUT_OF_MEMORY;
        result.diagnostic = "Failed to allocate AngelScript context";
        return result;
    }

    const std::uint64_t stepsBefore = m_activeBudget->stepsUsed;
    bool forceDestroy = false;

    const int prepRc = ctx->Prepare(&function);
    if (prepRc < 0) {
        result.status = ExecutionStatus::PrepareFailed;
        result.asResult = prepRc;
        result.diagnostic = "ctx->Prepare failed with code " + std::to_string(prepRc);
        ReturnRawContext(ctx, false);
        return result;
    }

    if (prepareArgs) {
        prepareArgs(*ctx);
    }

    const bool hadPriorTimeout = m_activeBudget->timedOut;
    const bool hadOpenMsg = m_scriptMsgOpen;
    const int execRc = ctx->Execute();
    result.asResult = execRc;
    result.stepsUsed = m_activeBudget->stepsUsed - stepsBefore;

    if (execRc == asEXECUTION_FINISHED) {
        result.status = ExecutionStatus::Ok;
        if (captureReturn) {
            captureReturn(*ctx);
        }
    } else if (execRc == asEXECUTION_ABORTED || (!hadPriorTimeout && m_activeBudget->timedOut)) {
        result.status = ExecutionStatus::Timeout;
        ++m_stats.timeoutCount;
        if (m_adaptiveFaultFn != nullptr) {
            m_adaptiveFaultFn(m_adaptiveFaultUserData, &function);
        }
        const char* reason = m_activeBudget->deadlineExceeded ? "wall-clock deadline" : "step budget";
        std::ostringstream oss;
        oss << "TIMEOUT (" << reason << ", steps=" << m_activeBudget->stepsUsed << ", limit_ms=" << m_config.budgetMs
            << ", limit_steps=" << m_config.budgetSteps << ") in "
            << (function.GetName() != nullptr ? function.GetName() : "<unknown>");
        if (m_activeBudget->timedOut) {
            const char* sec = nullptr;
            int col = 0;
            const int row = ctx->GetLineNumber(0, &col, &sec);
            if (sec != nullptr || row > 0) {
                oss << " at " << (sec != nullptr ? sec : "<unknown>") << ":" << row << ":" << col;
            }
        }
        result.diagnostic = oss.str();
        forceDestroy = true;
    } else if (execRc == asEXECUTION_EXCEPTION) {
        result.status = ExecutionStatus::Exception;
        ++m_stats.exceptionCount;
        if (m_adaptiveFaultFn != nullptr) {
            m_adaptiveFaultFn(m_adaptiveFaultUserData, &function);
        }
        result.diagnostic = "EXCEPTION " + FormatExceptionDiagnostic(*ctx);
        forceDestroy = false;
    } else if (execRc == asEXECUTION_SUSPENDED) {
        result.status = ExecutionStatus::Timeout;
        ++m_stats.timeoutCount;
        result.diagnostic = "TIMEOUT (unexpected suspend aborted)";
        ctx->Abort();
        forceDestroy = true;
    } else {
        result.status = ExecutionStatus::EngineError;
        result.diagnostic = "Unexpected execution status " + std::to_string(execRc);
        forceDestroy = true;
    }

    if (m_scriptMsgOpen && !hadOpenMsg && m_host != nullptr) {
        if (result.status == ExecutionStatus::Ok) {
            m_host->LogWarning("[hl_as][net] Script returned without MESSAGE_END; auto-closing message");
        }
        m_scriptMsgOpen = false;
        m_host->MessageAbort();
    }
    ReturnRawContext(ctx, forceDestroy);

    const auto invNs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - invStart).count());
    RecordInvocationSampleNs(invNs);
    RecordInvocationSample(invNs / 1000u);

    return result;
}

ExecutionStatus ScriptContextPool::ExecuteFastCall(asIScriptFunction& function, asIScriptObject* obj,
                                                   std::uint64_t moduleId, const void* fastArgs, std::size_t argCount,
                                                   void* fastRet,
                                                   const std::function<void(asIScriptContext&)>& prepareFallback,
                                                   const std::function<void(asIScriptContext&)>& captureFallback) {
    if ((m_fastGateMask & (kGateDetached | kGateReject)) != 0) {
        return ExecutionStatus::EngineError;
    }
    if (m_depth >= m_config.maxReentryDepth || m_stackDepth >= kMaxInlineStack) {
        return ExecutionStatus::DepthExceeded;
    }
#ifdef HL_ENABLE_JIT
    if ((m_fastGateMask & kThinBlockedMask) == 0 && argCount <= 4) {
        const auto* fArgs = static_cast<const jit::FastJitArg*>(fastArgs);
        auto* fRet = static_cast<jit::FastJitReturn*>(fastRet);
        const jit::FastJitRetKind retKind = (fRet != nullptr) ? fRet->kind : jit::FastJitRetKind::Void;
        const void* ot = (obj != nullptr) ? obj->GetObjectType() : nullptr;
        const std::size_t setIdx = FastCacheSetIndex(&function, ot);
        auto& set = m_fastCallCache[setIdx];
        auto matchesSig = [&](const jit::PreparedFastCall& p) noexcept {
            if (!p.valid || p.argCount != argCount || p.retKind != retKind) {
                return false;
            }
            for (std::size_t i = 0; i < argCount; ++i) {
                if (fArgs == nullptr || p.argKinds[i] != fArgs[i].kind) {
                    return false;
                }
            }
            return true;
        };
        const std::uint64_t curEpoch =
            (m_cachedCodeEpochPtr != nullptr) ? m_cachedCodeEpochPtr->load(std::memory_order_acquire) : 0u;
        FastCacheSlot* hitSlot = nullptr;
        if (m_cachedCompilerOwner != nullptr && m_cachedCodeEpochPtr != nullptr) {
            for (auto& way : set) {
                if (way.func == &function && way.objType == ot && matchesSig(way.prepared) &&
                    way.prepared.compilerOwner == m_cachedCompilerOwner && way.prepared.codeEpoch == curEpoch) {
                    hitSlot = &way;
                    break;
                }
            }
        }
        if (hitSlot != nullptr) {
            FastCacheSlot& slot = *hitSlot;
            const auto& p = slot.prepared;
            if (p.thinVoidFn != nullptr && argCount == 0 && retKind == jit::FastJitRetKind::Void &&
                (!p.hasObj ||
                 (obj != nullptr && (p.expectedObjType == nullptr || obj->GetObjectType() == p.expectedObjType)))) {
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 0u, 0u,
                                     jit::JitFallbackReason::None, jit::JitExecRoute::ThinVoid, snap.allowedIsa);
#endif
                p.thinVoidFn(obj);
                return ExecutionStatus::Ok;
            }
            if (p.thinCallFn != nullptr && argCount <= 2 &&
                (!p.hasObj ||
                 (obj != nullptr && (p.expectedObjType == nullptr || obj->GetObjectType() == p.expectedObjType)))) {
                std::uint32_t a0 = 0;
                std::uint32_t a1 = 0;
                if (argCount >= 1) {
                    a0 = static_cast<std::uint32_t>(fArgs[0].raw & 0xFFFFFFFFu);
                    if (p.argIsBool[0]) {
                        a0 &= 1u;
                    }
                }
                if (argCount >= 2) {
                    a1 = static_cast<std::uint32_t>(fArgs[1].raw & 0xFFFFFFFFu);
                    if (p.argIsBool[1]) {
                        a1 &= 1u;
                    }
                }
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 0u, 0u,
                                     jit::JitFallbackReason::None, jit::JitExecRoute::ThinCall, snap.allowedIsa);
#endif
                const std::uint32_t retBits = p.thinCallFn(obj, a0, a1);
                if (fRet != nullptr) {
                    fRet->raw = (p.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                }
                return ExecutionStatus::Ok;
            }
            if (p.thinGuardedFn != nullptr && argCount <= 2 &&
                (!p.hasObj ||
                 (obj != nullptr && (p.expectedObjType == nullptr || obj->GetObjectType() == p.expectedObjType)))) {
                std::uint32_t a0 = 0;
                std::uint32_t a1 = 0;
                if (argCount >= 1) {
                    a0 = static_cast<std::uint32_t>(fArgs[0].raw & 0xFFFFFFFFu);
                    if (p.argIsBool[0]) {
                        a0 &= 1u;
                    }
                }
                if (argCount >= 2) {
                    a1 = static_cast<std::uint32_t>(fArgs[1].raw & 0xFFFFFFFFu);
                    if (p.argIsBool[1]) {
                        a1 &= 1u;
                    }
                }
                std::uint32_t retBits = 0;
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                if (p.thinGuardedFn(obj, a0, a1, &retBits) == 0u) {
                    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 1u, 0u,
                                         jit::JitFallbackReason::None, jit::JitExecRoute::ThinGuarded, snap.allowedIsa);
#endif
                    if (fRet != nullptr) {
                        fRet->raw = (p.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                    }
                    return ExecutionStatus::Ok;
                }
                compiler->RecordThinMiss();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                {
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::FallbackBail, p.func, snap.codeGeneration, 1u, 0u,
                                         jit::JitFallbackReason::ThinGuardedBail, jit::JitExecRoute::ThinGuarded,
                                         snap.allowedIsa);
                }
#endif
                const ExecutionStatus pst = ExecutePreparedFastCall(slot.prepared, obj, moduleId, fArgs, fRet, false);
                if (pst != ExecutionStatus::EngineError) {
                    return pst;
                }
                slot.func = nullptr;
                slot.objType = nullptr;
                slot.prepared.Clear();
            } else if (p.thinArrayFn != nullptr && argCount == 1 && !p.hasObj && obj == nullptr && fArgs != nullptr &&
                       fArgs[0].kind == jit::FastJitArgKind::Ptr) {
                std::uint32_t retBits = 0;
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                void* arrObj = reinterpret_cast<void*>(static_cast<std::uintptr_t>(fArgs[0].raw));
                if (p.thinArrayFn(arrObj, &retBits) == 0u) {
                    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 2u, 0u,
                                         jit::JitFallbackReason::None, jit::JitExecRoute::ThinArray,
                                         snap.emittedThinArrayIsa);
#endif
                    if (fRet != nullptr) {
                        fRet->raw = (p.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                    }
                    return ExecutionStatus::Ok;
                }
                compiler->RecordThinMiss();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                {
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::FallbackBail, p.func, snap.codeGeneration, 2u, 0u,
                                         jit::JitFallbackReason::ThinArrayBail, jit::JitExecRoute::ThinArray,
                                         snap.emittedThinArrayIsa);
                }
#endif
            } else {
                const ExecutionStatus pst = ExecutePreparedFastCall(slot.prepared, obj, moduleId, fArgs, fRet);
                if (pst != ExecutionStatus::EngineError) {
                    return pst;
                }
                slot.func = nullptr;
                slot.objType = nullptr;
                slot.prepared.Clear();
            }
        } else {
            if (m_cachedCompilerOwner == nullptr) {
                RefreshCompilerCache();
            }
            jit::FastJitArgKind kinds[4] = {jit::FastJitArgKind::I32, jit::FastJitArgKind::I32,
                                            jit::FastJitArgKind::I32, jit::FastJitArgKind::I32};
            bool okKinds = true;
            for (std::size_t i = 0; i < argCount; ++i) {
                if (fArgs == nullptr) {
                    okKinds = false;
                    break;
                }
                kinds[i] = fArgs[i].kind;
            }
            jit::PreparedFastCall np;
            if (okKinds && jit::PrepareFastJitCall(&function, kinds, argCount, retKind, np, obj)) {
                FastCacheSlot* dst = nullptr;
                for (auto& way : set) {
                    if (way.func == nullptr || !way.prepared.valid ||
                        way.prepared.compilerOwner != np.compilerOwner ||
                        way.prepared.codeEpoch != np.codeEpoch) {
                        dst = &way;
                        break;
                    }
                }
                if (dst == nullptr) {
                    const std::uint8_t vic = m_fastCallVictim[setIdx] & static_cast<std::uint8_t>(kFastCacheWays - 1);
                    m_fastCallVictim[setIdx] = static_cast<std::uint8_t>((vic + 1u) & (kFastCacheWays - 1));
                    dst = &set[vic];
                }
                dst->func = &function;
                dst->objType = ot;
                dst->prepared = np;
                const ExecutionStatus pst = ExecutePreparedFastCall(dst->prepared, obj, moduleId, fArgs, fRet);
                if (pst != ExecutionStatus::EngineError) {
                    return pst;
                }
                dst->func = nullptr;
                dst->objType = nullptr;
                dst->prepared.Clear();
            }
        }
    }
#endif

    FrameGuard guard(this, moduleId, false);
    (void)fastArgs;
    (void)argCount;
    (void)fastRet;
    asIScriptContext* ctx = BorrowRawContext(false);
    if (ctx == nullptr) {
        return ExecutionStatus::PoolExhausted;
    }

    if (ctx->Prepare(&function) < 0) {
        ReturnRawContext(ctx, false);
        return ExecutionStatus::PrepareFailed;
    }
    if (obj != nullptr && ctx->SetObject(obj) < 0) {
        ReturnRawContext(ctx, false);
        return ExecutionStatus::PrepareFailed;
    }
    if (prepareFallback) {
        prepareFallback(*ctx);
    }

    const bool hadPriorTimeout = m_activeBudget->timedOut;
    const bool hadOpenMsg = m_scriptMsgOpen;
    const int execRc = ctx->Execute();

    ExecutionStatus status = ExecutionStatus::Ok;
    bool forceDestroy = false;
    if (execRc == asEXECUTION_FINISHED) {
        status = ExecutionStatus::Ok;
        if (captureFallback) {
            captureFallback(*ctx);
        }
    } else if (execRc == asEXECUTION_ABORTED || (!hadPriorTimeout && m_activeBudget->timedOut)) {
        status = ExecutionStatus::Timeout;
        ++m_stats.timeoutCount;
        if (m_adaptiveFaultFn != nullptr) {
            m_adaptiveFaultFn(m_adaptiveFaultUserData, &function);
        }
        forceDestroy = true;
    } else if (execRc == asEXECUTION_EXCEPTION) {
        status = ExecutionStatus::Exception;
        ++m_stats.exceptionCount;
        if (m_adaptiveFaultFn != nullptr) {
            m_adaptiveFaultFn(m_adaptiveFaultUserData, &function);
        }
    } else if (execRc == asEXECUTION_SUSPENDED) {
        status = ExecutionStatus::Timeout;
        ++m_stats.timeoutCount;
        ctx->Abort();
        forceDestroy = true;
    } else {
        status = ExecutionStatus::EngineError;
        forceDestroy = true;
    }

    if (m_scriptMsgOpen && !hadOpenMsg && m_host != nullptr) {
        if (status == ExecutionStatus::Ok) {
            m_host->LogWarning("[hl_as][net] Script returned without MESSAGE_END; auto-closing message");
        }
        SetScriptMessageOpen(false);
        m_host->MessageAbort();
    }
    ReturnRawContext(ctx, forceDestroy);
    return status;
}

#ifdef HL_ENABLE_JIT
ExecutionStatus ScriptContextPool::ExecutePreparedFastCall(const jit::PreparedFastCall& prepared, asIScriptObject* obj,
                                                           std::uint64_t moduleId, const jit::FastJitArg* fastArgs,
                                                           jit::FastJitReturn* fastRet, bool allowThinGuarded) {
    if ((m_fastGateMask & (kGateDetached | kGateReject)) != 0) {
        return ExecutionStatus::EngineError;
    }
    if (m_depth >= m_config.maxReentryDepth || m_stackDepth >= kMaxInlineStack) {
        return ExecutionStatus::DepthExceeded;
    }
    if ((m_fastGateMask & kThinBlockedMask) == 0) {
        if (prepared.thinVoidFn != nullptr) {
            if (m_cachedCompilerOwner != nullptr && prepared.compilerOwner == m_cachedCompilerOwner &&
                m_cachedCodeEpochPtr != nullptr &&
                m_cachedCodeEpochPtr->load(std::memory_order_acquire) == prepared.codeEpoch &&
                (!prepared.hasObj || (obj != nullptr && (prepared.expectedObjType == nullptr ||
                                                         obj->GetObjectType() == prepared.expectedObjType)))) {
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 0u, 0u,
                                     jit::JitFallbackReason::None, jit::JitExecRoute::ThinVoid, snap.allowedIsa);
#endif
                prepared.thinVoidFn(obj);
                return ExecutionStatus::Ok;
            }
            if (jit::ExecuteThinVoidCall(m_engine, prepared, obj)) {
                return ExecutionStatus::Ok;
            }
        } else if (prepared.thinCallFn != nullptr) {
            if (m_cachedCompilerOwner != nullptr && prepared.compilerOwner == m_cachedCompilerOwner &&
                m_cachedCodeEpochPtr != nullptr &&
                m_cachedCodeEpochPtr->load(std::memory_order_acquire) == prepared.codeEpoch &&
                (prepared.argCount == 0 || fastArgs != nullptr) &&
                (!prepared.hasObj || (obj != nullptr && (prepared.expectedObjType == nullptr ||
                                                         obj->GetObjectType() == prepared.expectedObjType)))) {
                std::uint32_t a0 = 0;
                std::uint32_t a1 = 0;
                if (prepared.argCount >= 1) {
                    a0 = static_cast<std::uint32_t>(fastArgs[0].raw & 0xFFFFFFFFu);
                    if (prepared.argIsBool[0]) {
                        a0 &= 1u;
                    }
                }
                if (prepared.argCount >= 2) {
                    a1 = static_cast<std::uint32_t>(fastArgs[1].raw & 0xFFFFFFFFu);
                    if (prepared.argIsBool[1]) {
                        a1 &= 1u;
                    }
                }
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 0u, 0u,
                                     jit::JitFallbackReason::None, jit::JitExecRoute::ThinCall, snap.allowedIsa);
#endif
                const std::uint32_t retBits = prepared.thinCallFn(obj, a0, a1);
                if (fastRet != nullptr) {
                    fastRet->raw = (prepared.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                }
                return ExecutionStatus::Ok;
            }
            if (jit::ExecuteThinTypedCall(m_engine, prepared, obj, fastArgs, fastRet)) {
                return ExecutionStatus::Ok;
            }
        } else if (allowThinGuarded && prepared.thinGuardedFn != nullptr) {
            if (m_cachedCompilerOwner != nullptr && prepared.compilerOwner == m_cachedCompilerOwner &&
                m_cachedCodeEpochPtr != nullptr &&
                m_cachedCodeEpochPtr->load(std::memory_order_acquire) == prepared.codeEpoch &&
                (prepared.argCount == 0 || fastArgs != nullptr) &&
                (!prepared.hasObj || (obj != nullptr && (prepared.expectedObjType == nullptr ||
                                                         obj->GetObjectType() == prepared.expectedObjType)))) {
                std::uint32_t a0 = 0;
                std::uint32_t a1 = 0;
                if (prepared.argCount >= 1) {
                    a0 = static_cast<std::uint32_t>(fastArgs[0].raw & 0xFFFFFFFFu);
                    if (prepared.argIsBool[0]) {
                        a0 &= 1u;
                    }
                }
                if (prepared.argCount >= 2) {
                    a1 = static_cast<std::uint32_t>(fastArgs[1].raw & 0xFFFFFFFFu);
                    if (prepared.argIsBool[1]) {
                        a1 &= 1u;
                    }
                }
                std::uint32_t retBits = 0;
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                if (prepared.thinGuardedFn(obj, a0, a1, &retBits) == 0u) {
                    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 1u, 0u,
                                         jit::JitFallbackReason::None, jit::JitExecRoute::ThinGuarded, snap.allowedIsa);
#endif
                    if (fastRet != nullptr) {
                        fastRet->raw = (prepared.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                    }
                    return ExecutionStatus::Ok;
                }
                compiler->RecordThinMiss();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                {
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::FallbackBail, prepared.func, snap.codeGeneration, 1u,
                                         0u, jit::JitFallbackReason::ThinGuardedBail, jit::JitExecRoute::ThinGuarded,
                                         snap.allowedIsa);
                }
#endif
            }
        } else if (allowThinGuarded && prepared.thinArrayFn != nullptr && prepared.argCount == 1 && !prepared.hasObj &&
                   obj == nullptr && fastArgs != nullptr && fastArgs[0].kind == jit::FastJitArgKind::Ptr) {
            if (m_cachedCompilerOwner != nullptr && prepared.compilerOwner == m_cachedCompilerOwner &&
                m_cachedCodeEpochPtr != nullptr &&
                m_cachedCodeEpochPtr->load(std::memory_order_acquire) == prepared.codeEpoch) {
                std::uint32_t retBits = 0;
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                void* arrObj = reinterpret_cast<void*>(static_cast<std::uintptr_t>(fastArgs[0].raw));
                if (prepared.thinArrayFn(arrObj, &retBits) == 0u) {
                    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 2u, 0u,
                                         jit::JitFallbackReason::None, jit::JitExecRoute::ThinArray,
                                         snap.emittedThinArrayIsa);
#endif
                    if (fastRet != nullptr) {
                        fastRet->raw = (prepared.retKind == jit::FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
                    }
                    return ExecutionStatus::Ok;
                }
                compiler->RecordThinMiss();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                {
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::FallbackBail, prepared.func, snap.codeGeneration, 2u,
                                         0u, jit::JitFallbackReason::ThinArrayBail, jit::JitExecRoute::ThinArray,
                                         snap.emittedThinArrayIsa);
                }
#endif
            }
        }
    }
    if (m_fastJitEnabled && m_depth == 0 && !m_scriptMsgOpen) {
        if (m_fastCtx == nullptr) {
            m_fastCtx = m_engine->CreateContext();
            if (m_fastCtx != nullptr) {
                if (m_fastCtx->SetLineCallback(asFUNCTION(LineCallbackTrampoline), this, asCALL_CDECL) < 0) {
                    m_fastCtx->Release();
                    m_fastCtx = nullptr;
                } else {
                    ++m_stats.totalCreated;
                }
            }
        }
        if (m_fastCtx != nullptr) {
            if (prepared.isLeafPure && prepared.isLoopFree && m_activeBudget == nullptr) {
                const int fastRc =
                    jit::ExecutePreparedFastJitCall(m_fastCtx, prepared, obj, fastArgs, fastRet, m_fastSuspendPoll);
                if (fastRc >= 0) {
                    if (fastRc == 0) {
                        return ExecutionStatus::Ok;
                    }
                    if (fastRc == 1) {
                        ++m_stats.exceptionCount;
                        if (m_adaptiveFaultFn != nullptr) {
                            m_adaptiveFaultFn(m_adaptiveFaultUserData,
                                              prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
                        }
                        return ExecutionStatus::Exception;
                    }
                    ++m_stats.timeoutCount;
                    if (m_adaptiveFaultFn != nullptr) {
                        m_adaptiveFaultFn(m_adaptiveFaultUserData,
                                          prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
                    }
                    return ExecutionStatus::Timeout;
                }
                return ExecutionStatus::EngineError;
            }
            FrameGuard guard(this, moduleId, false);
            const int fastRc =
                jit::ExecutePreparedFastJitCall(m_fastCtx, prepared, obj, fastArgs, fastRet, m_fastSuspendPoll);
            if (fastRc >= 0) {
                if (m_scriptMsgOpen && m_host != nullptr) {
                    if (fastRc == 0) {
                        m_host->LogWarning("[hl_as][net] Script returned without MESSAGE_END; auto-closing message");
                    }
                    SetScriptMessageOpen(false);
                    m_host->MessageAbort();
                }
                if (fastRc == 0) {
                    if (m_activeBudget != nullptr && m_activeBudget->timedOut) {
                        ++m_stats.timeoutCount;
                        if (m_adaptiveFaultFn != nullptr) {
                            m_adaptiveFaultFn(m_adaptiveFaultUserData,
                                              prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
                        }
                        return ExecutionStatus::Timeout;
                    }
                    return ExecutionStatus::Ok;
                }
                if (fastRc == 1) {
                    ++m_stats.exceptionCount;
                    if (m_adaptiveFaultFn != nullptr) {
                        m_adaptiveFaultFn(m_adaptiveFaultUserData,
                                          prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
                    }
                    return ExecutionStatus::Exception;
                }
                ++m_stats.timeoutCount;
                if (m_adaptiveFaultFn != nullptr) {
                    m_adaptiveFaultFn(m_adaptiveFaultUserData,
                                      prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
                }
                return ExecutionStatus::Timeout;
            }
        }
    }
    return ExecutionStatus::EngineError;
}
#endif

ExecutionStatus ScriptContextPool::ExecuteVoidNoArgFast(asIScriptFunction& function, asIScriptObject* obj,
                                                        std::uint64_t moduleId) {
#ifdef HL_ENABLE_JIT
    if ((m_fastGateMask & kThinBlockedMask) == 0) {
        const void* ot = (obj != nullptr) ? obj->GetObjectType() : nullptr;
        const std::size_t setIdx = FastCacheSetIndex(&function, ot);
        auto& set = m_voidFastCache[setIdx];
        const std::uint64_t curEpoch =
            (m_cachedCodeEpochPtr != nullptr) ? m_cachedCodeEpochPtr->load(std::memory_order_acquire) : 0u;
        FastCacheSlot* hitSlot = nullptr;
        if (m_cachedCompilerOwner != nullptr && m_cachedCodeEpochPtr != nullptr) {
            for (auto& way : set) {
                if (way.func == &function && way.objType == ot && way.prepared.valid &&
                    way.prepared.compilerOwner == m_cachedCompilerOwner && way.prepared.codeEpoch == curEpoch) {
                    hitSlot = &way;
                    break;
                }
            }
        }
        if (hitSlot != nullptr) {
            FastCacheSlot& slot = *hitSlot;
            const auto& p = slot.prepared;
            if (p.thinVoidFn != nullptr &&
                (!p.hasObj ||
                 (obj != nullptr && (p.expectedObjType == nullptr || obj->GetObjectType() == p.expectedObjType)))) {
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 0u, 0u,
                                     jit::JitFallbackReason::None, jit::JitExecRoute::ThinVoid, snap.allowedIsa);
#endif
                p.thinVoidFn(obj);
                return ExecutionStatus::Ok;
            }
            if (p.thinGuardedFn != nullptr &&
                (!p.hasObj ||
                 (obj != nullptr && (p.expectedObjType == nullptr || obj->GetObjectType() == p.expectedObjType)))) {
                std::uint32_t retBits = 0;
                auto* compiler = static_cast<jit::AsmJitCompiler*>(m_cachedCompilerOwner);
                if (p.thinGuardedFn(obj, 0u, 0u, &retBits) == 0u) {
                    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::ThinEntry, p.func, snap.codeGeneration, 1u, 0u,
                                         jit::JitFallbackReason::None, jit::JitExecRoute::ThinGuarded, snap.allowedIsa);
#endif
                    return ExecutionStatus::Ok;
                }
                compiler->RecordThinMiss();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                {
                    const jit::FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(p.func);
                    jit::RecordExecEvent(jit::JitExecEventKind::FallbackBail, p.func, snap.codeGeneration, 1u, 0u,
                                         jit::JitFallbackReason::ThinGuardedBail, jit::JitExecRoute::ThinGuarded,
                                         snap.allowedIsa);
                }
#endif
                const ExecutionStatus st =
                    ExecutePreparedFastCall(slot.prepared, obj, moduleId, nullptr, nullptr, false);
                if (st != ExecutionStatus::EngineError) {
                    return st;
                }
                slot.func = nullptr;
                slot.objType = nullptr;
                slot.prepared.Clear();
            } else {
                const ExecutionStatus st = ExecutePreparedFastCall(slot.prepared, obj, moduleId, nullptr, nullptr);
                if (st != ExecutionStatus::EngineError) {
                    return st;
                }
                slot.func = nullptr;
                slot.objType = nullptr;
                slot.prepared.Clear();
            }
        }
        if (m_cachedCompilerOwner == nullptr) {
            RefreshCompilerCache();
        }
        jit::PreparedFastCall np;
        if (jit::PrepareFastJitCall(&function, nullptr, 0, jit::FastJitRetKind::Void, np, obj)) {
            FastCacheSlot* dst = nullptr;
            for (auto& way : set) {
                if (way.func == nullptr || !way.prepared.valid ||
                    way.prepared.compilerOwner != np.compilerOwner ||
                    way.prepared.codeEpoch != np.codeEpoch) {
                    dst = &way;
                    break;
                }
            }
            if (dst == nullptr) {
                const std::uint8_t vic = m_voidFastVictim[setIdx] & static_cast<std::uint8_t>(kFastCacheWays - 1);
                m_voidFastVictim[setIdx] = static_cast<std::uint8_t>((vic + 1u) & (kFastCacheWays - 1));
                dst = &set[vic];
            }
            dst->func = &function;
            dst->objType = ot;
            dst->prepared = np;
            const ExecutionStatus st = ExecutePreparedFastCall(dst->prepared, obj, moduleId, nullptr, nullptr);
            if (st != ExecutionStatus::EngineError) {
                return st;
            }
            dst->func = nullptr;
            dst->objType = nullptr;
            dst->prepared.Clear();
        }
    }
#endif
    return ExecuteFastCall(function, obj, moduleId, nullptr, 0, nullptr);
}

#if defined(HL_ENABLE_JIT) && defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
std::size_t ScriptContextPool::CountStaleFastCacheEntriesForTest() const noexcept {
    const std::uint64_t curEpoch =
        (m_cachedCodeEpochPtr != nullptr) ? m_cachedCodeEpochPtr->load(std::memory_order_acquire) : 0u;
    std::size_t stale = 0;
    for (const auto& set : m_fastCallCache) {
        for (const auto& way : set) {
            if (way.func != nullptr && way.prepared.valid &&
                (way.prepared.compilerOwner != m_cachedCompilerOwner || way.prepared.codeEpoch != curEpoch)) {
                ++stale;
            }
        }
    }
    for (const auto& set : m_voidFastCache) {
        for (const auto& way : set) {
            if (way.func != nullptr && way.prepared.valid &&
                (way.prepared.compilerOwner != m_cachedCompilerOwner || way.prepared.codeEpoch != curEpoch)) {
                ++stale;
            }
        }
    }
    return stale;
}
#endif

ExecutionResult ScriptContextPool::ResetGlobalVars(asIScriptModule& module, std::uint64_t moduleId, bool isLoading) {
    ExecutionResult result;
    if (m_engine == nullptr) {
        result.status = ExecutionStatus::EngineError;
        result.diagnostic = "ScriptContextPool is not attached";
        return result;
    }

    FrameGuard guard(this, moduleId, isLoading);
    asIScriptContext* ctx = BorrowRawContext(false);
    if (ctx == nullptr) {
        result.status = ExecutionStatus::PoolExhausted;
        result.asResult = asOUT_OF_MEMORY;
        result.diagnostic = "Failed to allocate context for ResetGlobalVars";
        return result;
    }

    const std::uint64_t stepsBefore = m_activeBudget->stepsUsed;
    const bool hadOpenMsg = m_scriptMsgOpen;
    const int rc = module.ResetGlobalVars(ctx);
    result.asResult = rc;
    result.stepsUsed = m_activeBudget->stepsUsed - stepsBefore;

    if (m_scriptMsgOpen && !hadOpenMsg && m_host != nullptr) {
        m_scriptMsgOpen = false;
        m_host->MessageAbort();
    }

    if (m_activeBudget->timedOut) {
        result.status = ExecutionStatus::Timeout;
        ++m_stats.timeoutCount;
        const char* reason = m_activeBudget->deadlineExceeded ? "wall-clock deadline" : "step budget";
        result.diagnostic = std::string("TIMEOUT during global initialization (") + reason + ")";
        ReturnRawContext(ctx, true);
        return result;
    }

    if (rc < 0) {
        result.status = ExecutionStatus::Exception;
        ++m_stats.exceptionCount;
        result.diagnostic = "EXCEPTION during global initialization: " + FormatExceptionDiagnostic(*ctx);
        ReturnRawContext(ctx, true);
        return result;
    }

    result.status = ExecutionStatus::Ok;
    ReturnRawContext(ctx, false);
    return result;
}

std::uint32_t ScriptContextPool::RunBoundedGC(std::uint32_t maxPasses) {
    if (m_engine == nullptr) {
        return 0;
    }

    TlsPoolGuard tlsGuard(this, m_userRuntime);
    bool ownsBudget = false;
    if (m_activeBudget == nullptr) {
        ownsBudget = true;
        ActiveBudgetState& b = m_ownedBudget;
        b.stepsRemaining = m_config.budgetSteps;
        b.stepsUsed = 0;
        b.clockCheckTick = 0;
        b.timedOut = false;
        b.deadlineExceeded = false;
        b.stepLimitExceeded = false;
        b.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.budgetMs);
        b.deadlineInitialized = true;
        m_activeBudget = &b;
        m_fastGateMask |= kGateBudgetActive;
    }

    const auto gcStart = std::chrono::steady_clock::now();
    asUINT currentSize = 0;
    for (std::uint32_t i = 0; i < maxPasses; ++i) {
        m_engine->GarbageCollect(asGC_FULL_CYCLE);
        m_engine->GetGCStatistics(&currentSize);
        if (currentSize == 0 || m_activeBudget->timedOut) {
            break;
        }
    }
    const auto gcUs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - gcStart).count());
    ++m_stats.gcRuns;
    m_stats.totalGcUs += gcUs;
    if (gcUs > m_stats.maxGcUs) {
        m_stats.maxGcUs = gcUs;
    }

    if (ownsBudget) {
        if (m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][gc] TIMEOUT while running bounded garbage collection");
        }
        m_activeBudget = nullptr;
        m_fastGateMask &= ~kGateBudgetActive;
    }
    return static_cast<std::uint32_t>(currentSize);
}

void ScriptContextPool::DiscardModuleBounded(const std::string& moduleName) {
    if (m_engine == nullptr || moduleName.empty()) {
        return;
    }
#ifdef HL_ENABLE_JIT
    ClearFastCaches();
#endif

    TlsPoolGuard tlsGuard(this, m_userRuntime);
    bool ownsBudget = false;
    if (m_activeBudget == nullptr) {
        ownsBudget = true;
        ActiveBudgetState& b = m_ownedBudget;
        b.stepsRemaining = m_config.budgetSteps;
        b.stepsUsed = 0;
        b.clockCheckTick = 0;
        b.timedOut = false;
        b.deadlineExceeded = false;
        b.stepLimitExceeded = false;
        b.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.budgetMs);
        b.deadlineInitialized = true;
        m_activeBudget = &b;
        m_fastGateMask |= kGateBudgetActive;
    }

    m_engine->DiscardModule(moduleName.c_str());

    if (ownsBudget) {
        if (m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][discard] TIMEOUT while discarding module " + moduleName);
        }
        m_activeBudget = nullptr;
        m_fastGateMask &= ~kGateBudgetActive;
    }
}

std::string ScriptContextPool::FormatExceptionDiagnostic(asIScriptContext& ctx) {
    std::ostringstream oss;
    const char* exc = ctx.GetExceptionString();
    oss << (exc != nullptr ? exc : "unknown exception");
    const asIScriptFunction* func = ctx.GetExceptionFunction();
    const char* sec = nullptr;
    int col = 0;
    const int row = ctx.GetExceptionLineNumber(&col, &sec);
    if (func != nullptr) {
        oss << " in " << (func->GetDeclaration() != nullptr ? func->GetDeclaration() : func->GetName());
    }
    if (sec != nullptr || row > 0) {
        oss << " at " << (sec != nullptr ? sec : "<unknown>") << ":" << row << ":" << col;
    }
    return oss.str();
}

asIScriptContext* ScriptContextPool::RequestContextTrampoline(asIScriptEngine*, void* param) {
    auto* self = static_cast<ScriptContextPool*>(param);
    if (self == nullptr || self->m_rejectContextRequests) {
        return nullptr;
    }
    return self->BorrowRawContext(true);
}

void ScriptContextPool::ReturnContextTrampoline(asIScriptEngine*, asIScriptContext* ctx, void* param) {
    auto* self = static_cast<ScriptContextPool*>(param);
    if (self != nullptr && ctx != nullptr) {
        self->ReturnRawContext(ctx, false);
    }
}

void ScriptContextPool::LineCallbackTrampoline(asIScriptContext* ctx, void* param) {
    auto* self = static_cast<ScriptContextPool*>(param);
    if (self != nullptr && ctx != nullptr) {
        self->OnLineCallback(ctx);
    }
}

asIScriptContext* ScriptContextPool::BorrowRawContext(bool isInternal) {
    if (m_engine == nullptr) {
        return nullptr;
    }

    asIScriptContext* ctx = nullptr;
    if (!m_pool.empty()) {
        ctx = m_pool.back();
        m_pool.pop_back();
        m_stats.pooledContexts = m_pool.size();
    } else {
        ctx = m_engine->CreateContext();
        if (ctx == nullptr) {
            return nullptr;
        }
        if (ctx->SetLineCallback(asFUNCTION(LineCallbackTrampoline), this, asCALL_CDECL) < 0) {
            ctx->Release();
            return nullptr;
        }
        ++m_stats.totalCreated;
    }

    ++m_stats.activeContexts;
    if (m_stats.activeContexts > m_stats.peakActiveContexts) {
        m_stats.peakActiveContexts = m_stats.activeContexts;
    }
    if (isInternal) {
        ++m_stats.internalContextBorrows;
        EnsureBudgetForActiveContext(ctx, true);
    }
    return ctx;
}

void ScriptContextPool::ReturnRawContext(asIScriptContext* ctx, bool forceDestroy) noexcept {
    if (ctx == nullptr) {
        return;
    }

    const bool wasAborted = (ctx->GetState() == asEXECUTION_ABORTED);
    ctx->Unprepare();

    if (m_stats.activeContexts > 0) {
        --m_stats.activeContexts;
    }

    if (!forceDestroy && !wasAborted && m_pool.size() < m_config.maxPooled && ctx->GetState() != asEXECUTION_ACTIVE) {
        m_pool.push_back(ctx);
        m_stats.pooledContexts = m_pool.size();
    } else {
        ctx->ClearLineCallback();
        ctx->Release();
        ++m_stats.totalDestroyed;
    }

    if (m_internalOwnsBudget && m_depth == 0 && m_stats.activeContexts == 0) {
        if (m_activeBudget != nullptr && m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][internal] TIMEOUT in internal context callback");
        }
        g_tlsActivePool = m_internalPrevTlsPool;
        g_tlsActiveUserRuntime = m_internalPrevTlsRuntime;
        m_internalPrevTlsPool = nullptr;
        m_internalPrevTlsRuntime = nullptr;
        m_activeBudget = nullptr;
        m_internalOwnsBudget = false;
        m_fastGateMask &= ~kGateBudgetActive;
    }
}

void ScriptContextPool::EnsureBudgetForActiveContext(asIScriptContext*, bool) noexcept {
    if (m_activeBudget == nullptr) {
        ActiveBudgetState& b = m_ownedBudget;
        b.stepsRemaining = m_config.budgetSteps;
        b.stepsUsed = 0;
        b.clockCheckTick = 0;
        b.timedOut = false;
        b.deadlineExceeded = false;
        b.stepLimitExceeded = false;
        b.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.budgetMs);
        b.deadlineInitialized = true;
        m_internalPrevTlsPool = g_tlsActivePool;
        m_internalPrevTlsRuntime = g_tlsActiveUserRuntime;
        g_tlsActivePool = this;
        g_tlsActiveUserRuntime = m_userRuntime;
        m_activeBudget = &b;
        m_internalOwnsBudget = true;
        m_fastGateMask |= kGateBudgetActive;
    }
}

void* ScriptContextPool::GetActiveUserRuntime() noexcept {
    return g_tlsActiveUserRuntime;
}

void ScriptContextPool::JitPollStepsTrampoline(asIScriptContext* ctx, asDWORD steps) noexcept {
    if (ctx == nullptr) {
        return;
    }
    if (ScriptContextPool* pool = g_tlsActivePool) {
        pool->OnJitPollSteps(ctx, steps);
    }
}

void ScriptContextPool::OnJitPollSteps(asIScriptContext* ctx, asDWORD steps) noexcept {
    ActiveBudgetState* b = m_activeBudget;
    if (b == nullptr) {
        return;
    }
    if (b->timedOut) {
        ctx->Abort();
        return;
    }
    if (steps == 0u) {
        return;
    }
    const std::uint64_t weight = static_cast<std::uint64_t>(steps);
    b->stepsUsed += weight;
    if (b->stepsRemaining <= weight) {
        b->stepsRemaining = 0;
        b->timedOut = true;
        b->stepLimitExceeded = true;
        ctx->Abort();
        return;
    }
    b->stepsRemaining -= weight;
    if (!b->deadlineInitialized) {
        b->deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.budgetMs);
        b->deadlineInitialized = true;
    } else if ((++b->clockCheckTick & 7u) == 0u) {
        if (std::chrono::steady_clock::now() >= b->deadline) {
            b->timedOut = true;
            b->deadlineExceeded = true;
            ctx->Abort();
        }
    }
}

void ScriptContextPool::OnLineCallback(asIScriptContext* ctx) noexcept {
    ActiveBudgetState* b = m_activeBudget;
    if (b == nullptr) {
        return;
    }
    if (b->timedOut) {
        ctx->Abort();
        return;
    }
    ++b->stepsUsed;
    if (b->stepsRemaining == 0) {
        b->timedOut = true;
        b->stepLimitExceeded = true;
        ctx->Abort();
        return;
    }
    --b->stepsRemaining;
    if ((++b->clockCheckTick & 15u) == 0u) {
        const auto now = std::chrono::steady_clock::now();
        if (!b->deadlineInitialized) {
            b->deadline = now + std::chrono::milliseconds(m_config.budgetMs);
            b->deadlineInitialized = true;
        } else if (now >= b->deadline) {
            b->timedOut = true;
            b->deadlineExceeded = true;
            ctx->Abort();
        }
    }
}

} // namespace hl::scripting

#include "scripting/runtime/ScriptContextPool.h"

#include <sstream>

#include "scripting/runtime/IGoldSrcHost.h"

namespace hl::scripting {

struct ScriptContextPool::FrameGuard {
    ScriptContextPool* pool = nullptr;
    bool ownsBudget = false;
    std::uint64_t savedModuleId = 0;

    FrameGuard(ScriptContextPool* p, std::uint64_t moduleId, bool isLoading) noexcept
        : pool(p) {
        if (pool->m_activeBudget == nullptr) {
            ownsBudget = true;
            ActiveBudgetState& b = pool->m_ownedBudget;
            b.stepsRemaining = pool->m_config.budgetSteps;
            b.stepsUsed = 0;
            b.clockCheckTick = 0;
            b.timedOut = false;
            b.deadlineExceeded = false;
            b.stepLimitExceeded = false;
            b.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(pool->m_config.budgetMs);
            pool->m_activeBudget = &b;
        }
        pool->m_moduleStack.push_back(moduleId);
        pool->m_loadingStack.push_back(isLoading);
        ++pool->m_depth;
    }

    ~FrameGuard() noexcept {
        --pool->m_depth;
        if (!pool->m_loadingStack.empty()) {
            pool->m_loadingStack.pop_back();
        }
        if (!pool->m_moduleStack.empty()) {
            pool->m_moduleStack.pop_back();
        }
        if (ownsBudget) {
            pool->m_activeBudget = nullptr;
        }
    }
};

ScriptContextPool::~ScriptContextPool() {
    DetachCallbacks();
    DrainAndRelease();
}

bool ScriptContextPool::Attach(asIScriptEngine& engine, IGoldSrcHost& host, const BudgetConfig& config, std::string& outError) {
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

    rc = m_engine->SetContextCallbacks(
        RequestContextTrampoline,
        ReturnContextTrampoline,
        this);
    if (rc < 0) {
        outError = "SetContextCallbacks failed: " + std::to_string(rc);
        return false;
    }
    m_callbacksInstalled = true;
    return true;
}

void ScriptContextPool::EnterShutdownMode() noexcept {
    m_rejectContextRequests = true;
}

void ScriptContextPool::ResetAfterEngineShutdown() noexcept {
    m_engine = nullptr;
    m_callbacksInstalled = false;
    m_rejectContextRequests = false;
    m_activeBudget = nullptr;
    m_internalOwnsBudget = false;
}

void ScriptContextPool::DetachCallbacks() noexcept {
    if (m_engine != nullptr && m_callbacksInstalled) {
        m_engine->SetContextCallbacks(nullptr, nullptr, nullptr);
        m_callbacksInstalled = false;
    }
}

void ScriptContextPool::DrainAndRelease() noexcept {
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
}

std::uint64_t ScriptContextPool::GetCurrentModuleId() const noexcept {
    return m_moduleStack.empty() ? 0 : m_moduleStack.back();
}

bool ScriptContextPool::IsCurrentModuleLoading() const noexcept {
    return m_loadingOverrideDepth > 0 || (!m_loadingStack.empty() && m_loadingStack.back());
}

ExecutionResult ScriptContextPool::ExecuteFunction(
    asIScriptFunction& function,
    std::uint64_t moduleId,
    bool isLoading,
    const std::function<void(asIScriptContext&)>& prepareArgs,
    const std::function<void(asIScriptContext&)>& captureReturn) {
    ExecutionResult result;
    if (m_engine == nullptr) {
        result.status = ExecutionStatus::EngineError;
        result.diagnostic = "ScriptContextPool is not attached";
        return result;
    }

    if (m_depth >= m_config.maxReentryDepth) {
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

    const int lineRc = ctx->SetLineCallback(asFUNCTION(LineCallbackTrampoline), this, asCALL_CDECL);
    if (lineRc < 0) {
        result.status = ExecutionStatus::EngineError;
        result.asResult = lineRc;
        result.diagnostic = "ctx->SetLineCallback failed with code " + std::to_string(lineRc);
        ReturnRawContext(ctx, true);
        return result;
    }

    const bool hadPriorTimeout = m_activeBudget->timedOut;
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
        const char* reason = m_activeBudget->deadlineExceeded ? "wall-clock deadline" : "step budget";
        std::ostringstream oss;
        oss << "TIMEOUT (" << reason << ", steps=" << m_activeBudget->stepsUsed
            << ", limit_ms=" << m_config.budgetMs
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

    ReturnRawContext(ctx, forceDestroy);

    const auto invUs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - invStart).count());
    if (invUs > m_stats.maxInvocationUs) {
        m_stats.maxInvocationUs = invUs;
    }

    return result;
}

ExecutionResult ScriptContextPool::ResetGlobalVars(
    asIScriptModule& module,
    std::uint64_t moduleId,
    bool isLoading) {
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

    const int lineRc = ctx->SetLineCallback(asFUNCTION(LineCallbackTrampoline), this, asCALL_CDECL);
    if (lineRc < 0) {
        result.status = ExecutionStatus::EngineError;
        result.asResult = lineRc;
        result.diagnostic = "SetLineCallback failed for ResetGlobalVars: " + std::to_string(lineRc);
        ReturnRawContext(ctx, true);
        return result;
    }

    const std::uint64_t stepsBefore = m_activeBudget->stepsUsed;
    const int rc = module.ResetGlobalVars(ctx);
    result.asResult = rc;
    result.stepsUsed = m_activeBudget->stepsUsed - stepsBefore;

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
        m_activeBudget = &b;
    }

    asUINT currentSize = 0;
    for (std::uint32_t i = 0; i < maxPasses; ++i) {
        m_engine->GarbageCollect(asGC_FULL_CYCLE);
        m_engine->GetGCStatistics(&currentSize);
        if (currentSize == 0 || m_activeBudget->timedOut) {
            break;
        }
    }

    if (ownsBudget) {
        if (m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][gc] TIMEOUT while running bounded garbage collection");
        }
        m_activeBudget = nullptr;
    }
    return static_cast<std::uint32_t>(currentSize);
}

void ScriptContextPool::DiscardModuleBounded(const std::string& moduleName) {
    if (m_engine == nullptr || moduleName.empty()) {
        return;
    }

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
        m_activeBudget = &b;
    }

    m_engine->DiscardModule(moduleName.c_str());

    if (ownsBudget) {
        if (m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][discard] TIMEOUT while discarding module " + moduleName);
        }
        m_activeBudget = nullptr;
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
    ctx->ClearLineCallback();
    ctx->Unprepare();

    if (m_stats.activeContexts > 0) {
        --m_stats.activeContexts;
    }

    if (!forceDestroy && !wasAborted && m_pool.size() < m_config.maxPooled && ctx->GetState() != asEXECUTION_ACTIVE) {
        m_pool.push_back(ctx);
        m_stats.pooledContexts = m_pool.size();
    } else {
        ctx->Release();
        ++m_stats.totalDestroyed;
    }

    if (m_internalOwnsBudget && m_depth == 0 && m_stats.activeContexts == 0) {
        if (m_activeBudget != nullptr && m_activeBudget->timedOut && m_host != nullptr) {
            ++m_stats.timeoutCount;
            m_host->LogWarning("[hl_as][internal] TIMEOUT in internal context callback");
        }
        m_activeBudget = nullptr;
        m_internalOwnsBudget = false;
    }
}

void ScriptContextPool::EnsureBudgetForActiveContext(asIScriptContext* ctx, bool) noexcept {
    if (m_activeBudget == nullptr) {
        ActiveBudgetState& b = m_ownedBudget;
        b.stepsRemaining = m_config.budgetSteps;
        b.stepsUsed = 0;
        b.clockCheckTick = 0;
        b.timedOut = false;
        b.deadlineExceeded = false;
        b.stepLimitExceeded = false;
        b.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.budgetMs);
        m_activeBudget = &b;
        m_internalOwnsBudget = true;
    }
    ctx->SetLineCallback(asFUNCTION(LineCallbackTrampoline), this, asCALL_CDECL);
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
    if ((++b->clockCheckTick & 63u) == 0u) {
        if (std::chrono::steady_clock::now() >= b->deadline) {
            b->timedOut = true;
            b->deadlineExceeded = true;
            ctx->Abort();
        }
    }
}

}

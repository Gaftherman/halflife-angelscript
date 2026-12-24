#include "scripting/runtime/ScriptDispatchRegistry.h"

#include <sstream>

#include "scripting/runtime/IGoldSrcHost.h"
#include "scripting/runtime/ScriptContextPool.h"
#include "scripting/runtime/ScriptModuleManager.h"

namespace hl::scripting {

TakeDamageContext::TakeDamageContext(DispatchFrameState* frame, DispatchStats* stats) noexcept
    : m_frame(frame), m_stats(stats), m_invocationId(frame != nullptr ? frame->invocationId : 0) {}

void TakeDamageContext::AddRef() noexcept {
    m_refCount.fetch_add(1, std::memory_order_relaxed);
}

void TakeDamageContext::Release() noexcept {
    if (m_refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete this;
    }
}

void TakeDamageContext::Expire() noexcept {
    m_expired = true;
    m_frame = nullptr;
}

bool TakeDamageContext::IsExpired() const noexcept {
    return m_expired || m_frame == nullptr;
}

bool TakeDamageContext::HasCalledOriginal() const noexcept {
    if (IsExpired()) {
        return false;
    }
    return m_frame->origState != OriginalCallState::NotCalled;
}

int TakeDamageContext::CallOriginal(float damage, int bitsDamageType) {
    if (IsExpired() || m_frame->invocationId != m_invocationId) {
        if (m_stats != nullptr) {
            ++m_stats->expiredContextCalls;
        }
        return 0;
    }
    if (m_frame->origState == OriginalCallState::Completed) {
        if (m_stats != nullptr) {
            ++m_stats->duplicateOrigBlocked;
        }
        return m_frame->originalResult;
    }
    if (m_frame->origState == OriginalCallState::InProgress) {
        if (m_stats != nullptr) {
            ++m_stats->reentryBlocked;
        }
        return 0;
    }
    if (m_frame->origFn == nullptr) {
        return 0;
    }

    m_frame->origState = OriginalCallState::InProgress;
    if (m_stats != nullptr) {
        ++m_stats->originalCalls;
    }
    const int rc = m_frame->origFn(
        m_frame->selfPtr,
        m_frame->inflictorPtr,
        m_frame->attackerPtr,
        damage,
        bitsDamageType);
    m_frame->originalResult = rc;
    m_frame->origState = OriginalCallState::Completed;
    return rc;
}

EntityHandle TakeDamageContext::GetSelf() const noexcept {
    return IsExpired() ? EntityHandle::Invalid() : m_frame->selfHandle;
}

EntityHandle TakeDamageContext::GetInflictor() const noexcept {
    return IsExpired() ? EntityHandle::Invalid() : m_frame->inflictorHandle;
}

EntityHandle TakeDamageContext::GetAttacker() const noexcept {
    return IsExpired() ? EntityHandle::Invalid() : m_frame->attackerHandle;
}

float TakeDamageContext::GetDamage() const noexcept {
    return IsExpired() ? 0.0f : m_frame->damage;
}

int TakeDamageContext::GetBitsDamageType() const noexcept {
    return IsExpired() ? 0 : m_frame->bitsDamageType;
}

void PendingDispatchOverride::Clear() noexcept {
    for (DispatchOverrideEntry& e : entries) {
        if (e.func != nullptr) {
            e.func->Release();
            e.func = nullptr;
        }
    }
    entries.clear();
}

ScriptDispatchRegistry::~ScriptDispatchRegistry() {
    ClearAll();
}

void ScriptDispatchRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingDispatchOverride pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void ScriptDispatchRegistry::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            it->Clear();
            m_staging.erase(it);
            return;
        }
    }
}

void ScriptDispatchRegistry::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    if (replaceModuleId != 0) {
        RemoveModule(replaceModuleId);
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        for (DispatchOverrideEntry& entry : it->entries) {
            if (!entry.removed && entry.func != nullptr) {
                bool conflict = false;
                for (const DispatchOverrideEntry& existing : m_overrides) {
                    if (!existing.removed &&
                        existing.moduleId != stagingModuleId &&
                        existing.moduleId != replaceModuleId) {
                        conflict = true;
                        break;
                    }
                }
                if (conflict) {
                    entry.func->Release();
                    entry.func = nullptr;
                    continue;
                }
                for (DispatchOverrideEntry& existing : m_overrides) {
                    if (!existing.removed) {
                        existing.removed = true;
                    }
                }
                m_overrides.push_back(entry);
                entry.func = nullptr;
            }
        }
        it->Clear();
        m_staging.erase(it);
        break;
    }

    if (m_activeFrames.empty()) {
        Compact();
    }
}

bool ScriptDispatchRegistry::RegisterZombieTakeDamage(std::uint64_t moduleId, bool isLoading, asIScriptFunction* func) {
    if (moduleId == 0 || func == nullptr) {
        return false;
    }

    std::vector<DispatchOverrideEntry>* list = &m_overrides;
    std::uint64_t allowedOwnerId = moduleId;
    if (isLoading) {
        PendingDispatchOverride* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        allowedOwnerId = st->replaceModuleId;
        list = &st->entries;
    }

    for (const DispatchOverrideEntry& existing : m_overrides) {
        if (!existing.removed && existing.moduleId != moduleId && existing.moduleId != allowedOwnerId) {
            return false;
        }
    }

    for (DispatchOverrideEntry& existing : *list) {
        if (!existing.removed && existing.moduleId == moduleId) {
            if (existing.func != func) {
                func->AddRef();
                existing.func->Release();
                existing.func = func;
            }
            return true;
        }
    }

    func->AddRef();
    DispatchOverrideEntry entry;
    entry.moduleId = moduleId;
    entry.func = func;
    entry.removed = false;
    list->push_back(entry);
    return true;
}

bool ScriptDispatchRegistry::UnregisterZombieTakeDamage(std::uint64_t moduleId, bool isLoading) {
    if (moduleId == 0) {
        return false;
    }
    std::vector<DispatchOverrideEntry>* list = &m_overrides;
    if (isLoading) {
        PendingDispatchOverride* st = FindStaging(moduleId);
        if (st == nullptr) {
            return false;
        }
        list = &st->entries;
    }

    bool found = false;
    for (DispatchOverrideEntry& entry : *list) {
        if (!entry.removed && entry.moduleId == moduleId) {
            entry.removed = true;
            found = true;
        }
    }
    if (found && !isLoading && m_activeFrames.empty()) {
        Compact();
    }
    return found;
}

void ScriptDispatchRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);
    for (DispatchOverrideEntry& entry : m_overrides) {
        if (entry.moduleId == moduleId) {
            entry.removed = true;
        }
    }
    if (m_activeFrames.empty()) {
        Compact();
    }
}

void ScriptDispatchRegistry::ClearAll() noexcept {
    for (PendingDispatchOverride& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    for (DispatchOverrideEntry& entry : m_overrides) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    m_overrides.clear();
}

int ScriptDispatchRegistry::DispatchZombieTakeDamage(
    ScriptContextPool& pool,
    ScriptModuleManager& modules,
    IGoldSrcHost& host,
    int edictIndex,
    EntityHandle selfHandle,
    EntityHandle inflictorHandle,
    EntityHandle attackerHandle,
    float damage,
    int bitsDamageType,
    ZombieTakeDamageOrigFn origFn,
    void* selfPtr,
    void* inflictorPtr,
    void* attackerPtr) {
    ++m_stats.events;

    DispatchOverrideEntry active{};
    for (auto it = m_overrides.rbegin(); it != m_overrides.rend(); ++it) {
        if (!it->removed && it->func != nullptr) {
            active = *it;
            break;
        }
    }

    if (active.func == nullptr || !modules.IsModuleCallable(active.moduleId)) {
        ++m_stats.originalCalls;
        return origFn != nullptr ? origFn(selfPtr, inflictorPtr, attackerPtr, damage, bitsDamageType) : 0;
    }

    if (DispatchFrameState* existing = FindActiveFrame(edictIndex)) {
        ++m_stats.reentryBlocked;
        if (existing->origState == OriginalCallState::Completed) {
            return existing->originalResult;
        }
        return 0;
    }

    DispatchFrameState frame;
    frame.edictIndex = edictIndex;
    frame.invocationId = m_nextInvocationId++;
    frame.origState = OriginalCallState::NotCalled;
    frame.originalResult = 0;
    frame.origFn = origFn;
    frame.selfPtr = selfPtr;
    frame.inflictorPtr = inflictorPtr;
    frame.attackerPtr = attackerPtr;
    frame.selfHandle = selfHandle;
    frame.inflictorHandle = inflictorHandle;
    frame.attackerHandle = attackerHandle;
    frame.damage = damage;
    frame.bitsDamageType = bitsDamageType;

    auto* ctxObj = new TakeDamageContext(&frame, &m_stats);
    active.func->AddRef();
    m_activeFrames.push_back(&frame);
    modules.EnterModuleInvocation(active.moduleId);
    ++m_stats.overrideCalls;

    int scriptReturn = 0;
    ExecutionResult res = pool.ExecuteFunction(
        *active.func,
        active.moduleId,
        false,
        [ctxObj](asIScriptContext& ctx) {
            ctx.SetArgObject(0, ctxObj);
        },
        [&scriptReturn](asIScriptContext& ctx) {
            scriptReturn = static_cast<int>(ctx.GetReturnDWord());
        });

    modules.ExitModuleInvocation(active.moduleId);
    ctxObj->Expire();
    ctxObj->Release();
    active.func->Release();

    auto popFrame = [&]() {
        for (auto it = m_activeFrames.rbegin(); it != m_activeFrames.rend(); ++it) {
            if (*it == &frame) {
                m_activeFrames.erase(std::next(it).base());
                break;
            }
        }
    };

    if (res.status == ExecutionStatus::Ok) {
        popFrame();
        if (m_activeFrames.empty()) {
            Compact();
        }
        modules.FlushPendingUnloads();
        return scriptReturn;
    }

    if (res.status == ExecutionStatus::Timeout) {
        ++m_stats.timeouts;
    } else if (res.status == ExecutionStatus::Exception) {
        ++m_stats.exceptions;
    }
    host.LogError("[hl_as][dispatch:CZombie.TakeDamage] " + res.diagnostic);

    int outRc = 0;
    if (frame.origState == OriginalCallState::Completed) {
        outRc = frame.originalResult;
    } else if (frame.origState == OriginalCallState::InProgress) {
        outRc = 0;
    } else {
        frame.origState = OriginalCallState::InProgress;
        ++m_stats.fallbackCalls;
        ++m_stats.originalCalls;
        const int fallbackRc = origFn != nullptr ? origFn(selfPtr, inflictorPtr, attackerPtr, damage, bitsDamageType) : 0;
        frame.originalResult = fallbackRc;
        frame.origState = OriginalCallState::Completed;
        outRc = fallbackRc;
    }

    popFrame();
    if (m_activeFrames.empty()) {
        Compact();
    }
    modules.FlushPendingUnloads();
    return outRc;
}

bool ScriptDispatchRegistry::HasActiveOverride() const noexcept {
    for (const DispatchOverrideEntry& entry : m_overrides) {
        if (!entry.removed && entry.func != nullptr) {
            return true;
        }
    }
    return false;
}

std::size_t ScriptDispatchRegistry::GetDispatchDepth() const noexcept {
    return m_activeFrames.size();
}

const DispatchStats& ScriptDispatchRegistry::GetStats() const noexcept {
    return m_stats;
}

void ScriptDispatchRegistry::ResetStats() noexcept {
    m_stats = DispatchStats{};
}

std::string ScriptDispatchRegistry::FormatStatus() const {
    std::ostringstream oss;
    oss << "[hl_as] dispatch"
        << " active=" << (HasActiveOverride() ? 1 : 0)
        << " events=" << m_stats.events
        << " override_calls=" << m_stats.overrideCalls
        << " original_calls=" << m_stats.originalCalls
        << " fallback_calls=" << m_stats.fallbackCalls
        << " duplicate_orig_blocked=" << m_stats.duplicateOrigBlocked
        << " reentry_blocked=" << m_stats.reentryBlocked
        << " expired_context_calls=" << m_stats.expiredContextCalls
        << " exceptions=" << m_stats.exceptions
        << " timeouts=" << m_stats.timeouts;
    return oss.str();
}

PendingDispatchOverride* ScriptDispatchRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingDispatchOverride& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

void ScriptDispatchRegistry::Compact() noexcept {
    auto writeIt = m_overrides.begin();
    for (auto it = m_overrides.begin(); it != m_overrides.end(); ++it) {
        if (it->removed) {
            if (it->func != nullptr) {
                it->func->Release();
                it->func = nullptr;
            }
        } else {
            if (writeIt != it) {
                *writeIt = *it;
            }
            ++writeIt;
        }
    }
    m_overrides.erase(writeIt, m_overrides.end());
}

DispatchFrameState* ScriptDispatchRegistry::FindActiveFrame(int edictIndex) noexcept {
    for (DispatchFrameState* frame : m_activeFrames) {
        if (frame != nullptr && frame->edictIndex == edictIndex) {
            return frame;
        }
    }
    return nullptr;
}

}

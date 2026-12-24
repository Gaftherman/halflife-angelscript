#include "scripting/hl1/ScriptDispatchRegistry.h"

#include <algorithm>
#include <sstream>

#include "scripting/core/HookTable.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptModuleManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptEntityRegistry.h"
#include "scripting/hl1/ScriptRuntime.h"

namespace hl::scripting {

void ScriptDispatchRegistry::RetainEntry(DispatchOverrideEntry& e) noexcept {
    if (e.overrideType != nullptr)
        e.overrideType->AddRef();
    if (e.factory != nullptr)
        e.factory->AddRef();
    if (e.method != nullptr)
        e.method->AddRef();
}

void ScriptDispatchRegistry::ReleaseEntry(DispatchOverrideEntry& e) noexcept {
    if (e.method != nullptr) {
        e.method->Release();
        e.method = nullptr;
    }
    if (e.factory != nullptr) {
        e.factory->Release();
        e.factory = nullptr;
    }
    if (e.overrideType != nullptr) {
        e.overrideType->Release();
        e.overrideType = nullptr;
    }
}

void PendingDispatchOverride::Clear() noexcept {
    for (DispatchOverrideEntry& e : entries) {
        if (e.method != nullptr) {
            e.method->Release();
            e.method = nullptr;
        }
        if (e.factory != nullptr) {
            e.factory->Release();
            e.factory = nullptr;
        }
        if (e.overrideType != nullptr) {
            e.overrideType->Release();
            e.overrideType = nullptr;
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
            if (entry.removed || entry.method == nullptr) {
                continue;
            }
            bool conflict = false;
            for (const DispatchOverrideEntry& existing : m_overrides) {
                if (!existing.removed && existing.name == entry.name && existing.moduleId != stagingModuleId &&
                    existing.moduleId != replaceModuleId) {
                    conflict = true;
                    break;
                }
            }
            if (conflict) {
                ReleaseEntry(entry);
                continue;
            }
            for (DispatchOverrideEntry& existing : m_overrides) {
                if (!existing.removed && existing.name == entry.name) {
                    existing.removed = true;
                }
            }
            m_overrides.push_back(std::move(entry));
            entry.overrideType = nullptr;
            entry.factory = nullptr;
            entry.method = nullptr;
        }
        it->Clear();
        m_staging.erase(it);
        break;
    }

    if (m_activeFrames.empty()) {
        Compact();
    } else {
        RebuildNameIndex();
    }
}

bool ScriptDispatchRegistry::RegisterClassOverride(std::uint64_t moduleId, bool isLoading,
                                                   const std::string& targetHookId, const std::string& name,
                                                   int priority, asITypeInfo* overrideType, asIScriptFunction* factory,
                                                   asIScriptFunction* method, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || targetHookId.empty() || name.empty() || overrideType == nullptr || factory == nullptr ||
        method == nullptr) {
        outError = "Invalid override registration";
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
        if (!existing.removed && existing.name == name && existing.moduleId != moduleId &&
            existing.moduleId != allowedOwnerId) {
            outError = "Override name collision across active modules: '" + name + "'";
            return false;
        }
    }

    for (const DispatchOverrideEntry& existing : *list) {
        if (!existing.removed && existing.name == name) {
            outError = "Duplicate override name in module: '" + name + "'";
            return false;
        }
    }

    DispatchOverrideEntry entry;
    entry.moduleId = moduleId;
    entry.targetHookId = targetHookId;
    entry.name = name;
    entry.priority = priority;
    entry.enabled = true;
    entry.overrideType = overrideType;
    entry.factory = factory;
    entry.method = method;
    entry.order = m_nextOrder++;
    entry.removed = false;
    RetainEntry(entry);
    list->push_back(std::move(entry));

    if (!isLoading) {
        RebuildNameIndex();
    }
    return true;
}

bool ScriptDispatchRegistry::Exists(const std::string& name) const noexcept {
    auto it = m_nameIndex.find(name);
    return it != m_nameIndex.end() && it->second < m_overrides.size() && !m_overrides[it->second].removed;
}

bool ScriptDispatchRegistry::SetEnabled(const std::string& name, bool enabled) noexcept {
    auto it = m_nameIndex.find(name);
    if (it == m_nameIndex.end() || it->second >= m_overrides.size() || m_overrides[it->second].removed) {
        return false;
    }
    m_overrides[it->second].enabled = enabled;
    RebuildSortedChain();
    return true;
}

bool ScriptDispatchRegistry::Unregister(const std::string& name) noexcept {
    auto it = m_nameIndex.find(name);
    if (it == m_nameIndex.end() || it->second >= m_overrides.size() || m_overrides[it->second].removed) {
        return false;
    }
    m_overrides[it->second].removed = true;
    if (m_activeFrames.empty()) {
        Compact();
    } else {
        RebuildNameIndex();
    }
    return true;
}

bool ScriptDispatchRegistry::HasOverride(const std::string& targetHookId) const noexcept {
    for (const DispatchOverrideEntry& entry : m_overrides) {
        if (!entry.removed && entry.enabled && entry.method != nullptr && entry.targetHookId == targetHookId) {
            return true;
        }
    }
    return false;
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
    } else {
        RebuildNameIndex();
    }
}

void ScriptDispatchRegistry::ClearAll() noexcept {
    for (PendingDispatchOverride& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    m_cachedChains.clear();
    for (DispatchOverrideEntry& entry : m_overrides) {
        ReleaseEntry(entry);
    }
    m_overrides.clear();
    m_nameIndex.clear();
    for (ScriptEntVars* ev : m_evPool) {
        ev->Release();
    }
    m_evPool.clear();
    for (const auto& kv : m_hookSlotIds) {
        HookTable::SetActive(kv.second, false);
    }
}

void ScriptDispatchRegistry::SetTargetHookSlot(const std::string& targetHookId, int slotId) noexcept {
    m_hookSlotIds[targetHookId] = slotId;
    RebuildSortedChain();
}

int ScriptDispatchRegistry::GetTargetHookSlot(const std::string& targetHookId) const noexcept {
    auto it = m_hookSlotIds.find(targetHookId);
    return it != m_hookSlotIds.end() ? it->second : -1;
}

ScriptEntVars* ScriptDispatchRegistry::AcquireEntVars(ScriptRuntime* runtime, EntityHandle handle) {
    if (!m_evPool.empty()) {
        ScriptEntVars* ev = m_evPool.back();
        m_evPool.pop_back();
        ev->ResetForPool(runtime, handle);
        return ev;
    }
    return new ScriptEntVars(runtime, handle);
}

void ScriptDispatchRegistry::RecycleEntVars(ScriptEntVars* ev) noexcept {
    if (ev == nullptr) {
        return;
    }
    if (ev->HasUniqueRef() && m_evPool.size() < 32) {
        ev->ResetForPool(nullptr, EntityHandle{});
        m_evPool.push_back(ev);
        return;
    }
    ev->Release();
}

int ScriptDispatchRegistry::InvokeRawOriginal(DispatchFrameState& frame, float damage, int bitsDamageType) {
    if (frame.origState == OriginalCallState::Completed) {
        ++m_stats.duplicateOrigBlocked;
        return frame.originalResult;
    }
    if (frame.origState == OriginalCallState::InProgress) {
        ++m_stats.reentryBlocked;
        return 0;
    }
    if (frame.origFn == nullptr) {
        return 0;
    }
    frame.origState = OriginalCallState::InProgress;
    ++m_stats.originalCalls;
    const int rc = frame.origFn(frame.selfPtr, frame.inflictorPtr, frame.attackerPtr, damage, bitsDamageType);
    frame.originalResult = rc;
    frame.origState = OriginalCallState::Completed;
    return rc;
}

int ScriptDispatchRegistry::InvokeChainStep(DispatchFrameState& frame, std::size_t stepIdx, ScriptEntVars* inflictor,
                                            ScriptEntVars* attacker, float damage, int bitsDamageType) {
    const auto& chain = frame.sharedChain ? *frame.sharedChain : frame.chain;
    if (stepIdx >= chain.size()) {
        return InvokeRawOriginal(frame, damage, bitsDamageType);
    }
    const DispatchOverrideEntry& entry = chain[stepIdx];
    ScriptRuntime* rt = frame.runtime;
    if (rt == nullptr || !rt->GetModuleManager().IsModuleCallable(entry.moduleId)) {
        return InvokeChainStep(frame, stepIdx + 1, inflictor, attacker, damage, bitsDamageType);
    }

    asIScriptObject* receiver = rt->GetEntityRegistry().FindOrCreateOverrideReceiver(
        *rt, entry.moduleId, entry.overrideType, entry.factory, frame.selfHandle);
    if (receiver == nullptr) {
        ++m_stats.fallbackCalls;
        return InvokeRawOriginal(frame, damage, bitsDamageType);
    }

    frame.nextChainIndex = stepIdx + 1;
    rt->GetModuleManager().EnterModuleInvocation(entry.moduleId);
    ++m_stats.overrideCalls;

    int scriptReturn = 0;
    ExecutionResult res = rt->GetContextPool().ExecuteFunction(
        *entry.method, entry.moduleId, false,
        [receiver, inflictor, attacker, damage, bitsDamageType](asIScriptContext& ctx) {
            ctx.SetObject(receiver);
            ctx.SetArgObject(0, inflictor);
            ctx.SetArgObject(1, attacker);
            ctx.SetArgFloat(2, damage);
            ctx.SetArgDWord(3, static_cast<asDWORD>(bitsDamageType));
        },
        [&scriptReturn](asIScriptContext& ctx) { scriptReturn = static_cast<int>(ctx.GetReturnDWord()); });

    rt->GetModuleManager().ExitModuleInvocation(entry.moduleId);
    receiver->Release();

    if (res.status == ExecutionStatus::Ok) {
        return scriptReturn;
    }

    if (res.status == ExecutionStatus::Timeout) {
        ++m_stats.timeouts;
    } else if (res.status == ExecutionStatus::Exception) {
        ++m_stats.exceptions;
    }
    rt->GetHost().LogError("[hl_as][dispatch:CZombie.TakeDamage:" + entry.name + "] " + res.diagnostic);

    if (frame.origState == OriginalCallState::Completed) {
        return frame.originalResult;
    }
    if (frame.origState == OriginalCallState::InProgress) {
        return 0;
    }
    ++m_stats.fallbackCalls;
    return InvokeRawOriginal(frame, damage, bitsDamageType);
}

int ScriptDispatchRegistry::DispatchZombieTakeDamage(ScriptRuntime& runtime, int edictIndex, EntityHandle selfHandle,
                                                     EntityHandle inflictorHandle, EntityHandle attackerHandle,
                                                     float damage, int bitsDamageType, ZombieTakeDamageOrigFn origFn,
                                                     void* selfPtr, void* inflictorPtr, void* attackerPtr) {
    ++m_stats.events;

    auto chainIt = m_cachedChains.find("CZombie::TakeDamage");
    auto snapshot = (chainIt != m_cachedChains.end()) ? chainIt->second : nullptr;
    if (!snapshot || snapshot->empty()) {
        ++m_stats.originalCalls;
        return origFn != nullptr ? origFn(selfPtr, inflictorPtr, attackerPtr, damage, bitsDamageType) : 0;
    }

    if (DispatchFrameState* existing = FindActiveFrame(edictIndex)) {
        ++m_stats.reentryBlocked;
        return existing->origState == OriginalCallState::Completed ? existing->originalResult : 0;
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
    frame.runtime = &runtime;
    frame.inflictorObj = AcquireEntVars(&runtime, inflictorHandle);
    frame.attackerObj = AcquireEntVars(&runtime, attackerHandle);
    frame.sharedChain = std::move(snapshot);
    frame.nextChainIndex = 0;

    m_activeFrames.push_back(&frame);
    const int rc = InvokeChainStep(frame, 0, frame.inflictorObj, frame.attackerObj, damage, bitsDamageType);

    for (auto it = m_activeFrames.rbegin(); it != m_activeFrames.rend(); ++it) {
        if (*it == &frame) {
            m_activeFrames.erase(std::next(it).base());
            break;
        }
    }

    RecycleEntVars(frame.inflictorObj);
    RecycleEntVars(frame.attackerObj);
    frame.sharedChain.reset();

    if (m_activeFrames.empty()) {
        Compact();
    }
    runtime.GetModuleManager().FlushPendingUnloads();
    return rc;
}

int ScriptDispatchRegistry::InvokeOriginalOrNext(const EntityHandle& selfHandle, ScriptEntVars* inflictor,
                                                 ScriptEntVars* attacker, float damage, int bitsDamageType) {
    DispatchFrameState* frame = FindActiveFrame(selfHandle.edictIndex);
    if (frame == nullptr || frame->selfHandle != selfHandle) {
        ++m_stats.expiredContextCalls;
        return 0;
    }
    if (frame->origState == OriginalCallState::Completed) {
        ++m_stats.duplicateOrigBlocked;
        return frame->originalResult;
    }
    if (frame->origState == OriginalCallState::InProgress) {
        ++m_stats.reentryBlocked;
        return 0;
    }
    const auto& chain = frame->sharedChain ? *frame->sharedChain : frame->chain;
    if (frame->nextChainIndex < chain.size()) {
        return InvokeChainStep(*frame, frame->nextChainIndex, inflictor != nullptr ? inflictor : frame->inflictorObj,
                               attacker != nullptr ? attacker : frame->attackerObj, damage, bitsDamageType);
    }
    return InvokeRawOriginal(*frame, damage, bitsDamageType);
}

void ScriptDispatchRegistry::MarkOriginalCompletedIfActive(int edictIndex, int result) noexcept {
    DispatchFrameState* frame = FindActiveFrame(edictIndex);
    if (frame != nullptr && frame->origState == OriginalCallState::NotCalled) {
        frame->originalResult = result;
        frame->origState = OriginalCallState::Completed;
        ++m_stats.originalCalls;
    }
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
    std::size_t activeCount = 0;
    std::size_t enabledCount = 0;
    for (const DispatchOverrideEntry& e : m_overrides) {
        if (!e.removed) {
            ++activeCount;
            if (e.enabled)
                ++enabledCount;
        }
    }
    std::ostringstream oss;
    oss << "[hl_as] dispatch"
        << " active=" << activeCount << " enabled=" << enabledCount << " events=" << m_stats.events
        << " override_calls=" << m_stats.overrideCalls << " original_calls=" << m_stats.originalCalls
        << " fallback_calls=" << m_stats.fallbackCalls << " duplicate_orig_blocked=" << m_stats.duplicateOrigBlocked
        << " reentry_blocked=" << m_stats.reentryBlocked << " expired_context_calls=" << m_stats.expiredContextCalls
        << " exceptions=" << m_stats.exceptions << " timeouts=" << m_stats.timeouts;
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

void ScriptDispatchRegistry::RebuildNameIndex() noexcept {
    m_nameIndex.clear();
    for (std::size_t i = 0; i < m_overrides.size(); ++i) {
        if (!m_overrides[i].removed) {
            m_nameIndex[m_overrides[i].name] = i;
        }
    }
    RebuildSortedChain();
}

void ScriptDispatchRegistry::RebuildSortedChain() noexcept {
    std::unordered_map<std::string, std::vector<DispatchOverrideEntry>> grouped;
    for (const DispatchOverrideEntry& entry : m_overrides) {
        if (!entry.removed && entry.enabled && entry.method != nullptr && !entry.targetHookId.empty()) {
            DispatchOverrideEntry copy = entry;
            RetainEntry(copy);
            grouped[entry.targetHookId].push_back(std::move(copy));
        }
    }

    auto deleter = [](const std::vector<DispatchOverrideEntry>* ptr) {
        if (ptr != nullptr) {
            for (const DispatchOverrideEntry& e : *ptr) {
                DispatchOverrideEntry tmp = e;
                ReleaseEntry(tmp);
            }
            delete ptr;
        }
    };

    m_cachedChains.clear();
    for (auto& kv : grouped) {
        auto& vec = kv.second;
        std::sort(vec.begin(), vec.end(), [](const DispatchOverrideEntry& a, const DispatchOverrideEntry& b) {
            if (a.priority != b.priority) {
                return a.priority > b.priority;
            }
            return a.order < b.order;
        });
        m_cachedChains[kv.first] = std::shared_ptr<const std::vector<DispatchOverrideEntry>>(
            new std::vector<DispatchOverrideEntry>(std::move(vec)), deleter);
    }

    for (const auto& slotKv : m_hookSlotIds) {
        auto it = m_cachedChains.find(slotKv.first);
        const bool active = (it != m_cachedChains.end() && it->second && !it->second->empty());
        HookTable::SetActive(slotKv.second, active);
    }
}

void ScriptDispatchRegistry::Compact() noexcept {
    auto writeIt = m_overrides.begin();
    for (auto it = m_overrides.begin(); it != m_overrides.end(); ++it) {
        if (it->removed) {
            ReleaseEntry(*it);
        } else {
            if (writeIt != it) {
                *writeIt = std::move(*it);
            }
            ++writeIt;
        }
    }
    m_overrides.erase(writeIt, m_overrides.end());
    RebuildNameIndex();
}

DispatchFrameState* ScriptDispatchRegistry::FindActiveFrame(int edictIndex) noexcept {
    for (auto it = m_activeFrames.rbegin(); it != m_activeFrames.rend(); ++it) {
        if (*it != nullptr && (*it)->edictIndex == edictIndex) {
            return *it;
        }
    }
    return nullptr;
}

} // namespace hl::scripting

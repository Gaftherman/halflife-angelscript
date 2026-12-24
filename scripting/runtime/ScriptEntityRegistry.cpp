#include "scripting/runtime/ScriptEntityRegistry.h"

#include <algorithm>

#include "scripting/runtime/IGoldSrcHost.h"
#include "scripting/runtime/ScriptRuntime.h"

namespace hl::scripting {

CBaseMonsterAdapter::CBaseMonsterAdapter(ScriptRuntime* runtime, EntityHandle handle) noexcept
    : m_runtime(runtime), m_handle(handle) {}

void CBaseMonsterAdapter::AddRef() noexcept {
    m_refCount.fetch_add(1, std::memory_order_relaxed);
}

void CBaseMonsterAdapter::Release() noexcept {
    if (m_refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete this;
    }
}

void CBaseMonsterAdapter::Detach() noexcept {
    m_runtime = nullptr;
    m_handle = EntityHandle::Invalid();
}

bool CBaseMonsterAdapter::IsValid() const noexcept {
    return m_runtime != nullptr && m_runtime->IsHandleValid(m_handle);
}

EntityHandle CBaseMonsterAdapter::GetHandle() const noexcept {
    return IsValid() ? m_handle : EntityHandle::Invalid();
}

std::string CBaseMonsterAdapter::GetClassname() const {
    if (m_runtime == nullptr) {
        return "";
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 ? m_runtime->GetHost().GetEntityClassname(idx) : "";
}

int CBaseMonsterAdapter::Classify() const noexcept {
    if (m_runtime == nullptr) {
        return 0;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 ? m_runtime->GetHost().GetEntityClassify(idx) : 0;
}

bool CBaseMonsterAdapter::IsAlive() const noexcept {
    if (m_runtime == nullptr) {
        return false;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 && m_runtime->GetHost().IsEntityAlive(idx);
}

int CBaseMonsterAdapter::ApplyTakeDamage(float damage, int bitsDamageType) {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return 0;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    if (idx < 0) {
        return 0;
    }
    return m_runtime->GetHost().ApplyEntityTakeDamage(idx, damage, bitsDamageType);
}

CBasePlayerWeaponAdapter::CBasePlayerWeaponAdapter(ScriptRuntime* runtime, EntityHandle handle) noexcept
    : m_runtime(runtime), m_handle(handle) {}

void CBasePlayerWeaponAdapter::AddRef() noexcept {
    m_refCount.fetch_add(1, std::memory_order_relaxed);
}

void CBasePlayerWeaponAdapter::Release() noexcept {
    if (m_refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete this;
    }
}

void CBasePlayerWeaponAdapter::Detach() noexcept {
    m_runtime = nullptr;
    m_handle = EntityHandle::Invalid();
}

bool CBasePlayerWeaponAdapter::IsValid() const noexcept {
    return m_runtime != nullptr && m_runtime->IsHandleValid(m_handle);
}

EntityHandle CBasePlayerWeaponAdapter::GetHandle() const noexcept {
    return IsValid() ? m_handle : EntityHandle::Invalid();
}

std::string CBasePlayerWeaponAdapter::GetClassname() const {
    if (m_runtime == nullptr) {
        return "";
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 ? m_runtime->GetHost().GetEntityClassname(idx) : "";
}

int CBasePlayerWeaponAdapter::PrimaryAmmoIndex() const noexcept {
    if (m_runtime == nullptr) {
        return -1;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 ? m_runtime->GetHost().GetWeaponPrimaryAmmoIndex(idx) : -1;
}

int CBasePlayerWeaponAdapter::GetItemSlot() const noexcept {
    if (m_runtime == nullptr) {
        return 0;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 ? m_runtime->GetHost().GetWeaponItemSlot(idx) : 0;
}

bool CBasePlayerWeaponAdapter::CanDeploy() const noexcept {
    if (m_runtime == nullptr) {
        return false;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 && m_runtime->GetHost().CanWeaponDeploy(idx);
}

bool CBasePlayerWeaponAdapter::IsUseable() const noexcept {
    if (m_runtime == nullptr) {
        return false;
    }
    const int idx = m_runtime->ResolveEntityHandle(m_handle);
    return idx >= 0 && m_runtime->GetHost().IsWeaponUseable(idx);
}

void PendingFactories::Clear() noexcept {
    for (FactoryEntry& entry : entries) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    entries.clear();
}

ScriptEntityRegistry::~ScriptEntityRegistry() {
    ClearAll();
}

void ScriptEntityRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingFactories pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void ScriptEntityRegistry::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            it->Clear();
            m_staging.erase(it);
            return;
        }
    }
}

void ScriptEntityRegistry::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    if (replaceModuleId != 0) {
        RemoveModule(replaceModuleId);
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        for (FactoryEntry& entry : it->entries) {
            if (!entry.removed && entry.func != nullptr) {
                bool conflict = false;
                for (const FactoryEntry& existing : m_factories) {
                    if (!existing.removed && existing.name == entry.name &&
                        existing.moduleId != stagingModuleId && existing.moduleId != replaceModuleId) {
                        conflict = true;
                        break;
                    }
                }
                if (conflict) {
                    entry.func->Release();
                    entry.func = nullptr;
                    continue;
                }
                for (FactoryEntry& existing : m_factories) {
                    if (!existing.removed && existing.name == entry.name) {
                        existing.removed = true;
                    }
                }
                m_factories.push_back(std::move(entry));
                entry.func = nullptr;
            }
        }
        it->Clear();
        m_staging.erase(it);
        break;
    }

    CompactFactories();
}

bool ScriptEntityRegistry::RegisterFactory(
    std::uint64_t moduleId,
    bool isLoading,
    const std::string& name,
    EntityFactoryKind kind,
    asIScriptFunction* func) {
    if (moduleId == 0 || name.empty() || func == nullptr) {
        return false;
    }

    std::vector<FactoryEntry>* list = &m_factories;
    std::uint64_t allowedOwnerId = moduleId;
    if (isLoading) {
        PendingFactories* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        allowedOwnerId = st->replaceModuleId;
        list = &st->entries;
    }

    for (const FactoryEntry& existing : m_factories) {
        if (!existing.removed && existing.name == name &&
            existing.moduleId != moduleId && existing.moduleId != allowedOwnerId) {
            return false;
        }
    }

    for (FactoryEntry& existing : *list) {
        if (!existing.removed && existing.name == name && existing.moduleId == moduleId) {
            if (existing.func != func) {
                func->AddRef();
                existing.func->Release();
                existing.func = func;
            }
            existing.kind = kind;
            return true;
        }
    }

    func->AddRef();
    FactoryEntry entry;
    entry.moduleId = moduleId;
    entry.name = name;
    entry.kind = kind;
    entry.func = func;
    entry.removed = false;
    list->push_back(std::move(entry));
    return true;
}

asIScriptObject* ScriptEntityRegistry::CreateInstance(
    ScriptRuntime& runtime,
    const std::string& name,
    EntityFactoryKind kind,
    EntityHandle handle) {
    if (!runtime.IsHandleValid(handle)) {
        return nullptr;
    }

    FactoryEntry chosen{};
    for (const FactoryEntry& entry : m_factories) {
        if (!entry.removed && entry.name == name && entry.kind == kind && entry.func != nullptr) {
            chosen = entry;
            break;
        }
    }
    if (chosen.func == nullptr || !runtime.GetModuleManager().IsModuleCallable(chosen.moduleId)) {
        return nullptr;
    }

    chosen.func->AddRef();
    ReleaseInstanceByHandle(handle);

    ScriptEntityInstance rec;
    rec.id = m_nextInstanceId++;
    rec.moduleId = chosen.moduleId;
    rec.kind = kind;
    rec.handle = handle;

    if (kind == EntityFactoryKind::Monster) {
        rec.monsterAdapter = new CBaseMonsterAdapter(&runtime, handle);
    } else {
        rec.weaponAdapter = new CBasePlayerWeaponAdapter(&runtime, handle);
    }

    bool argOk = true;
    asIScriptObject* created = nullptr;
    runtime.GetModuleManager().EnterModuleInvocation(chosen.moduleId);
    ExecutionResult res = runtime.GetContextPool().ExecuteFunction(
        *chosen.func,
        chosen.moduleId,
        false,
        [&rec, &argOk](asIScriptContext& ctx) {
            if (rec.kind == EntityFactoryKind::Monster) {
                argOk = ctx.SetArgObject(0, rec.monsterAdapter) >= 0;
            } else {
                argOk = ctx.SetArgObject(0, rec.weaponAdapter) >= 0;
            }
        },
        [&created](asIScriptContext& ctx) {
            auto* raw = static_cast<asIScriptObject*>(ctx.GetReturnObject());
            if (raw != nullptr) {
                raw->AddRef();
                created = raw;
            }
        });
    runtime.GetModuleManager().ExitModuleInvocation(chosen.moduleId);
    chosen.func->Release();

    const bool stillValid = argOk &&
        res.status == ExecutionStatus::Ok &&
        created != nullptr &&
        runtime.IsHandleValid(handle) &&
        runtime.GetModuleManager().IsModuleCallable(chosen.moduleId);

    if (!stillValid) {
        if (created != nullptr) {
            created->Release();
        }
        ReleaseRecord(rec);
        runtime.GetModuleManager().FlushPendingUnloads();
        runtime.GetHost().LogError("[hl_as][entity-factory] Failed to create '" + name + "': " + res.diagnostic);
        return nullptr;
    }

    ReleaseInstanceByHandle(handle);
    rec.scriptObj = created;
    m_instances.push_back(rec);
    created->AddRef();
    runtime.GetModuleManager().FlushPendingUnloads();
    return created;
}

bool ScriptEntityRegistry::ReleaseInstanceByHandle(EntityHandle handle) noexcept {
    std::vector<ScriptEntityInstance> doomed;
    auto it = m_instances.begin();
    while (it != m_instances.end()) {
        if (it->handle == handle) {
            doomed.push_back(*it);
            it = m_instances.erase(it);
        } else {
            ++it;
        }
    }
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
    return !doomed.empty();
}

void ScriptEntityRegistry::InvalidateEdict(int edictIndex) noexcept {
    if (edictIndex < 0) {
        return;
    }
    std::vector<ScriptEntityInstance> doomed;
    auto it = m_instances.begin();
    while (it != m_instances.end()) {
        if (it->handle.edictIndex == edictIndex) {
            doomed.push_back(*it);
            it = m_instances.erase(it);
        } else {
            ++it;
        }
    }
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
}

void ScriptEntityRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);
    for (FactoryEntry& entry : m_factories) {
        if (entry.moduleId == moduleId) {
            entry.removed = true;
        }
    }
    std::vector<ScriptEntityInstance> doomed;
    auto it = m_instances.begin();
    while (it != m_instances.end()) {
        if (it->moduleId == moduleId) {
            doomed.push_back(*it);
            it = m_instances.erase(it);
        } else {
            ++it;
        }
    }
    CompactFactories();
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
}

void ScriptEntityRegistry::ClearInstances() noexcept {
    std::vector<ScriptEntityInstance> doomed;
    doomed.swap(m_instances);
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
}

void ScriptEntityRegistry::ClearAll() noexcept {
    ClearInstances();
    for (PendingFactories& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    for (FactoryEntry& entry : m_factories) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    m_factories.clear();
}

std::size_t ScriptEntityRegistry::GetFactoryCount() const noexcept {
    std::size_t n = 0;
    for (const FactoryEntry& entry : m_factories) {
        if (!entry.removed) {
            ++n;
        }
    }
    return n;
}

std::size_t ScriptEntityRegistry::GetInstanceCount() const noexcept {
    return m_instances.size();
}

PendingFactories* ScriptEntityRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingFactories& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

void ScriptEntityRegistry::ReleaseRecord(ScriptEntityInstance& rec) noexcept {
    if (rec.monsterAdapter != nullptr) {
        rec.monsterAdapter->Detach();
    }
    if (rec.weaponAdapter != nullptr) {
        rec.weaponAdapter->Detach();
    }
    if (rec.scriptObj != nullptr) {
        rec.scriptObj->Release();
        rec.scriptObj = nullptr;
    }
    if (rec.monsterAdapter != nullptr) {
        rec.monsterAdapter->Release();
        rec.monsterAdapter = nullptr;
    }
    if (rec.weaponAdapter != nullptr) {
        rec.weaponAdapter->Release();
        rec.weaponAdapter = nullptr;
    }
}

void ScriptEntityRegistry::CompactFactories() noexcept {
    auto writeIt = m_factories.begin();
    for (auto it = m_factories.begin(); it != m_factories.end(); ++it) {
        if (it->removed) {
            if (it->func != nullptr) {
                it->func->Release();
                it->func = nullptr;
            }
        } else {
            if (writeIt != it) {
                *writeIt = std::move(*it);
            }
            ++writeIt;
        }
    }
    m_factories.erase(writeIt, m_factories.end());
}

}

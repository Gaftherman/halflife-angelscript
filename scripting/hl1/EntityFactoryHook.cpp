#include "scripting/hl1/EntityFactoryHook.h"

namespace hl::scripting {

void EntityFactoryHook::Retain(EntityReplacementEntry& e) noexcept {
    if (e.scriptType != nullptr)
        e.scriptType->AddRef();
    if (e.factory != nullptr)
        e.factory->AddRef();
}

void EntityFactoryHook::Release(EntityReplacementEntry& e) noexcept {
    if (e.factory != nullptr) {
        e.factory->Release();
        e.factory = nullptr;
    }
    if (e.scriptType != nullptr) {
        e.scriptType->Release();
        e.scriptType = nullptr;
    }
}

void PendingEntityReplacements::Clear() noexcept {
    for (EntityReplacementEntry& e : entries) {
        if (e.factory != nullptr) {
            e.factory->Release();
            e.factory = nullptr;
        }
        if (e.scriptType != nullptr) {
            e.scriptType->Release();
            e.scriptType = nullptr;
        }
    }
    entries.clear();
}

EntityFactoryHook::~EntityFactoryHook() {
    ClearAll();
}

PendingEntityReplacements* EntityFactoryHook::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingEntityReplacements& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

void EntityFactoryHook::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingEntityReplacements pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void EntityFactoryHook::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            it->Clear();
            m_staging.erase(it);
            return;
        }
    }
}

void EntityFactoryHook::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    if (replaceModuleId != 0) {
        RemoveModule(replaceModuleId);
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        for (EntityReplacementEntry& entry : it->entries) {
            if (entry.mapClassname.empty() || entry.scriptType == nullptr) {
                Release(entry);
                continue;
            }
            auto existing = m_active.find(entry.mapClassname);
            if (existing != m_active.end()) {
                if (existing->second.moduleId != stagingModuleId && existing->second.moduleId != replaceModuleId) {
                    Release(entry);
                    continue;
                }
                Release(existing->second);
                existing->second = std::move(entry);
            } else {
                m_active.emplace(entry.mapClassname, std::move(entry));
            }
        }
        it->entries.clear();
        m_staging.erase(it);
        break;
    }

    m_activeCount.store(m_active.size(), std::memory_order_release);
}

bool EntityFactoryHook::RegisterReplacement(std::uint64_t moduleId, bool isLoading, const std::string& mapClassname,
                                            const std::string& baseClassname, asITypeInfo* scriptType,
                                            asIScriptFunction* factory, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || mapClassname.empty() || scriptType == nullptr || factory == nullptr) {
        outError = "Invalid [ReplaceEntity] registration";
        return false;
    }

    EntityReplacementEntry entry;
    entry.moduleId = moduleId;
    entry.mapClassname = mapClassname;
    entry.baseClassname = baseClassname;
    entry.scriptType = scriptType;
    entry.factory = factory;
    Retain(entry);

    if (isLoading) {
        PendingEntityReplacements* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        for (const EntityReplacementEntry& existing : st->entries) {
            if (existing.mapClassname == mapClassname) {
                Release(entry);
                outError = "Duplicate [ReplaceEntity(\"" + mapClassname + "\")] in module";
                return false;
            }
        }
        st->entries.push_back(std::move(entry));
        return true;
    }

    auto existing = m_active.find(mapClassname);
    if (existing != m_active.end()) {
        if (existing->second.moduleId != moduleId) {
            Release(entry);
            outError = "Entity replacement collision for \"" + mapClassname + "\" across active modules";
            return false;
        }
        Release(existing->second);
        existing->second = std::move(entry);
    } else {
        m_active.emplace(mapClassname, std::move(entry));
    }
    m_activeCount.store(m_active.size(), std::memory_order_release);
    return true;
}

void EntityFactoryHook::RemoveModule(std::uint64_t moduleId) noexcept {
    AbortStaging(moduleId);
    for (auto it = m_active.begin(); it != m_active.end();) {
        if (it->second.moduleId == moduleId) {
            Release(it->second);
            it = m_active.erase(it);
        } else {
            ++it;
        }
    }
    m_activeCount.store(m_active.size(), std::memory_order_release);
}

void EntityFactoryHook::ClearAll() noexcept {
    for (PendingEntityReplacements& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    for (auto& kv : m_active) {
        Release(kv.second);
    }
    m_active.clear();
    m_activeCount.store(0, std::memory_order_release);
}

const EntityReplacementEntry* EntityFactoryHook::Find(const std::string& mapClassname) const noexcept {
    if (m_activeCount.load(std::memory_order_relaxed) == 0u) {
        return nullptr;
    }
    auto it = m_active.find(mapClassname);
    return it != m_active.end() ? &it->second : nullptr;
}

} // namespace hl::scripting

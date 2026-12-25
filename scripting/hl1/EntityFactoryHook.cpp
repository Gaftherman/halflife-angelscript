#include "scripting/hl1/EntityFactoryHook.h"

namespace hl::scripting {

namespace entity_factory_detail {

struct SlotDecl {
    EntityVirtualSlot slot;
    const char* decl;
};

constexpr SlotDecl kVirtualSlotDecls[] = {
#define HL_VIRTUAL_SLOT(slotName, asDecl) {EntityVirtualSlot::slotName, asDecl},
#include "scripting/hl1/hl1_virtual_slots.def"
};

} // namespace entity_factory_detail
using namespace entity_factory_detail;

void ReplacedEntityVTable::RetainAll() noexcept {
    for (asIScriptFunction* fn : methods) {
        if (fn != nullptr) {
            fn->AddRef();
        }
    }
}

void ReplacedEntityVTable::ReleaseAll() noexcept {
    for (asIScriptFunction*& fn : methods) {
        if (fn != nullptr) {
            fn->Release();
            fn = nullptr;
        }
    }
}

void EntityFactoryHook::ResolveVTable(asITypeInfo& type, ReplacedEntityVTable& outVTable) noexcept {
    outVTable.ReleaseAll();
    const asITypeInfo* baseType = type.GetBaseType();
    for (const SlotDecl& sd : kVirtualSlotDecls) {
        asIScriptFunction* fn = type.GetMethodByDecl(sd.decl, false);
        if (fn == nullptr) {
            fn = type.GetMethodByDecl(sd.decl, true);
            if (fn != nullptr && baseType != nullptr && fn->GetObjectType() == baseType) {
                fn = nullptr;
            }
        }
        // Only treat methods declared on the derived script hierarchy as overrides.
        if (fn != nullptr && baseType != nullptr && fn->GetObjectType() != &type) {
            const asITypeInfo* owner = fn->GetObjectType();
            if (owner != nullptr && owner->GetModule() != type.GetModule()) {
                fn = nullptr;
            }
        }
        outVTable.methods[static_cast<std::size_t>(sd.slot)] = fn;
    }
}

void EntityFactoryHook::Retain(EntityReplacementEntry& e) noexcept {
    if (e.scriptType != nullptr) {
        e.scriptType->AddRef();
    }
    if (e.factory != nullptr) {
        e.factory->AddRef();
    }
    e.vtable.RetainAll();
}

void EntityFactoryHook::Release(EntityReplacementEntry& e) noexcept {
    e.vtable.ReleaseAll();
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
        e.vtable.ReleaseAll();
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
    m_generation.fetch_add(1, std::memory_order_release);
}

bool EntityFactoryHook::IsDenylisted(std::string_view mapClassname) const noexcept {
    for (const std::string& item : m_denylist) {
        if (item == mapClassname) {
            return true;
        }
    }
    return false;
}

void EntityFactoryHook::SetDenylist(std::vector<std::string> names) {
    if (!names.empty()) {
        m_denylist = std::move(names);
    }
}

bool EntityFactoryHook::RegisterReplacement(std::uint64_t moduleId, bool isLoading, const std::string& mapClassname,
                                            const std::string& baseClassname, asITypeInfo* scriptType,
                                            asIScriptFunction* factory, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || mapClassname.empty() || scriptType == nullptr || factory == nullptr) {
        outError = "Invalid [ReplaceEntity] registration";
        return false;
    }
    if (IsDenylisted(mapClassname)) {
        outError = "Refusing to replace engine-critical class \"" + mapClassname + "\"";
        return false;
    }

    EntityReplacementEntry entry;
    entry.moduleId = moduleId;
    entry.mapClassname = mapClassname;
    entry.baseClassname = baseClassname;
    entry.scriptType = scriptType;
    entry.factory = factory;
    ResolveVTable(*scriptType, entry.vtable);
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
    m_generation.fetch_add(1, std::memory_order_release);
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
    m_generation.fetch_add(1, std::memory_order_release);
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
    m_generation.fetch_add(1, std::memory_order_release);
}

const EntityReplacementEntry* EntityFactoryHook::Find(std::string_view mapClassname) const noexcept {
    if (m_activeCount.load(std::memory_order_relaxed) == 0u || mapClassname.empty()) {
        return nullptr;
    }
    auto it = m_active.find(mapClassname);
    return it != m_active.end() ? &it->second : nullptr;
}

const EntityReplacementEntry* EntityFactoryHook::Find(const char* mapClassname) const noexcept {
    if (mapClassname == nullptr || mapClassname[0] == '\0') {
        return nullptr;
    }
    return Find(std::string_view(mapClassname));
}

} // namespace hl::scripting

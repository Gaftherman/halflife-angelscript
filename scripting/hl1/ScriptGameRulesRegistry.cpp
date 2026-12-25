#include "scripting/hl1/ScriptGameRulesRegistry.h"

#include "scripting/hl1/ScriptRuntime.h"

namespace hl::scripting {

void GameRulesVTable::RetainAll() noexcept {
    for (asIScriptFunction* fn : methods) {
        if (fn != nullptr) {
            fn->AddRef();
        }
    }
    if (onHotReload != nullptr) {
        onHotReload->AddRef();
    }
}

void GameRulesVTable::ReleaseAll() noexcept {
    for (asIScriptFunction*& fn : methods) {
        if (fn != nullptr) {
            fn->Release();
            fn = nullptr;
        }
    }
    if (onHotReload != nullptr) {
        onHotReload->Release();
        onHotReload = nullptr;
    }
}

void GameRulesEntry::Retain() noexcept {
    if (scriptType != nullptr) {
        scriptType->AddRef();
    }
    if (factory != nullptr) {
        factory->AddRef();
    }
    vtable.RetainAll();
}

void GameRulesEntry::Release() noexcept {
    vtable.ReleaseAll();
    if (factory != nullptr) {
        factory->Release();
        factory = nullptr;
    }
    if (scriptType != nullptr) {
        scriptType->Release();
        scriptType = nullptr;
    }
    moduleId = 0;
    className.clear();
    valid = false;
}

ScriptGameRulesRegistry::~ScriptGameRulesRegistry() {
    ClearAll();
}

void ScriptGameRulesRegistry::ResolveVTable(asITypeInfo& type, GameRulesVTable& outVTable) noexcept {
    outVTable = GameRulesVTable{};
#define HL_GAMERULES_SLOT(slotName, asDecl)                                                                            \
    outVTable.methods[static_cast<std::size_t>(GameRulesSlot::slotName)] = type.GetMethodByDecl(asDecl);
#include "scripting/hl1/hl1_gamerules_slots.def"
    outVTable.onHotReload = type.GetMethodByDecl("void OnHotReload()");
}

void ScriptGameRulesRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingEntry pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void ScriptGameRulesRegistry::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            it->entry.Release();
            m_staging.erase(it);
            return;
        }
    }
}

void ScriptGameRulesRegistry::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    bool changed = false;
    bool replacedWithNew = false;
    if (replaceModuleId != 0 && m_active.valid && m_active.moduleId == replaceModuleId) {
        ReleaseInstance();
        m_active.Release();
        m_hasActive.store(false, std::memory_order_relaxed);
        changed = true;
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        if (it->entry.valid) {
            if (!m_active.valid || m_active.moduleId == stagingModuleId || m_active.moduleId == replaceModuleId) {
                ReleaseInstance();
                m_active.Release();
                m_active = std::move(it->entry);
                it->entry = GameRulesEntry{};
                m_hasActive.store(true, std::memory_order_relaxed);
                replacedWithNew = true;
                changed = true;
            } else {
                it->entry.Release();
            }
        }
        m_staging.erase(it);
        break;
    }

    if (replaceModuleId != 0 && !replacedWithNew && m_pendingReloadTargetModuleId == stagingModuleId) {
        m_hasPendingReloadSnapshot = false;
        m_pendingReloadTargetModuleId = 0;
        m_pendingReloadSnapshot.clear();
    }

    if (changed) {
        m_generation.fetch_add(1, std::memory_order_release);
    }
}

bool ScriptGameRulesRegistry::RegisterGameRules(std::uint64_t moduleId, bool isLoading, asITypeInfo* scriptType,
                                                asIScriptFunction* factory, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || scriptType == nullptr || factory == nullptr) {
        outError = "Invalid [GameRules] registration";
        return false;
    }

    std::uint64_t allowedOwnerId = moduleId;
    PendingEntry* st = nullptr;
    if (isLoading) {
        st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        allowedOwnerId = st->replaceModuleId;
        if (st->entry.valid) {
            outError = "Duplicate [GameRules] class in module: '" + std::string(scriptType->GetName()) + "'";
            return false;
        }
    }

    if (m_active.valid && m_active.moduleId != moduleId && m_active.moduleId != allowedOwnerId) {
        outError = "[GameRules] collision: '" + m_active.className + "' is already active";
        return false;
    }

    GameRulesEntry entry;
    entry.moduleId = moduleId;
    entry.className = scriptType->GetName() != nullptr ? scriptType->GetName() : "";
    entry.scriptType = scriptType;
    entry.factory = factory;
    ResolveVTable(*scriptType, entry.vtable);
    entry.valid = true;
    entry.Retain();

    if (isLoading) {
        st->entry = std::move(entry);
    } else {
        ReleaseInstance();
        m_active.Release();
        m_active = std::move(entry);
        m_hasActive.store(true, std::memory_order_relaxed);
        m_generation.fetch_add(1, std::memory_order_release);
    }
    return true;
}

void ScriptGameRulesRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);
    if (m_pendingReloadTargetModuleId == moduleId) {
        m_hasPendingReloadSnapshot = false;
        m_pendingReloadTargetModuleId = 0;
        m_pendingReloadSnapshot.clear();
    }
    if (m_active.valid && m_active.moduleId == moduleId) {
        ReleaseInstance();
        m_active.Release();
        m_hasActive.store(false, std::memory_order_relaxed);
        m_generation.fetch_add(1, std::memory_order_release);
    }
}

void ScriptGameRulesRegistry::ReleaseInstance() noexcept {
    if (m_instance != nullptr) {
        m_instance->Release();
        m_instance = nullptr;
    }
}

void ScriptGameRulesRegistry::ClearAll() noexcept {
    for (PendingEntry& st : m_staging) {
        st.entry.Release();
    }
    m_staging.clear();
    ReleaseInstance();
    m_active.Release();
    m_hasPendingReloadSnapshot = false;
    m_pendingReloadTargetModuleId = 0;
    m_pendingReloadSnapshot.clear();
    m_hasActive.store(false, std::memory_order_relaxed);
    m_generation.fetch_add(1, std::memory_order_release);
}

std::size_t ScriptGameRulesRegistry::CaptureStateForReload(asIScriptEngine& engine, ScriptEntityRegistry& entities,
                                                           std::uint64_t replaceModuleId,
                                                           std::uint64_t targetModuleId) {
    m_hasPendingReloadSnapshot = false;
    m_pendingReloadTargetModuleId = 0;
    m_pendingReloadSnapshot.clear();
    if (replaceModuleId == 0 || !m_active.valid || m_active.moduleId != replaceModuleId || m_instance == nullptr) {
        return 0;
    }
    EntityFieldSnapshot snap = entities.CaptureSaveFields(engine, *m_instance);
    if (snap.empty() && m_active.vtable.onHotReload == nullptr) {
        return 0;
    }
    const std::size_t count = snap.size();
    m_pendingReloadSnapshot = std::move(snap);
    m_pendingReloadTargetModuleId = targetModuleId;
    m_hasPendingReloadSnapshot = true;
    return count;
}

asIScriptObject* ScriptGameRulesRegistry::EnsureInstance(ScriptRuntime& runtime) {
    if (!m_active.valid || m_active.factory == nullptr || m_active.scriptType == nullptr) {
        return nullptr;
    }
    if (!runtime.GetModuleManager().IsModuleCallable(m_active.moduleId)) {
        return nullptr;
    }
    if (m_instance != nullptr) {
        m_instance->AddRef();
        return m_instance;
    }

    const std::uint64_t modId = m_active.moduleId;
    asIScriptFunction* factory = m_active.factory;
    asIScriptFunction* onHotReload = m_active.vtable.onHotReload;
    factory->AddRef();
    if (onHotReload != nullptr) {
        onHotReload->AddRef();
    }

    asIScriptObject* created = nullptr;
    runtime.GetModuleManager().EnterModuleInvocation(modId);
    ExecutionResult res =
        runtime.GetContextPool().ExecuteFunction(*factory, modId, false, nullptr, [&created](asIScriptContext& ctx) {
            auto* raw = static_cast<asIScriptObject*>(ctx.GetReturnObject());
            if (raw != nullptr) {
                raw->AddRef();
                created = raw;
            }
        });
    runtime.GetModuleManager().ExitModuleInvocation(modId);
    factory->Release();

    if (res.status != ExecutionStatus::Ok || created == nullptr || !m_active.valid || m_active.moduleId != modId ||
        !runtime.GetModuleManager().IsModuleCallable(modId)) {
        if (created != nullptr) {
            created->Release();
        }
        if (onHotReload != nullptr) {
            onHotReload->Release();
        }
        runtime.GetModuleManager().FlushPendingUnloads();
        return nullptr;
    }

    m_instance = created;

    if (m_hasPendingReloadSnapshot && m_pendingReloadTargetModuleId == modId) {
        const std::size_t restored = runtime.GetEntityRegistry().RestoreSaveFields(
            runtime.GetEngine().Ref(), *m_instance, m_pendingReloadSnapshot);
        m_reloadRestoredFields += restored;
        m_hasPendingReloadSnapshot = false;
        m_pendingReloadTargetModuleId = 0;
        m_pendingReloadSnapshot.clear();
        if (onHotReload != nullptr && runtime.GetModuleManager().IsModuleCallable(modId)) {
            asIScriptObject* objRef = m_instance;
            objRef->AddRef();
            runtime.GetModuleManager().EnterModuleInvocation(modId);
            runtime.GetContextPool().ExecuteFunction(*onHotReload, modId, false,
                                                     [objRef](asIScriptContext& ctx) { ctx.SetObject(objRef); });
            runtime.GetModuleManager().ExitModuleInvocation(modId);
            objRef->Release();
        }
    }

    if (onHotReload != nullptr) {
        onHotReload->Release();
    }

    if (!m_active.valid || m_active.moduleId != modId || m_instance == nullptr) {
        runtime.GetModuleManager().FlushPendingUnloads();
        return nullptr;
    }

    m_instance->AddRef();
    runtime.GetModuleManager().FlushPendingUnloads();
    return m_instance;
}

ScriptGameRulesRegistry::PendingEntry* ScriptGameRulesRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingEntry& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

} // namespace hl::scripting

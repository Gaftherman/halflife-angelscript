#include "scripting/hl1/ScriptEntityRegistry.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptRuntime.h"

namespace hl::scripting {

namespace entity_registry_detail {

bool ParseDoubleStrict(const std::string& raw, double& outVal) noexcept {
    if (raw.empty()) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const double v = std::strtod(raw.c_str(), &end);
    if (errno == ERANGE || end == raw.c_str() || *end != '\0' || !std::isfinite(v)) {
        return false;
    }
    outVal = v;
    return true;
}

} // namespace entity_registry_detail
using namespace entity_registry_detail;

void PendingEntityClasses::Clear() noexcept {
    for (EntityClassEntry& e : entries) {
        if (e.factory != nullptr) {
            e.factory->Release();
            e.factory = nullptr;
        }
        if (e.typeInfo != nullptr) {
            e.typeInfo->Release();
            e.typeInfo = nullptr;
        }
    }
    entries.clear();
    for (TypeSaveFieldsEntry& sf : saveFields) {
        if (sf.typeInfo != nullptr) {
            sf.typeInfo->Release();
            sf.typeInfo = nullptr;
        }
    }
    saveFields.clear();
}

ScriptEntityRegistry::~ScriptEntityRegistry() {
    ClearAll();
}

void ScriptEntityRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingEntityClasses pending;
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
        for (EntityClassEntry& entry : it->entries) {
            if (entry.removed || entry.typeInfo == nullptr || entry.factory == nullptr) {
                continue;
            }
            bool conflict = false;
            for (const EntityClassEntry& existing : m_classes) {
                if (!existing.removed && existing.classname == entry.classname &&
                    existing.moduleId != stagingModuleId && existing.moduleId != replaceModuleId) {
                    conflict = true;
                    break;
                }
            }
            if (conflict) {
                entry.factory->Release();
                entry.factory = nullptr;
                entry.typeInfo->Release();
                entry.typeInfo = nullptr;
                continue;
            }
            for (EntityClassEntry& existing : m_classes) {
                if (!existing.removed && existing.classname == entry.classname) {
                    existing.removed = true;
                }
            }
            m_classes.push_back(std::move(entry));
            entry.factory = nullptr;
            entry.typeInfo = nullptr;
        }
        for (TypeSaveFieldsEntry& sf : it->saveFields) {
            if (sf.typeInfo == nullptr) {
                continue;
            }
            bool replaced = false;
            for (TypeSaveFieldsEntry& ex : m_saveFields) {
                if (ex.typeInfo == sf.typeInfo) {
                    ex.moduleId = sf.moduleId;
                    ex.fields = std::move(sf.fields);
                    sf.typeInfo->Release();
                    sf.typeInfo = nullptr;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                m_saveFields.push_back(std::move(sf));
                sf.typeInfo = nullptr;
            }
        }
        it->Clear();
        m_staging.erase(it);
        break;
    }

    CompactClasses();
}

bool ScriptEntityRegistry::RegisterEntityClass(std::uint64_t moduleId, bool isLoading, const std::string& classname,
                                               asITypeInfo* typeInfo, asIScriptFunction* factory,
                                               std::vector<KeyValuePropertySpec> keyValues, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || classname.empty() || typeInfo == nullptr || factory == nullptr) {
        outError = "Invalid entity class registration";
        return false;
    }

    std::vector<EntityClassEntry>* list = &m_classes;
    std::uint64_t allowedOwnerId = moduleId;
    if (isLoading) {
        PendingEntityClasses* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        allowedOwnerId = st->replaceModuleId;
        list = &st->entries;
    }

    for (const EntityClassEntry& existing : m_classes) {
        if (!existing.removed && existing.classname == classname && existing.moduleId != moduleId &&
            existing.moduleId != allowedOwnerId) {
            outError = "Entity classname collision: '" + classname + "'";
            return false;
        }
    }

    for (const EntityClassEntry& existing : *list) {
        if (!existing.removed && existing.classname == classname) {
            outError = "Duplicate entity classname in module: '" + classname + "'";
            return false;
        }
    }

    typeInfo->AddRef();
    factory->AddRef();
    EntityClassEntry entry;
    entry.moduleId = moduleId;
    entry.classname = classname;
    entry.typeInfo = typeInfo;
    entry.factory = factory;
    entry.keyValues = std::move(keyValues);
    entry.removed = false;
    list->push_back(std::move(entry));
    return true;
}

bool ScriptEntityRegistry::InjectEdictHandle(asIScriptEngine& engine, asIScriptObject* obj,
                                             EntityHandle handle) noexcept {
    if (obj == nullptr) {
        return false;
    }
    asITypeInfo* ti = obj->GetObjectType();
    if (ti == nullptr) {
        return false;
    }
    const int expectedTid = engine.GetTypeIdByDecl("EHANDLE");
    if (expectedTid < 0) {
        return false;
    }
    const asUINT count = ti->GetPropertyCount();
    for (asUINT i = 0; i < count; ++i) {
        const char* name = nullptr;
        int propTid = 0;
        if (ti->GetProperty(i, &name, &propTid) >= 0 && name != nullptr && std::string(name) == "m_edict" &&
            propTid == expectedTid) {
            void* addr = obj->GetAddressOfProperty(i);
            if (addr == nullptr) {
                return false;
            }
            std::memcpy(addr, &handle, sizeof(handle));
            return true;
        }
    }
    return false;
}

asIScriptObject* ScriptEntityRegistry::CreateEntityInstance(ScriptRuntime& runtime, const std::string& classname,
                                                            EntityHandle handle) {
    if (!runtime.IsHandleValid(handle)) {
        return nullptr;
    }

    EntityClassEntry* chosen = FindActiveClass(classname);
    if (chosen == nullptr || chosen->factory == nullptr || chosen->typeInfo == nullptr ||
        !runtime.GetModuleManager().IsModuleCallable(chosen->moduleId)) {
        return nullptr;
    }

    const std::uint64_t modId = chosen->moduleId;
    asIScriptFunction* factory = chosen->factory;
    asITypeInfo* ti = chosen->typeInfo;
    factory->AddRef();
    ti->AddRef();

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

    const bool stillValid = res.status == ExecutionStatus::Ok && created != nullptr &&
                            InjectEdictHandle(runtime.GetEngine().Ref(), created, handle) &&
                            runtime.IsHandleValid(handle) && runtime.GetModuleManager().IsModuleCallable(modId);

    if (!stillValid) {
        if (created != nullptr) {
            created->Release();
        }
        ti->Release();
        runtime.GetModuleManager().FlushPendingUnloads();
        runtime.GetHost().LogError("[hl_as][entity] Failed to create '" + classname + "': " + res.diagnostic);
        return nullptr;
    }

    ReleaseInstanceByHandle(handle);
    ScriptEntityInstance rec;
    rec.id = m_nextInstanceId++;
    rec.moduleId = modId;
    rec.handle = handle;
    rec.typeInfo = ti;
    rec.scriptObj = created;
    rec.isOverrideReceiver = false;
    m_instances.push_back(rec);
    created->AddRef();
    ApplyPendingReloadState(runtime, modId, handle, created);
    if (!runtime.IsHandleValid(handle) || !runtime.GetModuleManager().IsModuleCallable(modId)) {
        created->Release();
        runtime.GetModuleManager().FlushPendingUnloads();
        return nullptr;
    }
    runtime.GetModuleManager().FlushPendingUnloads();
    return created;
}

asIScriptObject* ScriptEntityRegistry::FindOverrideReceiverByEdict(EntityHandle handle, std::uint64_t moduleId,
                                                                   asITypeInfo* overrideType) const noexcept {
    if (handle.edictIndex < 0 || static_cast<std::size_t>(handle.edictIndex) >= m_edictToInstance.size()) {
        return nullptr;
    }
    const std::size_t idx = m_edictToInstance[static_cast<std::size_t>(handle.edictIndex)];
    if (idx == kInvalidInstanceIdx || idx >= m_instances.size()) {
        return nullptr;
    }
    const ScriptEntityInstance& rec = m_instances[idx];
    if (rec.isOverrideReceiver && rec.moduleId == moduleId && rec.typeInfo == overrideType && rec.handle == handle &&
        rec.scriptObj != nullptr) {
        rec.scriptObj->AddRef();
        return rec.scriptObj;
    }
    return nullptr;
}

asIScriptObject* ScriptEntityRegistry::FindOrCreateOverrideReceiver(ScriptRuntime& runtime, std::uint64_t moduleId,
                                                                    asITypeInfo* overrideType,
                                                                    asIScriptFunction* factory, EntityHandle handle) {
    if (overrideType == nullptr || factory == nullptr || !runtime.IsHandleValid(handle)) {
        return nullptr;
    }

    if (asIScriptObject* cached = FindOverrideReceiverByEdict(handle, moduleId, overrideType)) {
        return cached;
    }

    for (const ScriptEntityInstance& rec : m_instances) {
        if (rec.isOverrideReceiver && rec.moduleId == moduleId && rec.typeInfo == overrideType &&
            rec.handle == handle && rec.scriptObj != nullptr) {
            rec.scriptObj->AddRef();
            return rec.scriptObj;
        }
    }

    overrideType->AddRef();
    factory->AddRef();
    asIScriptObject* created = nullptr;
    runtime.GetModuleManager().EnterModuleInvocation(moduleId);
    ExecutionResult res =
        runtime.GetContextPool().ExecuteFunction(*factory, moduleId, false, nullptr, [&created](asIScriptContext& ctx) {
            auto* raw = static_cast<asIScriptObject*>(ctx.GetReturnObject());
            if (raw != nullptr) {
                raw->AddRef();
                created = raw;
            }
        });
    runtime.GetModuleManager().ExitModuleInvocation(moduleId);
    factory->Release();
    runtime.GetModuleManager().FlushPendingUnloads();

    if (res.status != ExecutionStatus::Ok || created == nullptr ||
        !runtime.GetModuleManager().IsModuleCallable(moduleId) || !runtime.IsHandleValid(handle) ||
        !InjectEdictHandle(runtime.GetEngine().Ref(), created, handle)) {
        if (created != nullptr) {
            created->Release();
        }
        overrideType->Release();
        return nullptr;
    }

    ReleaseInstanceByHandle(handle);
    ScriptEntityInstance rec;
    rec.id = m_nextInstanceId++;
    rec.moduleId = moduleId;
    rec.handle = handle;
    rec.typeInfo = overrideType;
    rec.scriptObj = created;
    rec.isOverrideReceiver = true;
    m_instances.push_back(rec);
    RecordEdictIndex(handle.edictIndex, m_instances.size() - 1);
    created->AddRef();
    ApplyPendingReloadState(runtime, moduleId, handle, created);
    if (!runtime.IsHandleValid(handle) || !runtime.GetModuleManager().IsModuleCallable(moduleId) ||
        GetAttachedInstanceByEdict(handle) != created) {
        created->Release();
        runtime.GetModuleManager().FlushPendingUnloads();
        return nullptr;
    }
    return created;
}

bool ScriptEntityRegistry::ApplyKeyValue(ScriptRuntime& runtime, EntityHandle handle, const std::string& key,
                                         const std::string& value, std::string& outError) {
    outError.clear();
    if (!runtime.IsHandleValid(handle)) {
        outError = "Invalid entity handle for KeyValue";
        return false;
    }

    ScriptEntityInstance* target = nullptr;
    for (ScriptEntityInstance& rec : m_instances) {
        if (!rec.isOverrideReceiver && rec.handle == handle && rec.scriptObj != nullptr) {
            target = &rec;
            break;
        }
    }
    if (target == nullptr) {
        outError = "No script entity instance attached to handle";
        return false;
    }

    const EntityClassEntry* cls = nullptr;
    for (const EntityClassEntry& entry : m_classes) {
        if (!entry.removed && entry.moduleId == target->moduleId && entry.typeInfo == target->typeInfo) {
            cls = &entry;
            break;
        }
    }
    if (cls == nullptr) {
        outError = "Entity class metadata missing for instance";
        return false;
    }

    const KeyValuePropertySpec* spec = nullptr;
    for (const KeyValuePropertySpec& kv : cls->keyValues) {
        if (kv.keyName == key) {
            spec = &kv;
            break;
        }
    }
    if (spec == nullptr) {
        outError = "Unknown KeyValue '" + key + "' on class '" + cls->classname + "'";
        return false;
    }

    void* addr = target->scriptObj->GetAddressOfProperty(static_cast<asUINT>(spec->propIndex));
    if (addr == nullptr) {
        outError = "Failed to locate KeyValue property address";
        return false;
    }

    const int strTypeId = runtime.GetEngine().Ref().GetTypeIdByDecl("string");
    if (spec->typeId == asTYPEID_INT32) {
        double parsed = 0.0;
        if (!ParseDoubleStrict(value, parsed)) {
            outError = "Invalid numeric value for KeyValue '" + key + "': " + value;
            return false;
        }
        if (spec->hasRange) {
            parsed = std::clamp(parsed, spec->minVal, spec->maxVal);
        }
        constexpr double kMinI32 = static_cast<double>(std::numeric_limits<std::int32_t>::min());
        constexpr double kMaxI32 = static_cast<double>(std::numeric_limits<std::int32_t>::max());
        if (parsed < kMinI32 || parsed > kMaxI32) {
            outError = "Integer KeyValue out of int32 range for '" + key + "': " + value;
            return false;
        }
        *static_cast<std::int32_t*>(addr) = static_cast<std::int32_t>(std::llround(parsed));
        return true;
    }
    if (spec->typeId == asTYPEID_FLOAT) {
        double parsed = 0.0;
        if (!ParseDoubleStrict(value, parsed)) {
            outError = "Invalid float value for KeyValue '" + key + "': " + value;
            return false;
        }
        if (spec->hasRange) {
            parsed = std::clamp(parsed, spec->minVal, spec->maxVal);
        }
        *static_cast<float*>(addr) = static_cast<float>(parsed);
        return true;
    }
    if (spec->typeId == asTYPEID_BOOL) {
        if (value == "1" || value == "true") {
            *static_cast<bool*>(addr) = true;
            return true;
        }
        if (value == "0" || value == "false") {
            *static_cast<bool*>(addr) = false;
            return true;
        }
        outError = "Invalid bool value for KeyValue '" + key + "': " + value;
        return false;
    }
    if (spec->typeId == strTypeId) {
        *static_cast<std::string*>(addr) = value;
        return true;
    }

    outError = "Unsupported KeyValue property type for '" + key + "'";
    return false;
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
    if (!doomed.empty()) {
        RebuildEdictIndex();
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
    const auto ei = static_cast<std::size_t>(edictIndex);
    if (ei < m_proxyCache.size()) {
        ProxySlot& slot = m_proxyCache[ei];
        if (slot.entityProxy != nullptr) {
            slot.entityProxy->Release();
            slot.entityProxy = nullptr;
        }
        if (slot.playerProxy != nullptr) {
            slot.playerProxy->Release();
            slot.playerProxy = nullptr;
        }
        slot.serial = -1;
        slot.epoch = 0;
        slot.slotGen = 0;
    }
    for (auto it = m_pendingReloadState.begin(); it != m_pendingReloadState.end();) {
        if (it->first.edictIndex == edictIndex) {
            it = m_pendingReloadState.erase(it);
        } else {
            ++it;
        }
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
    RebuildEdictIndex();
}

void ScriptEntityRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);
    for (auto pit = m_pendingReloadState.begin(); pit != m_pendingReloadState.end();) {
        if (pit->second.targetModuleId == moduleId) {
            pit = m_pendingReloadState.erase(pit);
        } else {
            ++pit;
        }
    }
    for (EntityClassEntry& entry : m_classes) {
        if (entry.moduleId == moduleId) {
            entry.removed = true;
        }
    }
    auto sfIt = m_saveFields.begin();
    while (sfIt != m_saveFields.end()) {
        if (sfIt->moduleId == moduleId) {
            if (sfIt->typeInfo != nullptr) {
                sfIt->typeInfo->Release();
                sfIt->typeInfo = nullptr;
            }
            sfIt = m_saveFields.erase(sfIt);
        } else {
            ++sfIt;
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
    CompactClasses();
    RebuildEdictIndex();
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
}

void ScriptEntityRegistry::ClearProxies() noexcept {
    for (ProxySlot& slot : m_proxyCache) {
        if (slot.entityProxy != nullptr) {
            slot.entityProxy->Release();
            slot.entityProxy = nullptr;
        }
        if (slot.playerProxy != nullptr) {
            slot.playerProxy->Release();
            slot.playerProxy = nullptr;
        }
        slot.serial = -1;
        slot.epoch = 0;
        slot.slotGen = 0;
    }
}

void ScriptEntityRegistry::ClearInstances() noexcept {
    ClearProxies();
    m_pendingReloadState.clear();
    std::vector<ScriptEntityInstance> doomed;
    doomed.swap(m_instances);
    std::fill(m_edictToInstance.begin(), m_edictToInstance.end(), kInvalidInstanceIdx);
    for (ScriptEntityInstance& rec : doomed) {
        ReleaseRecord(rec);
    }
}

asIScriptObject* ScriptEntityRegistry::GetAttachedInstanceByEdict(EntityHandle handle) const noexcept {
    if (handle.edictIndex < 0) {
        return nullptr;
    }
    const auto ei = static_cast<std::size_t>(handle.edictIndex);
    if (ei < m_edictToInstance.size()) {
        const std::size_t idx = m_edictToInstance[ei];
        if (idx != kInvalidInstanceIdx && idx < m_instances.size()) {
            const ScriptEntityInstance& rec = m_instances[idx];
            if (rec.handle == handle && rec.scriptObj != nullptr) {
                return rec.scriptObj;
            }
        }
    }
    for (const ScriptEntityInstance& rec : m_instances) {
        if (rec.handle == handle && rec.scriptObj != nullptr) {
            return rec.scriptObj;
        }
    }
    return nullptr;
}

asIScriptObject* ScriptEntityRegistry::GetOrCreateEntityProxy(ScriptRuntime& runtime, EntityHandle handle,
                                                              bool wantPlayer) {
    if (!runtime.IsHandleValid(handle) || handle.edictIndex < 0) {
        return nullptr;
    }
    const auto idx = static_cast<std::size_t>(handle.edictIndex);
    if (asIScriptObject* existing = GetAttachedInstanceByEdict(handle)) {
        const asITypeInfo* ti = existing->GetObjectType();
        const char* wantName = wantPlayer ? "CBasePlayer" : "CBaseEntity";
        for (const asITypeInfo* cur = ti; cur != nullptr; cur = cur->GetBaseType()) {
            const char* n = cur->GetName();
            if (n != nullptr && std::strcmp(n, wantName) == 0) {
                existing->AddRef();
                return existing;
            }
        }
    }
    if (idx >= m_proxyCache.size()) {
        m_proxyCache.resize(idx + 1);
    }
    ProxySlot& slot = m_proxyCache[idx];
    const std::uint64_t epoch = handle.GetMapEpoch();
    if (slot.serial != handle.serialNumber || slot.epoch != epoch || slot.slotGen != handle.slotGeneration) {
        if (slot.entityProxy != nullptr) {
            slot.entityProxy->Release();
            slot.entityProxy = nullptr;
        }
        if (slot.playerProxy != nullptr) {
            slot.playerProxy->Release();
            slot.playerProxy = nullptr;
        }
        slot.serial = handle.serialNumber;
        slot.epoch = epoch;
        slot.slotGen = handle.slotGeneration;
    }
    asIScriptObject*& cached = wantPlayer ? slot.playerProxy : slot.entityProxy;
    if (cached != nullptr) {
        cached->AddRef();
        return cached;
    }
    asIScriptEngine& engine = runtime.GetEngine().Ref();
    asIScriptModule* baseMod = engine.GetModule("__hl_base", asGM_ONLY_IF_EXISTS);
    if (baseMod == nullptr) {
        return nullptr;
    }
    const char* clsName = wantPlayer ? "CBasePlayer" : "CBaseEntity";
    asITypeInfo* ti = baseMod->GetTypeInfoByName(clsName);
    if (ti == nullptr) {
        return nullptr;
    }
    asIScriptObject* created = static_cast<asIScriptObject*>(engine.CreateScriptObject(ti));
    if (created == nullptr) {
        return nullptr;
    }
    if (!InjectEdictHandle(engine, created, handle)) {
        created->Release();
        return nullptr;
    }
    cached = created;
    cached->AddRef();
    return created;
}

void ScriptEntityRegistry::ClearAll() noexcept {
    ClearInstances();
    for (PendingEntityClasses& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    for (EntityClassEntry& entry : m_classes) {
        if (entry.factory != nullptr) {
            entry.factory->Release();
            entry.factory = nullptr;
        }
        if (entry.typeInfo != nullptr) {
            entry.typeInfo->Release();
            entry.typeInfo = nullptr;
        }
    }
    m_classes.clear();
    for (TypeSaveFieldsEntry& sf : m_saveFields) {
        if (sf.typeInfo != nullptr) {
            sf.typeInfo->Release();
            sf.typeInfo = nullptr;
        }
    }
    m_saveFields.clear();
}

bool ScriptEntityRegistry::RegisterSaveFields(std::uint64_t moduleId, bool isLoading, asITypeInfo* typeInfo,
                                              std::vector<SaveFieldSpec> fields, std::string& outError) {
    outError.clear();
    if (moduleId == 0 || typeInfo == nullptr || fields.empty()) {
        return true;
    }
    TypeSaveFieldsEntry entry;
    entry.moduleId = moduleId;
    entry.typeInfo = typeInfo;
    entry.typeInfo->AddRef();
    entry.fields = std::move(fields);
    if (isLoading) {
        PendingEntityClasses* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        for (TypeSaveFieldsEntry& ex : st->saveFields) {
            if (ex.typeInfo == typeInfo) {
                ex.fields = std::move(entry.fields);
                entry.typeInfo->Release();
                return true;
            }
        }
        st->saveFields.push_back(std::move(entry));
        return true;
    }
    for (TypeSaveFieldsEntry& ex : m_saveFields) {
        if (ex.typeInfo == typeInfo) {
            ex.moduleId = moduleId;
            ex.fields = std::move(entry.fields);
            entry.typeInfo->Release();
            return true;
        }
    }
    m_saveFields.push_back(std::move(entry));
    return true;
}

EntityFieldSnapshot ScriptEntityRegistry::CaptureSaveFields(asIScriptEngine& engine, asIScriptObject& obj) const {
    EntityFieldSnapshot snap;
    const asITypeInfo* ti = obj.GetObjectType();
    if (ti == nullptr) {
        return snap;
    }
    const int strTypeId = engine.GetTypeIdByDecl("string");
    const int vecTypeId = engine.GetTypeIdByDecl("Vector");
    for (const asITypeInfo* cur = ti; cur != nullptr; cur = cur->GetBaseType()) {
        for (const TypeSaveFieldsEntry& entry : m_saveFields) {
            if (entry.typeInfo != cur) {
                continue;
            }
            for (const SaveFieldSpec& f : entry.fields) {
                void* addr = obj.GetAddressOfProperty(static_cast<asUINT>(f.propIndex));
                if (addr == nullptr) {
                    continue;
                }
                if (f.typeId == asTYPEID_INT32) {
                    snap[f.name] = *static_cast<const int*>(addr);
                } else if (f.typeId == asTYPEID_FLOAT) {
                    snap[f.name] = *static_cast<const float*>(addr);
                } else if (f.typeId == asTYPEID_BOOL) {
                    snap[f.name] = (*static_cast<const asBYTE*>(addr)) != 0;
                } else if (strTypeId >= 0 && f.typeId == strTypeId) {
                    snap[f.name] = *static_cast<const std::string*>(addr);
                } else if (vecTypeId >= 0 && f.typeId == vecTypeId) {
                    snap[f.name] = *static_cast<const Vec3Value*>(addr);
                }
            }
        }
    }
    return snap;
}

std::size_t ScriptEntityRegistry::RestoreSaveFields(asIScriptEngine& engine, asIScriptObject& obj,
                                                    const EntityFieldSnapshot& snap) const {
    const asITypeInfo* ti = obj.GetObjectType();
    if (ti == nullptr || snap.empty()) {
        return 0;
    }
    const int strTypeId = engine.GetTypeIdByDecl("string");
    const int vecTypeId = engine.GetTypeIdByDecl("Vector");
    std::size_t restored = 0;
    for (const asITypeInfo* cur = ti; cur != nullptr; cur = cur->GetBaseType()) {
        for (const TypeSaveFieldsEntry& entry : m_saveFields) {
            if (entry.typeInfo != cur) {
                continue;
            }
            for (const SaveFieldSpec& f : entry.fields) {
                auto it = snap.find(f.name);
                if (it == snap.end()) {
                    continue;
                }
                void* addr = obj.GetAddressOfProperty(static_cast<asUINT>(f.propIndex));
                if (addr == nullptr) {
                    continue;
                }
                if (f.typeId == asTYPEID_INT32 && std::holds_alternative<int>(it->second)) {
                    *static_cast<int*>(addr) = std::get<int>(it->second);
                    ++restored;
                } else if (f.typeId == asTYPEID_FLOAT && std::holds_alternative<float>(it->second)) {
                    *static_cast<float*>(addr) = std::get<float>(it->second);
                    ++restored;
                } else if (f.typeId == asTYPEID_BOOL && std::holds_alternative<bool>(it->second)) {
                    *static_cast<asBYTE*>(addr) = std::get<bool>(it->second) ? 1 : 0;
                    ++restored;
                } else if (strTypeId >= 0 && f.typeId == strTypeId && std::holds_alternative<std::string>(it->second)) {
                    *static_cast<std::string*>(addr) = std::get<std::string>(it->second);
                    ++restored;
                } else if (vecTypeId >= 0 && f.typeId == vecTypeId && std::holds_alternative<Vec3Value>(it->second)) {
                    *static_cast<Vec3Value*>(addr) = std::get<Vec3Value>(it->second);
                    ++restored;
                }
            }
        }
    }
    return restored;
}

std::size_t ScriptEntityRegistry::CaptureModuleStateForReload(asIScriptEngine& engine, std::uint64_t moduleId,
                                                              std::uint64_t targetModuleId) {
    if (moduleId == 0) {
        return 0;
    }
    std::size_t captured = 0;
    for (const ScriptEntityInstance& rec : m_instances) {
        if (rec.moduleId != moduleId || rec.scriptObj == nullptr || rec.handle.edictIndex < 0) {
            continue;
        }
        EntityFieldSnapshot snap = CaptureSaveFields(engine, *rec.scriptObj);
        asITypeInfo* ti = rec.scriptObj->GetObjectType();
        const bool hasHook = (ti != nullptr && ti->GetMethodByDecl("void OnHotReload()") != nullptr);
        if (snap.empty() && !hasHook) {
            continue;
        }
        PendingReloadSnapshot pending;
        pending.targetModuleId = targetModuleId;
        if (ti != nullptr && ti->GetName() != nullptr) {
            pending.typeName = ti->GetName();
        }
        pending.fields = std::move(snap);
        m_pendingReloadState[KeyOf(rec.handle)] = std::move(pending);
        ++captured;
    }
    return captured;
}

void ScriptEntityRegistry::GetReloadStats(std::size_t& outEntities, std::size_t& outFields) const noexcept {
    outEntities = m_reloadRestoredEntities;
    outFields = m_reloadRestoredFields;
}

std::size_t ScriptEntityRegistry::GetPendingReloadCount() const noexcept {
    return m_pendingReloadState.size();
}

void ScriptEntityRegistry::ApplyPendingReloadState(ScriptRuntime& runtime, std::uint64_t modId,
                                                   const EntityHandle& handle, asIScriptObject* created) {
    if (created == nullptr) {
        return;
    }
    auto it = m_pendingReloadState.find(KeyOf(handle));
    if (it == m_pendingReloadState.end()) {
        return;
    }
    PendingReloadSnapshot snap = std::move(it->second);
    m_pendingReloadState.erase(it);

    asITypeInfo* ti = created->GetObjectType();
    const char* curName = (ti != nullptr && ti->GetName() != nullptr) ? ti->GetName() : "";
    if (snap.targetModuleId != modId || (!snap.typeName.empty() && snap.typeName != curName)) {
        return;
    }

    const std::size_t restored = RestoreSaveFields(runtime.GetEngine().Ref(), *created, snap.fields);
    if (restored > 0) {
        ++m_reloadRestoredEntities;
        m_reloadRestoredFields += restored;
    }

    asIScriptFunction* onHotReload = ti != nullptr ? ti->GetMethodByDecl("void OnHotReload()") : nullptr;
    if (onHotReload != nullptr && runtime.GetModuleManager().IsModuleCallable(modId)) {
        onHotReload->AddRef();
        created->AddRef();
        runtime.GetModuleManager().EnterModuleInvocation(modId);
        ExecutionResult res = runtime.GetContextPool().ExecuteFunction(
            *onHotReload, modId, false, [created](asIScriptContext& ctx) { ctx.SetObject(created); });
        runtime.GetModuleManager().ExitModuleInvocation(modId);
        created->Release();
        onHotReload->Release();
        if (res.status != ExecutionStatus::Ok) {
            runtime.GetHost().LogError("[hl_as][hot-reload] OnHotReload failed: " + res.diagnostic);
        }
        runtime.GetModuleManager().FlushPendingUnloads();
    }
}

bool ScriptEntityRegistry::HasEntityClass(const std::string& classname) const noexcept {
    return FindActiveClass(classname) != nullptr;
}

std::size_t ScriptEntityRegistry::GetClassCount() const noexcept {
    std::size_t n = 0;
    for (const EntityClassEntry& entry : m_classes) {
        if (!entry.removed) {
            ++n;
        }
    }
    return n;
}

std::size_t ScriptEntityRegistry::GetInstanceCount() const noexcept {
    return m_instances.size();
}

PendingEntityClasses* ScriptEntityRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingEntityClasses& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

EntityClassEntry* ScriptEntityRegistry::FindActiveClass(const std::string& classname) noexcept {
    for (EntityClassEntry& entry : m_classes) {
        if (!entry.removed && entry.classname == classname) {
            return &entry;
        }
    }
    return nullptr;
}

const EntityClassEntry* ScriptEntityRegistry::FindActiveClass(const std::string& classname) const noexcept {
    for (const EntityClassEntry& entry : m_classes) {
        if (!entry.removed && entry.classname == classname) {
            return &entry;
        }
    }
    return nullptr;
}

void ScriptEntityRegistry::ReleaseRecord(ScriptEntityInstance& rec) noexcept {
    if (rec.scriptObj != nullptr) {
        rec.scriptObj->Release();
        rec.scriptObj = nullptr;
    }
    if (rec.typeInfo != nullptr) {
        rec.typeInfo->Release();
        rec.typeInfo = nullptr;
    }
}

void ScriptEntityRegistry::RecordEdictIndex(int edictIndex, std::size_t instanceIdx) {
    if (edictIndex < 0) {
        return;
    }
    const auto idx = static_cast<std::size_t>(edictIndex);
    if (idx >= m_edictToInstance.size()) {
        m_edictToInstance.resize(idx + 1, kInvalidInstanceIdx);
    }
    m_edictToInstance[idx] = instanceIdx;
}

void ScriptEntityRegistry::RebuildEdictIndex() noexcept {
    std::fill(m_edictToInstance.begin(), m_edictToInstance.end(), kInvalidInstanceIdx);
    for (std::size_t i = 0; i < m_instances.size(); ++i) {
        const ScriptEntityInstance& rec = m_instances[i];
        if (rec.isOverrideReceiver && rec.handle.edictIndex >= 0) {
            const auto ei = static_cast<std::size_t>(rec.handle.edictIndex);
            if (ei >= m_edictToInstance.size()) {
                m_edictToInstance.resize(ei + 1, kInvalidInstanceIdx);
            }
            m_edictToInstance[ei] = i;
        }
    }
}

void ScriptEntityRegistry::CompactClasses() noexcept {
    auto writeIt = m_classes.begin();
    for (auto it = m_classes.begin(); it != m_classes.end(); ++it) {
        if (it->removed) {
            if (it->factory != nullptr) {
                it->factory->Release();
                it->factory = nullptr;
            }
            if (it->typeInfo != nullptr) {
                it->typeInfo->Release();
                it->typeInfo = nullptr;
            }
        } else {
            if (writeIt != it) {
                *writeIt = std::move(*it);
            }
            ++writeIt;
        }
    }
    m_classes.erase(writeIt, m_classes.end());
}

} // namespace hl::scripting

#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <angelscript.h>

#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

class ScriptRuntime;

struct KeyValuePropertySpec {
    std::string keyName;
    int propIndex = -1;
    int typeId = 0;
    bool hasRange = false;
    double minVal = 0.0;
    double maxVal = 0.0;
};

struct SaveFieldSpec {
    std::string name;
    int propIndex = -1;
    int typeId = 0;
};

using SavedFieldValue = std::variant<int, float, bool, std::string, Vec3Value>;
using EntityFieldSnapshot = std::unordered_map<std::string, SavedFieldValue>;

struct TypeSaveFieldsEntry {
    std::uint64_t moduleId = 0;
    asITypeInfo* typeInfo = nullptr;
    std::vector<SaveFieldSpec> fields;
};

struct EntityClassEntry {
    std::uint64_t moduleId = 0;
    std::string classname;
    asITypeInfo* typeInfo = nullptr;
    asIScriptFunction* factory = nullptr;
    std::vector<KeyValuePropertySpec> keyValues;
    bool removed = false;
};

struct PendingEntityClasses {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<EntityClassEntry> entries;
    std::vector<TypeSaveFieldsEntry> saveFields;

    void Clear() noexcept;
};

struct ScriptEntityInstance {
    std::uint64_t id = 0;
    std::uint64_t moduleId = 0;
    EntityHandle handle;
    asITypeInfo* typeInfo = nullptr;
    asIScriptObject* scriptObj = nullptr;
    bool isOverrideReceiver = false;
};

class ScriptEntityRegistry {
public:
    ~ScriptEntityRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterEntityClass(std::uint64_t moduleId, bool isLoading, const std::string& classname,
                             asITypeInfo* typeInfo, asIScriptFunction* factory,
                             std::vector<KeyValuePropertySpec> keyValues, std::string& outError);

    asIScriptObject* CreateEntityInstance(ScriptRuntime& runtime, const std::string& classname, EntityHandle handle);

    asIScriptObject* FindOrCreateOverrideReceiver(ScriptRuntime& runtime, std::uint64_t moduleId,
                                                  asITypeInfo* overrideType, asIScriptFunction* factory,
                                                  EntityHandle handle);

    asIScriptObject* FindOverrideReceiverByEdict(EntityHandle handle, std::uint64_t moduleId,
                                                 asITypeInfo* overrideType) const noexcept;

    bool ApplyKeyValue(ScriptRuntime& runtime, EntityHandle handle, const std::string& key, const std::string& value,
                       std::string& outError);

    bool ReleaseInstanceByHandle(EntityHandle handle) noexcept;
    void InvalidateEdict(int edictIndex) noexcept;
    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearInstances() noexcept;
    void ClearProxies() noexcept;
    void ClearAll() noexcept;

    asIScriptObject* GetOrCreateEntityProxy(ScriptRuntime& runtime, EntityHandle handle, bool wantPlayer);
    asIScriptObject* GetAttachedInstanceByEdict(EntityHandle handle) const noexcept;

    bool HasEntityClass(const std::string& classname) const noexcept;
    std::size_t GetClassCount() const noexcept;
    std::size_t GetInstanceCount() const noexcept;

    bool RegisterSaveFields(std::uint64_t moduleId, bool isLoading, asITypeInfo* typeInfo,
                            std::vector<SaveFieldSpec> fields, std::string& outError);
    EntityFieldSnapshot CaptureSaveFields(asIScriptEngine& engine, asIScriptObject& obj) const;
    std::size_t RestoreSaveFields(asIScriptEngine& engine, asIScriptObject& obj, const EntityFieldSnapshot& snap) const;

    static bool InjectEdictHandle(asIScriptEngine& engine, asIScriptObject* obj, EntityHandle handle) noexcept;

private:
    PendingEntityClasses* FindStaging(std::uint64_t moduleId) noexcept;
    EntityClassEntry* FindActiveClass(const std::string& classname) noexcept;
    const EntityClassEntry* FindActiveClass(const std::string& classname) const noexcept;
    void ReleaseRecord(ScriptEntityInstance& rec) noexcept;
    void CompactClasses() noexcept;
    void RebuildEdictIndex() noexcept;
    void RecordEdictIndex(int edictIndex, std::size_t instanceIdx);

    struct ProxySlot {
        int serial = -1;
        std::uint64_t epoch = 0;
        std::uint32_t slotGen = 0;
        asIScriptObject* entityProxy = nullptr;
        asIScriptObject* playerProxy = nullptr;
    };

    static constexpr std::size_t kInvalidInstanceIdx = static_cast<std::size_t>(-1);
    std::vector<EntityClassEntry> m_classes;
    std::vector<TypeSaveFieldsEntry> m_saveFields;
    std::vector<PendingEntityClasses> m_staging;
    std::vector<ScriptEntityInstance> m_instances;
    std::vector<std::size_t> m_edictToInstance;
    std::vector<ProxySlot> m_proxyCache;
    std::uint64_t m_nextInstanceId = 1;
};

} // namespace hl::scripting

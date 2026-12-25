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
    std::size_t CaptureModuleStateForReload(asIScriptEngine& engine, std::uint64_t moduleId,
                                            std::uint64_t targetModuleId);
    void GetReloadStats(std::size_t& outEntities, std::size_t& outFields) const noexcept;
    std::size_t GetPendingReloadCount() const noexcept;

    static bool InjectEdictHandle(asIScriptEngine& engine, asIScriptObject* obj, EntityHandle handle) noexcept;

private:
    struct EntityHandleKey {
        int edictIndex = -1;
        int serialNumber = 0;
        std::uint64_t mapEpoch = 0;
        std::uint32_t slotGeneration = 0;

        bool operator==(const EntityHandleKey& rhs) const noexcept {
            return edictIndex == rhs.edictIndex && serialNumber == rhs.serialNumber && mapEpoch == rhs.mapEpoch &&
                   slotGeneration == rhs.slotGeneration;
        }
    };

    struct EntityHandleKeyHash {
        std::size_t operator()(const EntityHandleKey& k) const noexcept {
            std::size_t h = static_cast<std::size_t>(k.edictIndex) * 2654435761u;
            h ^= static_cast<std::size_t>(k.serialNumber) * 40503u + (h << 6) + (h >> 2);
            h ^= static_cast<std::size_t>(k.mapEpoch) + 0x9e3779b9u + (h << 6) + (h >> 2);
            h ^= static_cast<std::size_t>(k.slotGeneration) + 0x9e3779b9u + (h << 6) + (h >> 2);
            return h;
        }
    };

    struct PendingReloadSnapshot {
        std::uint64_t targetModuleId = 0;
        std::string typeName;
        EntityFieldSnapshot fields;
    };

    static EntityHandleKey KeyOf(const EntityHandle& handle) noexcept {
        return EntityHandleKey{handle.edictIndex, handle.serialNumber, handle.GetMapEpoch(), handle.slotGeneration};
    }

    void ApplyPendingReloadState(ScriptRuntime& runtime, std::uint64_t modId, const EntityHandle& handle,
                                 asIScriptObject* created);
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
    std::unordered_map<EntityHandleKey, PendingReloadSnapshot, EntityHandleKeyHash> m_pendingReloadState;
    std::size_t m_reloadRestoredEntities = 0;
    std::size_t m_reloadRestoredFields = 0;
    std::uint64_t m_nextInstanceId = 1;
};

} // namespace hl::scripting

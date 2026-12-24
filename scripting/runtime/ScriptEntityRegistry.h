#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <angelscript.h>

#include "scripting/runtime/EntityHandle.h"

namespace hl::scripting {

class ScriptRuntime;

class CBaseMonsterAdapter {
public:
    CBaseMonsterAdapter(ScriptRuntime* runtime, EntityHandle handle) noexcept;

    void AddRef() noexcept;
    void Release() noexcept;
    void Detach() noexcept;

    bool IsValid() const noexcept;
    EntityHandle GetHandle() const noexcept;
    std::string GetClassname() const;
    int Classify() const noexcept;
    bool IsAlive() const noexcept;
    int ApplyTakeDamage(float damage, int bitsDamageType);

private:
    ~CBaseMonsterAdapter() = default;

    std::atomic<int> m_refCount{1};
    ScriptRuntime* m_runtime = nullptr;
    EntityHandle m_handle;
};

class CBasePlayerWeaponAdapter {
public:
    CBasePlayerWeaponAdapter(ScriptRuntime* runtime, EntityHandle handle) noexcept;

    void AddRef() noexcept;
    void Release() noexcept;
    void Detach() noexcept;

    bool IsValid() const noexcept;
    EntityHandle GetHandle() const noexcept;
    std::string GetClassname() const;
    int PrimaryAmmoIndex() const noexcept;
    int GetItemSlot() const noexcept;
    bool CanDeploy() const noexcept;
    bool IsUseable() const noexcept;

private:
    ~CBasePlayerWeaponAdapter() = default;

    std::atomic<int> m_refCount{1};
    ScriptRuntime* m_runtime = nullptr;
    EntityHandle m_handle;
};

enum class EntityFactoryKind {
    Monster = 0,
    Weapon = 1
};

struct FactoryEntry {
    std::uint64_t moduleId = 0;
    std::string name;
    EntityFactoryKind kind = EntityFactoryKind::Monster;
    asIScriptFunction* func = nullptr;
    bool removed = false;
};

struct PendingFactories {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<FactoryEntry> entries;

    void Clear() noexcept;
};

struct ScriptEntityInstance {
    std::uint64_t id = 0;
    std::uint64_t moduleId = 0;
    EntityFactoryKind kind = EntityFactoryKind::Monster;
    EntityHandle handle;
    asIScriptObject* scriptObj = nullptr;
    CBaseMonsterAdapter* monsterAdapter = nullptr;
    CBasePlayerWeaponAdapter* weaponAdapter = nullptr;
};

class ScriptEntityRegistry {
public:
    ~ScriptEntityRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterFactory(
        std::uint64_t moduleId,
        bool isLoading,
        const std::string& name,
        EntityFactoryKind kind,
        asIScriptFunction* func);

    asIScriptObject* CreateInstance(
        ScriptRuntime& runtime,
        const std::string& name,
        EntityFactoryKind kind,
        EntityHandle handle);

    bool ReleaseInstanceByHandle(EntityHandle handle) noexcept;
    void InvalidateEdict(int edictIndex) noexcept;
    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearInstances() noexcept;
    void ClearAll() noexcept;

    std::size_t GetFactoryCount() const noexcept;
    std::size_t GetInstanceCount() const noexcept;

private:
    PendingFactories* FindStaging(std::uint64_t moduleId) noexcept;
    void ReleaseRecord(ScriptEntityInstance& rec) noexcept;
    void CompactFactories() noexcept;

    std::vector<FactoryEntry> m_factories;
    std::vector<PendingFactories> m_staging;
    std::vector<ScriptEntityInstance> m_instances;
    std::uint64_t m_nextInstanceId = 1;
};

}

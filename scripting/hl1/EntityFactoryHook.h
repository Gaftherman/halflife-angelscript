#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <angelscript.h>

namespace hl::scripting {

enum class EntityVirtualSlot : std::uint32_t {
    Spawn = 0,
    Precache,
    KeyValue,
    SetYawSpeed,
    Classify,
    ISoundMask,
    IRelationship,
    GetGunPosition,
    HandleAnimEvent,
    FCanCheckAttacks,
    CheckMeleeAttack1,
    CheckRangeAttack1,
    CheckRangeAttack2,
    CheckAmmo,
    SetActivity,
    StartTask,
    RunTask,
    DeathSound,
    PainSound,
    IdleSound,
    PrescheduleThink,
    GibMonster,
    GetSchedule,
    GetScheduleOfType,
    TraceAttack,
    TakeDamage,
    GetItemInfo,
    Deploy,
    Holster,
    CanDeploy,
    CanHolster,
    PrimaryAttack,
    SecondaryAttack,
    Reload,
    WeaponIdle,
    ItemPostFrame,
    AddToPlayer,
    UseDecrement,
    Think,
    Use,
    Touch,
    Blocked,
    ObjectCaps,
    Killed,
    MyTouch,
    Respawn,
    AddAmmo,
    TakeHealth,
    FBecomeProne,
    AlertSound,
    AttackSound,
    Move,
    Stop,
    Count
};
static_assert(static_cast<std::size_t>(EntityVirtualSlot::Count) <= 64, "EntityVirtualSlot mask overflow");

struct ReplacedEntityVTable {
    static constexpr std::size_t kSlotCount = static_cast<std::size_t>(EntityVirtualSlot::Count);
    std::array<asIScriptFunction*, kSlotCount> methods{};

    asIScriptFunction* Get(EntityVirtualSlot slot) const noexcept {
        return methods[static_cast<std::size_t>(slot)];
    }

    void RetainAll() noexcept;
    void ReleaseAll() noexcept;
};

struct EntityReplacementEntry {
    std::uint64_t moduleId = 0;
    std::string mapClassname;
    std::string baseClassname;
    asITypeInfo* scriptType = nullptr;
    asIScriptFunction* factory = nullptr;
    ReplacedEntityVTable vtable;
};

struct PendingEntityReplacements {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<EntityReplacementEntry> entries;

    void Clear() noexcept;
};

class EntityFactoryHook {
public:
    ~EntityFactoryHook();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterReplacement(std::uint64_t moduleId, bool isLoading, const std::string& mapClassname,
                             const std::string& baseClassname, asITypeInfo* scriptType, asIScriptFunction* factory,
                             std::string& outError);

    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearAll() noexcept;

    bool HasReplacements() const noexcept {
        return m_activeCount.load(std::memory_order_relaxed) != 0u;
    }

    std::uint64_t GetGeneration() const noexcept {
        return m_generation.load(std::memory_order_acquire);
    }

    const EntityReplacementEntry* Find(std::string_view mapClassname) const noexcept;
    const EntityReplacementEntry* Find(const char* mapClassname) const noexcept;
    std::size_t GetCount() const noexcept {
        return m_active.size();
    }

    static void ResolveVTable(asITypeInfo& type, ReplacedEntityVTable& outVTable) noexcept;

private:
    struct TransparentHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }
        std::size_t operator()(const std::string& s) const noexcept {
            return std::hash<std::string_view>{}(s);
        }
    };

    static void Retain(EntityReplacementEntry& e) noexcept;
    static void Release(EntityReplacementEntry& e) noexcept;
    PendingEntityReplacements* FindStaging(std::uint64_t moduleId) noexcept;

    std::unordered_map<std::string, EntityReplacementEntry, TransparentHash, std::equal_to<>> m_active;
    std::vector<PendingEntityReplacements> m_staging;
    std::atomic<std::size_t> m_activeCount{0};
    std::atomic<std::uint64_t> m_generation{1};
};

} // namespace hl::scripting

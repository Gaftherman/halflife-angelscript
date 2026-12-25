#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <angelscript.h>

#include "scripting/hl1/ScriptEntityRegistry.h"

namespace hl::scripting {

class ScriptRuntime;

enum class GameRulesSlot : std::uint32_t {
#define HL_GAMERULES_SLOT(slotName, asDecl) slotName,
#include "scripting/hl1/hl1_gamerules_slots.def"
    Count
};

struct GameRulesVTable {
    static constexpr std::size_t kSlotCount = static_cast<std::size_t>(GameRulesSlot::Count);
    std::array<asIScriptFunction*, kSlotCount> methods{};
    asIScriptFunction* onHotReload = nullptr;

    asIScriptFunction* Get(GameRulesSlot slot) const noexcept {
        return methods[static_cast<std::size_t>(slot)];
    }

    void RetainAll() noexcept;
    void ReleaseAll() noexcept;
};

struct GameRulesEntry {
    std::uint64_t moduleId = 0;
    std::string className;
    asITypeInfo* scriptType = nullptr;
    asIScriptFunction* factory = nullptr;
    GameRulesVTable vtable;
    bool valid = false;

    void Retain() noexcept;
    void Release() noexcept;
};

class ScriptGameRulesRegistry {
public:
    ~ScriptGameRulesRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterGameRules(std::uint64_t moduleId, bool isLoading, asITypeInfo* scriptType, asIScriptFunction* factory,
                           std::string& outError);

    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ReleaseInstance() noexcept;
    void ClearAll() noexcept;

    bool HasActive() const noexcept {
        return m_hasActive.load(std::memory_order_relaxed);
    }

    std::uint64_t GetGeneration() const noexcept {
        return m_generation.load(std::memory_order_acquire);
    }

    std::uint64_t GetActiveModuleId() const noexcept {
        return m_active.valid ? m_active.moduleId : 0;
    }

    const GameRulesEntry* GetActive() const noexcept {
        return m_active.valid ? &m_active : nullptr;
    }

    asIScriptFunction* GetSlot(GameRulesSlot slot) const noexcept {
        return m_active.valid ? m_active.vtable.Get(slot) : nullptr;
    }

    asIScriptObject* EnsureInstance(ScriptRuntime& runtime);

    std::size_t CaptureStateForReload(asIScriptEngine& engine, ScriptEntityRegistry& entities,
                                      std::uint64_t replaceModuleId, std::uint64_t targetModuleId);

    std::size_t GetReloadRestoredFields() const noexcept {
        return m_reloadRestoredFields;
    }

    bool HasPendingReloadSnapshot() const noexcept {
        return m_hasPendingReloadSnapshot;
    }

    static void ResolveVTable(asITypeInfo& type, GameRulesVTable& outVTable) noexcept;

private:
    struct PendingEntry {
        std::uint64_t moduleId = 0;
        std::uint64_t replaceModuleId = 0;
        GameRulesEntry entry;
    };

    PendingEntry* FindStaging(std::uint64_t moduleId) noexcept;

    GameRulesEntry m_active;
    asIScriptObject* m_instance = nullptr;
    std::vector<PendingEntry> m_staging;
    bool m_hasPendingReloadSnapshot = false;
    std::uint64_t m_pendingReloadTargetModuleId = 0;
    EntityFieldSnapshot m_pendingReloadSnapshot;
    std::size_t m_reloadRestoredFields = 0;
    std::atomic<bool> m_hasActive{false};
    std::atomic<std::uint64_t> m_generation{1};
};

} // namespace hl::scripting

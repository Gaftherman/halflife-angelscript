#include "scripting/core/HookTable.h"

#include <array>
#include <atomic>

namespace hl::scripting {

namespace {

std::array<std::atomic<std::uint8_t>, HookTable::kMaxHooks> g_activeFlags{};
std::atomic<EntitySpawnCallback> g_spawnCb{nullptr};
std::atomic<void*> g_spawnUserData{nullptr};

} // namespace

void HookTable::ResetAll() noexcept {
    for (auto& slot : g_activeFlags) {
        slot.store(0, std::memory_order_release);
    }
}

void HookTable::SetActive(int hookId, bool active) noexcept {
    if (hookId < 0 || static_cast<std::size_t>(hookId) >= kMaxHooks) {
        return;
    }
    g_activeFlags[static_cast<std::size_t>(hookId)].store(active ? 1u : 0u, std::memory_order_release);
}

bool HookTable::IsActive(int hookId) noexcept {
    if (hookId < 0 || static_cast<std::size_t>(hookId) >= kMaxHooks) {
        return false;
    }
    return g_activeFlags[static_cast<std::size_t>(hookId)].load(std::memory_order_relaxed) != 0u;
}

int HookTable::GetActiveCount() noexcept {
    int count = 0;
    for (const auto& slot : g_activeFlags) {
        if (slot.load(std::memory_order_relaxed) != 0u) {
            ++count;
        }
    }
    return count;
}

void HookTable::SetEntitySpawnCallback(EntitySpawnCallback cb, void* userData) noexcept {
    g_spawnUserData.store(userData, std::memory_order_release);
    g_spawnCb.store(cb, std::memory_order_release);
}

int HookTable::TrySpawnEntity(const char* mapClassname, entvars_s* pev) {
    const EntitySpawnCallback cb = g_spawnCb.load(std::memory_order_acquire);
    if (cb == nullptr || mapClassname == nullptr || pev == nullptr) {
        return 0;
    }
    return cb(mapClassname, pev, g_spawnUserData.load(std::memory_order_acquire));
}

} // namespace hl::scripting

extern "C" {

int HL_Script_IsHookActive(int hookId) {
    return hl::scripting::HookTable::IsActive(hookId) ? 1 : 0;
}

void HL_Script_SetHookActive(int hookId, int active) {
    hl::scripting::HookTable::SetActive(hookId, active != 0);
}

int HL_Script_TrySpawnEntity(const char* mapClassname, struct entvars_s* pev) {
    return hl::scripting::HookTable::TrySpawnEntity(mapClassname, pev);
}
}

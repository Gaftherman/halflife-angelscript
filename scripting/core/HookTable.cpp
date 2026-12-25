#include "scripting/core/HookTable.h"

#include <array>
#include <atomic>
#include <mutex>

namespace hl::scripting {

namespace hook_table_detail {

std::array<std::atomic<std::uint8_t>, HookTable::kMaxHooks> g_activeFlags{};
std::mutex g_spawnMutex;
EntitySpawnCallback g_spawnCb = nullptr;
void* g_spawnUserData = nullptr;

} // namespace hook_table_detail
using namespace hook_table_detail;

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
    std::lock_guard<std::mutex> lock(g_spawnMutex);
    g_spawnCb = cb;
    g_spawnUserData = userData;
}

int HookTable::TrySpawnEntity(const char* mapClassname, entvars_s* pev) {
    EntitySpawnCallback cb = nullptr;
    void* userData = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_spawnMutex);
        cb = g_spawnCb;
        userData = g_spawnUserData;
    }
    if (cb == nullptr || mapClassname == nullptr || pev == nullptr) {
        return 0;
    }
    return cb(mapClassname, pev, userData);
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

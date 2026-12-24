#pragma once

#include <cstddef>
#include <cstdint>

struct entvars_s;

namespace hl::scripting {

using EntitySpawnCallback = int (*)(const char* mapClassname, entvars_s* pev, void* userData);

class HookTable {
public:
    static constexpr std::size_t kMaxHooks = 256;

    static void ResetAll() noexcept;
    static void SetActive(int hookId, bool active) noexcept;
    static bool IsActive(int hookId) noexcept;
    static int GetActiveCount() noexcept;

    static void SetEntitySpawnCallback(EntitySpawnCallback cb, void* userData) noexcept;
    static int TrySpawnEntity(const char* mapClassname, entvars_s* pev);
};

} // namespace hl::scripting

extern "C" {
int HL_Script_IsHookActive(int hookId);
void HL_Script_SetHookActive(int hookId, int active);
int HL_Script_TrySpawnEntity(const char* mapClassname, struct entvars_s* pev);
}

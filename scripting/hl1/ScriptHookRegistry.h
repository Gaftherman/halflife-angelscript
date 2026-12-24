#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <angelscript.h>

namespace hl::scripting {

enum class HookType : int {
    MapPrecache = 0,
    ServerActivate = 1,
    StartFrame = 2,
    EntitySpawn = 3,
    ClientConnect = 4,
    ClientPutInServer = 5,
    ClientDisconnect = 6,
    ServerDeactivate = 7
};

enum class CommandScope : int { ServerOnly = 0, ClientAllowed = 1 };

struct HookEntry {
    std::uint64_t moduleId = 0;
    HookType type = HookType::StartFrame;
    asIScriptFunction* func = nullptr;
    bool removed = false;
};

struct CommandEntry {
    std::uint64_t moduleId = 0;
    std::string name;
    CommandScope scope = CommandScope::ServerOnly;
    asIScriptFunction* func = nullptr;
    bool removed = false;
};

struct PendingRegistrations {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<HookEntry> hooks;
    std::vector<CommandEntry> commands;

    void Clear() noexcept;
};

struct RegistryCounts {
    std::size_t hooks = 0;
    std::size_t commands = 0;
    std::size_t stagedHooks = 0;
    std::size_t stagedCommands = 0;
};

class ScriptHookRegistry {
public:
    ~ScriptHookRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterHook(std::uint64_t moduleId, bool isLoading, HookType type, asIScriptFunction* func);
    bool UnregisterHook(std::uint64_t moduleId, bool isLoading, HookType type, asIScriptFunction* func);

    bool RegisterCommand(std::uint64_t moduleId, bool isLoading, const std::string& name, CommandScope scope,
                         asIScriptFunction* func);
    bool UnregisterCommand(std::uint64_t moduleId, bool isLoading, const std::string& name);

    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearAll() noexcept;

    std::vector<HookEntry> SnapshotHooks(HookType type) const;
    bool FindCommand(const std::string& name, CommandScope callerScope, CommandEntry& outEntry) const;

    void EnterDispatch() noexcept;
    void ExitDispatch() noexcept;
    std::size_t GetDispatchDepth() const noexcept;
    RegistryCounts GetCounts() const noexcept;

private:
    PendingRegistrations* FindStaging(std::uint64_t moduleId) noexcept;
    void Compact() noexcept;
    static std::string NormalizeCommandName(const std::string& name);

    std::vector<HookEntry> m_hooks;
    std::vector<CommandEntry> m_commands;
    std::vector<PendingRegistrations> m_staging;
    std::size_t m_dispatchDepth = 0;
};

} // namespace hl::scripting

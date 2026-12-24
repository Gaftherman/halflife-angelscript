#include "scripting/hl1/ScriptHookRegistry.h"

#include <algorithm>
#include <cctype>

namespace hl::scripting {

void PendingRegistrations::Clear() noexcept {
    for (HookEntry& entry : hooks) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    for (CommandEntry& entry : commands) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    hooks.clear();
    commands.clear();
}

ScriptHookRegistry::~ScriptHookRegistry() {
    ClearAll();
}

void ScriptHookRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingRegistrations pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void ScriptHookRegistry::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            it->Clear();
            m_staging.erase(it);
            return;
        }
    }
}

void ScriptHookRegistry::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    if (replaceModuleId != 0) {
        RemoveModule(replaceModuleId);
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        for (HookEntry& entry : it->hooks) {
            if (!entry.removed && entry.func != nullptr) {
                m_hooks.push_back(entry);
                entry.func = nullptr;
            }
        }
        for (CommandEntry& entry : it->commands) {
            if (!entry.removed && entry.func != nullptr) {
                bool conflict = false;
                for (const CommandEntry& existing : m_commands) {
                    if (!existing.removed && existing.name == entry.name && existing.moduleId != stagingModuleId &&
                        existing.moduleId != replaceModuleId) {
                        conflict = true;
                        break;
                    }
                }
                if (conflict) {
                    entry.func->Release();
                    entry.func = nullptr;
                    continue;
                }
                for (CommandEntry& existing : m_commands) {
                    if (!existing.removed && existing.name == entry.name) {
                        existing.removed = true;
                    }
                }
                m_commands.push_back(std::move(entry));
                entry.func = nullptr;
            }
        }
        it->Clear();
        m_staging.erase(it);
        break;
    }

    if (m_dispatchDepth == 0) {
        Compact();
    }
}

bool ScriptHookRegistry::RegisterHook(std::uint64_t moduleId, bool isLoading, HookType type, asIScriptFunction* func) {
    if (moduleId == 0 || func == nullptr) {
        return false;
    }

    auto& list = isLoading ? [&]() -> std::vector<HookEntry>& {
        PendingRegistrations* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        return st->hooks;
    }()
        : m_hooks;

    for (const HookEntry& entry : list) {
        if (!entry.removed && entry.moduleId == moduleId && entry.type == type && entry.func == func) {
            return true;
        }
    }

    func->AddRef();
    HookEntry entry;
    entry.moduleId = moduleId;
    entry.type = type;
    entry.func = func;
    entry.removed = false;
    list.push_back(entry);
    return true;
}

bool ScriptHookRegistry::UnregisterHook(std::uint64_t moduleId, bool isLoading, HookType type,
                                        asIScriptFunction* func) {
    if (moduleId == 0 || func == nullptr) {
        return false;
    }

    std::vector<HookEntry>* list = &m_hooks;
    if (isLoading) {
        PendingRegistrations* st = FindStaging(moduleId);
        if (st == nullptr) {
            return false;
        }
        list = &st->hooks;
    }

    bool found = false;
    for (HookEntry& entry : *list) {
        if (!entry.removed && entry.moduleId == moduleId && entry.type == type && entry.func == func) {
            entry.removed = true;
            found = true;
        }
    }

    if (found && !isLoading && m_dispatchDepth == 0) {
        Compact();
    }
    return found;
}

bool ScriptHookRegistry::RegisterCommand(std::uint64_t moduleId, bool isLoading, const std::string& name,
                                         CommandScope scope, asIScriptFunction* func) {
    if (moduleId == 0 || func == nullptr) {
        return false;
    }
    const std::string normalized = NormalizeCommandName(name);
    if (normalized.empty() || normalized.rfind("as_", 0) == 0) {
        return false;
    }

    std::vector<CommandEntry>* list = &m_commands;
    std::uint64_t allowedOwnerId = moduleId;
    if (isLoading) {
        PendingRegistrations* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        allowedOwnerId = st->replaceModuleId;
        list = &st->commands;
    }

    for (const CommandEntry& existing : m_commands) {
        if (!existing.removed && existing.name == normalized && existing.moduleId != moduleId &&
            existing.moduleId != allowedOwnerId) {
            return false;
        }
    }

    for (CommandEntry& existing : *list) {
        if (!existing.removed && existing.name == normalized && existing.moduleId == moduleId) {
            if (existing.func != func) {
                func->AddRef();
                existing.func->Release();
                existing.func = func;
            }
            existing.scope = scope;
            return true;
        }
    }

    func->AddRef();
    CommandEntry entry;
    entry.moduleId = moduleId;
    entry.name = normalized;
    entry.scope = scope;
    entry.func = func;
    entry.removed = false;
    list->push_back(std::move(entry));
    return true;
}

bool ScriptHookRegistry::UnregisterCommand(std::uint64_t moduleId, bool isLoading, const std::string& name) {
    const std::string normalized = NormalizeCommandName(name);
    if (moduleId == 0 || normalized.empty()) {
        return false;
    }

    std::vector<CommandEntry>* list = &m_commands;
    if (isLoading) {
        PendingRegistrations* st = FindStaging(moduleId);
        if (st == nullptr) {
            return false;
        }
        list = &st->commands;
    }

    bool found = false;
    for (CommandEntry& entry : *list) {
        if (!entry.removed && entry.moduleId == moduleId && entry.name == normalized) {
            entry.removed = true;
            found = true;
        }
    }

    if (found && !isLoading && m_dispatchDepth == 0) {
        Compact();
    }
    return found;
}

void ScriptHookRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);
    for (HookEntry& entry : m_hooks) {
        if (entry.moduleId == moduleId) {
            entry.removed = true;
        }
    }
    for (CommandEntry& entry : m_commands) {
        if (entry.moduleId == moduleId) {
            entry.removed = true;
        }
    }
    if (m_dispatchDepth == 0) {
        Compact();
    }
}

void ScriptHookRegistry::ClearAll() noexcept {
    for (PendingRegistrations& st : m_staging) {
        st.Clear();
    }
    m_staging.clear();
    for (HookEntry& entry : m_hooks) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    m_hooks.clear();
    for (CommandEntry& entry : m_commands) {
        if (entry.func != nullptr) {
            entry.func->Release();
            entry.func = nullptr;
        }
    }
    m_commands.clear();
}

std::vector<HookEntry> ScriptHookRegistry::SnapshotHooks(HookType type) const {
    std::vector<HookEntry> out;
    for (const HookEntry& entry : m_hooks) {
        if (!entry.removed && entry.type == type && entry.func != nullptr) {
            out.push_back(entry);
        }
    }
    return out;
}

bool ScriptHookRegistry::FindCommand(const std::string& name, CommandScope callerScope, CommandEntry& outEntry) const {
    const std::string normalized = NormalizeCommandName(name);
    if (normalized.empty()) {
        return false;
    }
    for (const CommandEntry& entry : m_commands) {
        if (entry.removed || entry.name != normalized || entry.func == nullptr) {
            continue;
        }
        if (callerScope == CommandScope::ClientAllowed && entry.scope != CommandScope::ClientAllowed) {
            return false;
        }
        outEntry = entry;
        return true;
    }
    return false;
}

void ScriptHookRegistry::EnterDispatch() noexcept {
    ++m_dispatchDepth;
}

void ScriptHookRegistry::ExitDispatch() noexcept {
    if (m_dispatchDepth > 0) {
        --m_dispatchDepth;
    }
    if (m_dispatchDepth == 0) {
        Compact();
    }
}

std::size_t ScriptHookRegistry::GetDispatchDepth() const noexcept {
    return m_dispatchDepth;
}

RegistryCounts ScriptHookRegistry::GetCounts() const noexcept {
    RegistryCounts c;
    for (const HookEntry& entry : m_hooks) {
        if (!entry.removed) {
            ++c.hooks;
        }
    }
    for (const CommandEntry& entry : m_commands) {
        if (!entry.removed) {
            ++c.commands;
        }
    }
    for (const PendingRegistrations& st : m_staging) {
        for (const HookEntry& entry : st.hooks) {
            if (!entry.removed) {
                ++c.stagedHooks;
            }
        }
        for (const CommandEntry& entry : st.commands) {
            if (!entry.removed) {
                ++c.stagedCommands;
            }
        }
    }
    return c;
}

PendingRegistrations* ScriptHookRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingRegistrations& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

void ScriptHookRegistry::Compact() noexcept {
    auto hookWrite = m_hooks.begin();
    for (auto it = m_hooks.begin(); it != m_hooks.end(); ++it) {
        if (it->removed) {
            if (it->func != nullptr) {
                it->func->Release();
                it->func = nullptr;
            }
        } else {
            if (hookWrite != it) {
                *hookWrite = *it;
            }
            ++hookWrite;
        }
    }
    m_hooks.erase(hookWrite, m_hooks.end());

    auto cmdWrite = m_commands.begin();
    for (auto it = m_commands.begin(); it != m_commands.end(); ++it) {
        if (it->removed) {
            if (it->func != nullptr) {
                it->func->Release();
                it->func = nullptr;
            }
        } else {
            if (cmdWrite != it) {
                *cmdWrite = std::move(*it);
            }
            ++cmdWrite;
        }
    }
    m_commands.erase(cmdWrite, m_commands.end());
}

std::string ScriptHookRegistry::NormalizeCommandName(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char ch : name) {
        if (ch <= ' ') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

} // namespace hl::scripting

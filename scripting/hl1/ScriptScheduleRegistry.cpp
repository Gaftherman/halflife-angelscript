#include "scripting/hl1/ScriptScheduleRegistry.h"

namespace hl::scripting {

void ScriptScheduleRegistry::SetUnloadCallback(UnloadNotifyCallback cb) {
    m_unloadCb = std::move(cb);
}

void ScriptScheduleRegistry::RefreshPointers(ScriptScheduleEntry& entry) noexcept {
    entry.native.pTasklist = entry.tasks.empty() ? nullptr : entry.tasks.data();
    entry.native.cTasks = static_cast<int>(entry.tasks.size());
    entry.native.pName = entry.name.c_str();
}

ScriptScheduleRegistry::PendingSchedules* ScriptScheduleRegistry::FindStaging(std::uint64_t moduleId) noexcept {
    for (PendingSchedules& st : m_staging) {
        if (st.moduleId == moduleId) {
            return &st;
        }
    }
    return nullptr;
}

void ScriptScheduleRegistry::BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId) {
    AbortStaging(moduleId);
    PendingSchedules pending;
    pending.moduleId = moduleId;
    pending.replaceModuleId = replaceModuleId;
    m_staging.push_back(std::move(pending));
}

void ScriptScheduleRegistry::AbortStaging(std::uint64_t moduleId) noexcept {
    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId == moduleId) {
            m_staging.erase(it);
            return;
        }
    }
}

void ScriptScheduleRegistry::CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId) {
    if (replaceModuleId != 0) {
        RemoveModule(replaceModuleId);
    }

    for (auto it = m_staging.begin(); it != m_staging.end(); ++it) {
        if (it->moduleId != stagingModuleId) {
            continue;
        }
        for (auto& entry : it->entries) {
            if (!entry) {
                continue;
            }
            RefreshPointers(*entry);
            m_active[entry->id] = std::move(entry);
        }
        m_staging.erase(it);
        return;
    }
}

int ScriptScheduleRegistry::RegisterSchedule(std::uint64_t moduleId, bool isLoading, const std::string& name,
                                             const std::vector<ScriptTask>& tasks, int interruptMask, int soundMask,
                                             std::string& outError) {
    outError.clear();
    if (moduleId == 0 || name.empty() || tasks.empty()) {
        outError = "Invalid schedule registration";
        return -1;
    }

    for (const auto& [existingId, existing] : m_active) {
        (void)existingId;
        if (existing && existing->moduleId == moduleId && existing->name == name) {
            outError = "Duplicate schedule name in module: " + name;
            return -1;
        }
    }
    if (isLoading) {
        if (PendingSchedules* st = FindStaging(moduleId)) {
            for (const auto& existing : st->entries) {
                if (existing && existing->name == name) {
                    outError = "Duplicate staged schedule name in module: " + name;
                    return -1;
                }
            }
        }
    }

    auto entry = std::make_unique<ScriptScheduleEntry>();
    entry->id = m_nextId++;
    entry->moduleId = moduleId;
    entry->name = name;
    entry->tasks = tasks;
    entry->native.iInterruptMask = interruptMask;
    entry->native.iSoundMask = soundMask;
    RefreshPointers(*entry);
    const int id = entry->id;

    if (isLoading) {
        PendingSchedules* st = FindStaging(moduleId);
        if (st == nullptr) {
            BeginStaging(moduleId);
            st = FindStaging(moduleId);
        }
        st->entries.push_back(std::move(entry));
        return id;
    }

    m_active[id] = std::move(entry);
    return id;
}

const ScriptSchedule* ScriptScheduleRegistry::ResolveSchedule(int scheduleId) const noexcept {
    auto it = m_active.find(scheduleId);
    if (it == m_active.end() || !it->second) {
        return nullptr;
    }
    return &it->second->native;
}

bool ScriptScheduleRegistry::OwnsSchedulePointer(const void* ptr, std::uint64_t moduleId) const noexcept {
    if (ptr == nullptr) {
        return false;
    }
    for (const auto& kv : m_active) {
        if (kv.second && kv.second->moduleId == moduleId && &kv.second->native == ptr) {
            return true;
        }
    }
    return false;
}

bool ScriptScheduleRegistry::OwnsAnySchedulePointer(const void* ptr) const noexcept {
    if (ptr == nullptr) {
        return false;
    }
    for (const auto& kv : m_active) {
        if (kv.second && &kv.second->native == ptr) {
            return true;
        }
    }
    return false;
}

int ScriptScheduleRegistry::FindScheduleId(std::uint64_t moduleId, const std::string& name) const noexcept {
    for (const auto& kv : m_active) {
        if (kv.second && kv.second->moduleId == moduleId && kv.second->name == name) {
            return kv.first;
        }
    }
    return -1;
}

void ScriptScheduleRegistry::RemoveModule(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return;
    }
    AbortStaging(moduleId);

    bool hasAny = false;
    for (const auto& kv : m_active) {
        if (kv.second && kv.second->moduleId == moduleId) {
            hasAny = true;
            break;
        }
    }
    if (!hasAny) {
        return;
    }

    if (m_unloadCb) {
        try {
            m_unloadCb(moduleId);
        } catch (...) {
        }
    }

    for (auto it = m_active.begin(); it != m_active.end();) {
        if (it->second && it->second->moduleId == moduleId) {
            it = m_active.erase(it);
        } else {
            ++it;
        }
    }
}

void ScriptScheduleRegistry::ClearAll() noexcept {
    m_staging.clear();
    if (!m_active.empty() && m_unloadCb) {
        try {
            m_unloadCb(0);
        } catch (...) {
        }
    }
    m_active.clear();
}

} // namespace hl::scripting

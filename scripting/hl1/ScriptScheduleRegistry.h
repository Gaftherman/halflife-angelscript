#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace hl::scripting {

struct ScriptTask {
    int iTask = 0;
    float flData = 0.0f;
};

struct ScriptSchedule {
    ScriptTask* pTasklist = nullptr;
    int cTasks = 0;
    int iInterruptMask = 0;
    int iSoundMask = 0;
    const char* pName = nullptr;
};

struct ScriptScheduleEntry {
    int id = -1;
    std::uint64_t moduleId = 0;
    std::string name;
    std::vector<ScriptTask> tasks;
    ScriptSchedule native{};
};

class ScriptScheduleRegistry {
public:
    static constexpr int kFirstScriptScheduleId = 1000;

    using UnloadNotifyCallback = std::function<void(std::uint64_t moduleId)>;

    void SetUnloadCallback(UnloadNotifyCallback cb);

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    int RegisterSchedule(std::uint64_t moduleId, bool isLoading, const std::string& name,
                         const std::vector<ScriptTask>& tasks, int interruptMask, int soundMask, std::string& outError);

    const ScriptSchedule* ResolveSchedule(int scheduleId) const noexcept;
    bool OwnsSchedulePointer(const void* ptr, std::uint64_t moduleId) const noexcept;
    bool OwnsAnySchedulePointer(const void* ptr) const noexcept;
    int FindScheduleId(std::uint64_t moduleId, const std::string& name) const noexcept;

    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearAll() noexcept;

    std::size_t GetCount() const noexcept {
        return m_active.size();
    }

private:
    struct PendingSchedules {
        std::uint64_t moduleId = 0;
        std::uint64_t replaceModuleId = 0;
        std::vector<std::unique_ptr<ScriptScheduleEntry>> entries;
    };

    PendingSchedules* FindStaging(std::uint64_t moduleId) noexcept;
    static void RefreshPointers(ScriptScheduleEntry& entry) noexcept;

    std::unordered_map<int, std::unique_ptr<ScriptScheduleEntry>> m_active;
    std::vector<PendingSchedules> m_staging;
    UnloadNotifyCallback m_unloadCb;
    int m_nextId = kFirstScriptScheduleId;
};

} // namespace hl::scripting

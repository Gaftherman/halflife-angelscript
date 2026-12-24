#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <angelscript.h>

namespace hl::scripting {

struct EntityReplacementEntry {
    std::uint64_t moduleId = 0;
    std::string mapClassname;
    std::string baseClassname;
    asITypeInfo* scriptType = nullptr;
    asIScriptFunction* factory = nullptr;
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

    const EntityReplacementEntry* Find(const std::string& mapClassname) const noexcept;
    std::size_t GetCount() const noexcept {
        return m_active.size();
    }

private:
    static void Retain(EntityReplacementEntry& e) noexcept;
    static void Release(EntityReplacementEntry& e) noexcept;
    PendingEntityReplacements* FindStaging(std::uint64_t moduleId) noexcept;

    std::unordered_map<std::string, EntityReplacementEntry> m_active;
    std::vector<PendingEntityReplacements> m_staging;
    std::atomic<std::size_t> m_activeCount{0};
};

} // namespace hl::scripting

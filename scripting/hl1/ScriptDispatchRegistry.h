#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <angelscript.h>

#include "scripting/hl1/EntityHandle.h"

namespace hl::scripting {

class IGoldSrcHost;
class ScriptContextPool;
class ScriptEntVars;
class ScriptModuleManager;
class ScriptRuntime;

using ZombieTakeDamageOrigFn = int (*)(void* self, void* inflictor, void* attacker, float damage, int bitsDamageType);

enum class OriginalCallState { NotCalled = 0, InProgress = 1, Completed = 2 };

struct DispatchStats {
    std::uint64_t events = 0;
    std::uint64_t overrideCalls = 0;
    std::uint64_t originalCalls = 0;
    std::uint64_t fallbackCalls = 0;
    std::uint64_t duplicateOrigBlocked = 0;
    std::uint64_t reentryBlocked = 0;
    std::uint64_t expiredContextCalls = 0;
    std::uint64_t exceptions = 0;
    std::uint64_t timeouts = 0;
};

struct DispatchOverrideEntry {
    std::uint64_t moduleId = 0;
    std::string targetHookId;
    std::string name;
    int priority = 0;
    bool enabled = true;
    asITypeInfo* overrideType = nullptr;
    asIScriptFunction* factory = nullptr;
    asIScriptFunction* method = nullptr;
    std::uint64_t order = 0;
    bool removed = false;
};

struct PendingDispatchOverride {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<DispatchOverrideEntry> entries;

    void Clear() noexcept;
};

struct DispatchFrameState {
    int edictIndex = -1;
    std::uint64_t invocationId = 0;
    OriginalCallState origState = OriginalCallState::NotCalled;
    int originalResult = 0;
    ZombieTakeDamageOrigFn origFn = nullptr;
    void* selfPtr = nullptr;
    void* inflictorPtr = nullptr;
    void* attackerPtr = nullptr;
    EntityHandle selfHandle;
    EntityHandle inflictorHandle;
    EntityHandle attackerHandle;
    float damage = 0.0f;
    int bitsDamageType = 0;
    ScriptRuntime* runtime = nullptr;
    ScriptEntVars* inflictorObj = nullptr;
    ScriptEntVars* attackerObj = nullptr;
    std::vector<DispatchOverrideEntry> chain;
    std::shared_ptr<const std::vector<DispatchOverrideEntry>> sharedChain;
    std::size_t nextChainIndex = 0;
};

class ScriptDispatchRegistry {
public:
    ~ScriptDispatchRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterClassOverride(std::uint64_t moduleId, bool isLoading, const std::string& targetHookId,
                               const std::string& name, int priority, asITypeInfo* overrideType,
                               asIScriptFunction* factory, asIScriptFunction* method, std::string& outError);

    bool Exists(const std::string& name) const noexcept;
    bool SetEnabled(const std::string& name, bool enabled) noexcept;
    bool Unregister(const std::string& name) noexcept;
    bool HasOverride(const std::string& targetHookId = "CZombie::TakeDamage") const noexcept;

    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearAll() noexcept;
    void SetTargetHookSlot(const std::string& targetHookId, int slotId) noexcept;
    int GetTargetHookSlot(const std::string& targetHookId) const noexcept;
    std::size_t GetPooledEntVarsCount() const noexcept {
        return m_evPool.size();
    }
    ScriptEntVars* AcquireEntVars(ScriptRuntime* runtime, EntityHandle handle);
    void RecycleEntVars(ScriptEntVars* ev) noexcept;

    int DispatchZombieTakeDamage(ScriptRuntime& runtime, int edictIndex, EntityHandle selfHandle,
                                 EntityHandle inflictorHandle, EntityHandle attackerHandle, float damage,
                                 int bitsDamageType, ZombieTakeDamageOrigFn origFn, void* selfPtr, void* inflictorPtr,
                                 void* attackerPtr);

    int InvokeOriginalOrNext(const EntityHandle& selfHandle, ScriptEntVars* inflictor, ScriptEntVars* attacker,
                             float damage, int bitsDamageType);

    void MarkOriginalCompletedIfActive(int edictIndex, int result) noexcept;

    std::size_t GetDispatchDepth() const noexcept;
    const DispatchStats& GetStats() const noexcept;
    void ResetStats() noexcept;
    std::string FormatStatus() const;

private:
    PendingDispatchOverride* FindStaging(std::uint64_t moduleId) noexcept;
    void RebuildNameIndex() noexcept;
    void RebuildSortedChain() noexcept;
    void Compact() noexcept;
    DispatchFrameState* FindActiveFrame(int edictIndex) noexcept;
    static void RetainEntry(DispatchOverrideEntry& e) noexcept;
    static void ReleaseEntry(DispatchOverrideEntry& e) noexcept;
    int InvokeChainStep(DispatchFrameState& frame, std::size_t stepIdx, ScriptEntVars* inflictor,
                        ScriptEntVars* attacker, float damage, int bitsDamageType);
    int InvokeRawOriginal(DispatchFrameState& frame, float damage, int bitsDamageType);

    std::vector<DispatchOverrideEntry> m_overrides;
    std::unordered_map<std::string, std::shared_ptr<const std::vector<DispatchOverrideEntry>>> m_cachedChains;
    std::unordered_map<std::string, std::size_t> m_nameIndex;
    std::unordered_map<std::string, int> m_hookSlotIds;
    std::vector<PendingDispatchOverride> m_staging;
    std::vector<DispatchFrameState*> m_activeFrames;
    std::vector<ScriptEntVars*> m_evPool;
    DispatchStats m_stats;
    std::uint64_t m_nextInvocationId = 1;
    std::uint64_t m_nextOrder = 1;
};

} // namespace hl::scripting

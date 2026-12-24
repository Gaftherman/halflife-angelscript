#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <angelscript.h>

#include "scripting/runtime/EntityHandle.h"

namespace hl::scripting {

class IGoldSrcHost;
class ScriptContextPool;
class ScriptModuleManager;

using ZombieTakeDamageOrigFn = int (*)(void* self, void* inflictor, void* attacker, float damage, int bitsDamageType);

enum class OriginalCallState {
    NotCalled = 0,
    InProgress = 1,
    Completed = 2
};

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
};

class TakeDamageContext {
public:
    TakeDamageContext(DispatchFrameState* frame, DispatchStats* stats) noexcept;

    void AddRef() noexcept;
    void Release() noexcept;
    void Expire() noexcept;

    bool IsExpired() const noexcept;
    bool HasCalledOriginal() const noexcept;
    int CallOriginal(float damage, int bitsDamageType);

    EntityHandle GetSelf() const noexcept;
    EntityHandle GetInflictor() const noexcept;
    EntityHandle GetAttacker() const noexcept;
    float GetDamage() const noexcept;
    int GetBitsDamageType() const noexcept;

private:
    ~TakeDamageContext() = default;

    std::atomic<int> m_refCount{1};
    DispatchFrameState* m_frame = nullptr;
    DispatchStats* m_stats = nullptr;
    std::uint64_t m_invocationId = 0;
    bool m_expired = false;
};

struct DispatchOverrideEntry {
    std::uint64_t moduleId = 0;
    asIScriptFunction* func = nullptr;
    bool removed = false;
};

struct PendingDispatchOverride {
    std::uint64_t moduleId = 0;
    std::uint64_t replaceModuleId = 0;
    std::vector<DispatchOverrideEntry> entries;

    void Clear() noexcept;
};

class ScriptDispatchRegistry {
public:
    ~ScriptDispatchRegistry();

    void BeginStaging(std::uint64_t moduleId, std::uint64_t replaceModuleId = 0);
    void AbortStaging(std::uint64_t moduleId) noexcept;
    void CommitStaging(std::uint64_t stagingModuleId, std::uint64_t replaceModuleId = 0);

    bool RegisterZombieTakeDamage(std::uint64_t moduleId, bool isLoading, asIScriptFunction* func);
    bool UnregisterZombieTakeDamage(std::uint64_t moduleId, bool isLoading);
    void RemoveModule(std::uint64_t moduleId) noexcept;
    void ClearAll() noexcept;

    int DispatchZombieTakeDamage(
        ScriptContextPool& pool,
        ScriptModuleManager& modules,
        IGoldSrcHost& host,
        int edictIndex,
        EntityHandle selfHandle,
        EntityHandle inflictorHandle,
        EntityHandle attackerHandle,
        float damage,
        int bitsDamageType,
        ZombieTakeDamageOrigFn origFn,
        void* selfPtr,
        void* inflictorPtr,
        void* attackerPtr);

    bool HasActiveOverride() const noexcept;
    std::size_t GetDispatchDepth() const noexcept;
    const DispatchStats& GetStats() const noexcept;
    void ResetStats() noexcept;
    std::string FormatStatus() const;

private:
    PendingDispatchOverride* FindStaging(std::uint64_t moduleId) noexcept;
    void Compact() noexcept;
    DispatchFrameState* FindActiveFrame(int edictIndex) noexcept;

    std::vector<DispatchOverrideEntry> m_overrides;
    std::vector<PendingDispatchOverride> m_staging;
    std::vector<DispatchFrameState*> m_activeFrames;
    DispatchStats m_stats;
    std::uint64_t m_nextInvocationId = 1;
};

}

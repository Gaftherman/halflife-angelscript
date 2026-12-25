#pragma once

#include <cstdint>
#include <string>

#include <angelscript.h>

#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

class ScriptRuntime;

class ScriptEntVars {
public:
    ScriptEntVars(ScriptRuntime* runtime, EntityHandle handle) noexcept;

    void AddRef() noexcept;
    void Release() noexcept;
    bool HasUniqueRef() const noexcept {
        return m_refCount == 1;
    }
    void ResetForPool(ScriptRuntime* runtime, EntityHandle handle) noexcept {
        m_runtime = runtime;
        m_handle = handle;
        RefreshRawBinding();
        m_refCount = 1;
    }

    bool IsValid() const noexcept;
    EntityHandle GetHandle() const noexcept;
    void* GetRawEntVarsPtr() const noexcept {
        return m_rawEntVars;
    }
    static void FillIntrinsicLayout(EntVarsLayoutDesc& out) noexcept;

    float GetFloat(EntVarsFieldId field) const noexcept;
    void SetFloat(EntVarsFieldId field, float value) noexcept;
    int GetInt(EntVarsFieldId field) const noexcept;
    void SetInt(EntVarsFieldId field, int value) noexcept;
    std::string GetString(EntVarsFieldId field) const;
    void SetString(EntVarsFieldId field, const std::string& value);
    Vec3Value GetVec(EntVarsFieldId field) const noexcept;
    void SetVec(EntVarsFieldId field, const Vec3Value& value) noexcept;
    EntityHandle GetEdict(EntVarsFieldId field) const noexcept;
    void SetEdict(EntVarsFieldId field, const EntityHandle& value) noexcept;
    int GetByte(EntVarsFieldId field, int index) const noexcept;
    void SetByte(EntVarsFieldId field, int index, int value) noexcept;

private:
    ~ScriptEntVars() = default;
    int Resolve() const noexcept;
    void RefreshRawBinding() noexcept;

    int m_refCount = 1;
    ScriptRuntime* m_runtime = nullptr;
    EntityHandle m_handle;
    void* m_rawEntVars = nullptr;
    const std::uint64_t* m_liveEpochPtr = nullptr;
    std::uint64_t m_cachedEpoch = 0;
    const int* m_liveFreePtr = nullptr;
    const int* m_liveSerialPtr = nullptr;
    int m_cachedSerial = 0;
    const std::uint8_t* m_isLoadingPtr = nullptr;
};

class ScriptGlobalVars {
public:
    ScriptGlobalVars() = default;
    void Attach(ScriptRuntime* runtime) noexcept;

    float GetGlobalFloat(GlobalVarsFieldId field) const noexcept;
    int GetGlobalInt(GlobalVarsFieldId field) const noexcept;
    std::string GetGlobalString(GlobalVarsFieldId field) const;
    Vec3Value GetGlobalVec(GlobalVarsFieldId field) const noexcept;
    EntityHandle GetGlobalEdict(GlobalVarsFieldId field) const noexcept;

    float GetTime() const noexcept;
    float GetFrametime() const noexcept;
    std::string GetMapName() const;
    int GetMaxClients() const noexcept;
    int GetMaxEntities() const noexcept;
    float GetDeathmatch() const noexcept;
    float GetCoop() const noexcept;
    float GetTeamplay() const noexcept;
    Vec3Value GetVForward() const noexcept;
    Vec3Value GetVRight() const noexcept;
    Vec3Value GetVUp() const noexcept;

private:
    ScriptRuntime* m_runtime = nullptr;
};

int RegisterGoldSrcTypes(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError);

} // namespace hl::scripting

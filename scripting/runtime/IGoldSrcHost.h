#pragma once

#include <cstdint>
#include <string>

namespace hl::scripting {

struct Vec3Value {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

class IGoldSrcHost {
public:
    virtual ~IGoldSrcHost() = default;

    virtual void LogInfo(const std::string& message) noexcept = 0;
    virtual void LogWarning(const std::string& message) noexcept = 0;
    virtual void LogError(const std::string& message) noexcept = 0;

    virtual std::string GetGameDir() const = 0;
    virtual std::string GetMapName() const = 0;
    virtual float GetTime() const noexcept = 0;
    virtual int GetMaxEntities() const noexcept = 0;

    virtual bool IsRuntimeEnabled() const noexcept = 0;
    virtual int GetBudgetMs() const noexcept = 0;
    virtual std::uint64_t GetBudgetSteps() const noexcept = 0;

    virtual bool IsEdictSlotLive(int index) const noexcept = 0;
    virtual int GetEdictSerial(int index) const noexcept = 0;
    virtual std::string GetEntityClassname(int index) const = 0;
    virtual std::string GetEntityTargetname(int index) const = 0;
    virtual Vec3Value GetEntityOrigin(int index) const noexcept = 0;
    virtual float GetEntityHealth(int index) const noexcept = 0;
    virtual bool SetEntityHealth(int index, float health) noexcept = 0;
    virtual int CreateNamedEntity(const std::string& classname) = 0;
    virtual bool RemoveEntity(int index) noexcept = 0;
    virtual int FindEntityByClassname(int startIndex, const std::string& classname) const = 0;
    virtual void ClientPrint(int clientIndex, const std::string& message) noexcept = 0;

    virtual std::string GetGeneratedScriptsDir() const { return ""; }
    virtual int GetEntityClassify(int) const noexcept { return 0; }
    virtual bool IsEntityAlive(int index) const noexcept { return IsEdictSlotLive(index) && GetEntityHealth(index) > 0.0f; }
    virtual int GetWeaponPrimaryAmmoIndex(int) const noexcept { return -1; }
    virtual int GetWeaponItemSlot(int) const noexcept { return 0; }
    virtual bool CanWeaponDeploy(int index) const noexcept { return IsEdictSlotLive(index); }
    virtual bool IsWeaponUseable(int index) const noexcept { return IsEdictSlotLive(index); }
    virtual int ApplyEntityTakeDamage(int, float, int) { return 0; }
    virtual int GetJitMode() const noexcept { return 1; }
};

}

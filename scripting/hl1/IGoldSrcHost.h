#pragma once

#include <cstdint>
#include <string>

namespace hl::scripting {

struct Vec3Value {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

enum class BaseClassId : int {
    CBaseEntity = 0,
    CBaseDelay = 1,
    CBaseAnimating = 2,
    CBaseToggle = 3,
    CBaseMonster = 4,
    CBasePlayerItem = 5,
    CBasePlayerWeapon = 6,
    CZombie = 7,
    CSquadMonster = 8,
    CHGrunt = 9
};

enum class EntVarsFieldId : int {
    Classname = 0,
    Globalname,
    Targetname,
    Target,
    Netname,
    Message,
    Model,
    Noise,
    Noise1,
    Noise2,
    Noise3,
    Origin,
    OldOrigin,
    Velocity,
    BaseVelocity,
    MoveDir,
    Angles,
    AVelocity,
    PunchAngle,
    VAngle,
    AbsMin,
    AbsMax,
    Mins,
    Maxs,
    Size,
    ViewOfs,
    RenderColor,
    VUser1,
    VUser2,
    VUser3,
    VUser4,
    Health,
    MaxHealth,
    ArmorValue,
    ArmorType,
    TakeDamage,
    Frags,
    Dmg,
    DmgTake,
    DmgSave,
    DmgTime,
    Speed,
    MaxSpeed,
    Gravity,
    Friction,
    NextThink,
    LTime,
    Frame,
    FrameRate,
    AnimTime,
    Scale,
    RenderAmt,
    AirFinished,
    PainFinished,
    RadsuitFinished,
    Fov,
    FallVelocity,
    FUser1,
    FUser2,
    FUser3,
    FUser4,
    DeadFlag,
    Effects,
    Skin,
    Body,
    Sequence,
    GaitSequence,
    Solid,
    MoveType,
    Flags,
    SpawnFlags,
    WaterLevel,
    WaterType,
    RenderMode,
    RenderFx,
    ModelIndex,
    ViewModel,
    WeaponModel,
    Weapons,
    Button,
    OldButtons,
    Impulse,
    ColorMap,
    Team,
    LightLevel,
    FixAngle,
    PlayerClass,
    WeaponAnim,
    PushMsec,
    BInDuck,
    GroupInfo,
    IUser1,
    IUser2,
    IUser3,
    IUser4,
    Owner,
    Enemy,
    AimEnt,
    GroundEntity,
    Chain,
    DmgInflictor,
    EUser1,
    EUser2,
    EUser3,
    EUser4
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

    virtual std::string GetGeneratedScriptsDir() const {
        return "";
    }
    virtual int GetEntityClassify(int) const noexcept {
        return 0;
    }
    virtual bool IsEntityAlive(int index) const noexcept {
        return IsEdictSlotLive(index) && GetEntityHealth(index) > 0.0f;
    }
    virtual int GetWeaponPrimaryAmmoIndex(int) const noexcept {
        return -1;
    }
    virtual int GetWeaponItemSlot(int) const noexcept {
        return 0;
    }
    virtual bool CanWeaponDeploy(int index) const noexcept {
        return IsEdictSlotLive(index);
    }
    virtual bool IsWeaponUseable(int index) const noexcept {
        return IsEdictSlotLive(index);
    }
    virtual int ApplyEntityTakeDamage(int, float, int) {
        return 0;
    }
    virtual int GetJitMode() const noexcept {
        return 1;
    }

    virtual float GetEntVarsFloat(int index, EntVarsFieldId field) const noexcept {
        if (field == EntVarsFieldId::Health)
            return GetEntityHealth(index);
        return 0.0f;
    }
    virtual bool SetEntVarsFloat(int index, EntVarsFieldId field, float value) noexcept {
        if (field == EntVarsFieldId::Health)
            return SetEntityHealth(index, value);
        return false;
    }
    virtual int GetEntVarsInt(int, EntVarsFieldId) const noexcept {
        return 0;
    }
    virtual bool SetEntVarsInt(int, EntVarsFieldId, int) noexcept {
        return false;
    }
    virtual std::string GetEntVarsString(int index, EntVarsFieldId field) const {
        if (field == EntVarsFieldId::Classname)
            return GetEntityClassname(index);
        if (field == EntVarsFieldId::Targetname)
            return GetEntityTargetname(index);
        return "";
    }
    virtual bool SetEntVarsString(int, EntVarsFieldId, const std::string&) {
        return false;
    }
    virtual Vec3Value GetEntVarsVec(int index, EntVarsFieldId field) const noexcept {
        if (field == EntVarsFieldId::Origin)
            return GetEntityOrigin(index);
        return Vec3Value{};
    }
    virtual bool SetEntVarsVec(int, EntVarsFieldId, const Vec3Value&) noexcept {
        return false;
    }
    virtual int GetEntVarsEdict(int, EntVarsFieldId) const noexcept {
        return -1;
    }
    virtual bool SetEntVarsEdict(int, EntVarsFieldId, int) noexcept {
        return false;
    }

    virtual float GetGlobalFrametime() const noexcept {
        return 0.0f;
    }
    virtual int GetGlobalMaxClients() const noexcept {
        return 0;
    }
    virtual float GetGlobalDeathmatch() const noexcept {
        return 0.0f;
    }
    virtual float GetGlobalCoop() const noexcept {
        return 0.0f;
    }
    virtual float GetGlobalTeamplay() const noexcept {
        return 0.0f;
    }
    virtual Vec3Value GetGlobalVForward() const noexcept {
        return Vec3Value{};
    }
    virtual Vec3Value GetGlobalVRight() const noexcept {
        return Vec3Value{};
    }
    virtual Vec3Value GetGlobalVUp() const noexcept {
        return Vec3Value{};
    }

    virtual int GetEntityFieldInt(int, int) const noexcept {
        return 0;
    }
    virtual bool SetEntityFieldInt(int, int, int) noexcept {
        return false;
    }
    virtual float GetEntityFieldFloat(int, int) const noexcept {
        return 0.0f;
    }
    virtual bool SetEntityFieldFloat(int, int, float) noexcept {
        return false;
    }
    virtual bool GetEntityFieldBool(int, int) const noexcept {
        return false;
    }
    virtual bool SetEntityFieldBool(int, int, bool) noexcept {
        return false;
    }
    virtual Vec3Value GetEntityFieldVec(int, int) const noexcept {
        return Vec3Value{};
    }
    virtual bool SetEntityFieldVec(int, int, const Vec3Value&) noexcept {
        return false;
    }
    virtual std::string GetEntityFieldString(int, int) const {
        return "";
    }
    virtual bool SetEntityFieldString(int, int, const std::string&) {
        return false;
    }
    virtual int GetEntityFieldEdict(int, int) const noexcept {
        return -1;
    }
    virtual bool SetEntityFieldEdict(int, int, int) noexcept {
        return false;
    }

    virtual int CallBaseTakeDamage(int index, BaseClassId, int, int, float damage, int bitsDamageType) {
        return ApplyEntityTakeDamage(index, damage, bitsDamageType);
    }
    virtual void CallBaseSpawn(int, BaseClassId) {}
    virtual void CallBasePrecache(int, BaseClassId) {}
    virtual bool IsEntityOfClass(int index, BaseClassId) const noexcept {
        return IsEdictSlotLive(index);
    }
};

} // namespace hl::scripting

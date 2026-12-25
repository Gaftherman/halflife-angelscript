#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hl::scripting {

struct Vec3Value {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct TaskValue {
    int iTask = 0;
    float flData = 0.0f;
};

struct TraceResultValue {
    bool fAllSolid = false;
    bool fStartSolid = false;
    bool fInOpen = false;
    bool fInWater = false;
    float flFraction = 1.0f;
    Vec3Value vecEndPos;
    Vec3Value vecPlaneNormal;
    int hitEdictIndex = -1;
    int iHitgroup = 0;
};

struct MonsterEventValue {
    int eventId = 0;
    std::string options;
};

struct SoundInfoValue {
    bool valid = false;
    Vec3Value origin;
    int type = 0;
    int volume = 0;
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
    CHGrunt = 9,
    CBasePlayer = 10,
    CCrowbar = 11,
    CItem = 12,
    CBasePlayerAmmo = 13,
    CTalkMonster = 14,
    CFlyingMonster = 15,
    CGrenade = 16
};

struct ScriptSkillData;

struct RawEntVarsBinding {
    void* rawPtr = nullptr;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 0;
};

enum class EntVarsIntrinsicKind : std::uint8_t { Float = 0, Int = 1, Vec = 2 };

struct EntVarsIntrinsicFieldDesc {
    const char* name = nullptr;
    EntVarsIntrinsicKind kind = EntVarsIntrinsicKind::Float;
    std::size_t rawOffset = 0;
};

struct EntVarsLayoutDesc {
    std::size_t rawPtrOffset = 0;
    std::size_t liveEpochPtrOffset = 0;
    std::size_t cachedEpochOffset = 0;
    std::size_t liveFreePtrOffset = 0;
    std::size_t liveSerialPtrOffset = 0;
    std::size_t cachedSerialOffset = 0;
    std::size_t isLoadingPtrOffset = 0;
    std::size_t refCountOffset = 0;
    std::vector<EntVarsIntrinsicFieldDesc> fields;
    bool valid = false;
};

enum class EntVarsFieldId : int {
#define HL_ENTVARS_STR(enumName, fieldName) enumName,
#define HL_ENTVARS_VEC(enumName, fieldName) enumName,
#define HL_ENTVARS_FLOAT(enumName, fieldName) enumName,
#define HL_ENTVARS_INT(enumName, fieldName) enumName,
#define HL_ENTVARS_EDICT(enumName, fieldName) enumName,
#define HL_ENTVARS_EDICT_RO(enumName, fieldName) enumName,
#define HL_ENTVARS_BYTE_ARRAY(enumName, fieldName, arraySize) enumName,
#include "scripting/hl1/hl1_progdefs_fields.def"
    Count
};

enum class GlobalVarsFieldId : int {
#define HL_GLOBALVARS_FLOAT(enumName, fieldName) enumName,
#define HL_GLOBALVARS_INT(enumName, fieldName) enumName,
#define HL_GLOBALVARS_VEC(enumName, fieldName) enumName,
#define HL_GLOBALVARS_STR(enumName, fieldName) enumName,
#define HL_GLOBALVARS_EDICT(enumName, fieldName) enumName,
#include "scripting/hl1/hl1_progdefs_fields.def"
    Count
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
    virtual int GetEntVarsByte(int, EntVarsFieldId, int) const noexcept {
        return 0;
    }
    virtual bool SetEntVarsByte(int, EntVarsFieldId, int, int) noexcept {
        return false;
    }

    virtual float GetGlobalVarsFloat(GlobalVarsFieldId field) const noexcept {
        switch (field) {
        case GlobalVarsFieldId::Time:
            return GetTime();
        case GlobalVarsFieldId::Frametime:
            return GetGlobalFrametime();
        case GlobalVarsFieldId::Deathmatch:
            return GetGlobalDeathmatch();
        case GlobalVarsFieldId::Coop:
            return GetGlobalCoop();
        case GlobalVarsFieldId::Teamplay:
            return GetGlobalTeamplay();
        default:
            return 0.0f;
        }
    }
    virtual int GetGlobalVarsInt(GlobalVarsFieldId field) const noexcept {
        switch (field) {
        case GlobalVarsFieldId::MaxClients:
            return GetGlobalMaxClients();
        case GlobalVarsFieldId::MaxEntities:
            return GetMaxEntities();
        default:
            return 0;
        }
    }
    virtual std::string GetGlobalVarsString(GlobalVarsFieldId field) const {
        if (field == GlobalVarsFieldId::MapName) {
            return GetMapName();
        }
        return "";
    }
    virtual Vec3Value GetGlobalVarsVec(GlobalVarsFieldId field) const noexcept {
        switch (field) {
        case GlobalVarsFieldId::VForward:
            return GetGlobalVForward();
        case GlobalVarsFieldId::VRight:
            return GetGlobalVRight();
        case GlobalVarsFieldId::VUp:
            return GetGlobalVUp();
        default:
            return Vec3Value{};
        }
    }
    virtual int GetGlobalVarsEdict(GlobalVarsFieldId) const noexcept {
        return -1;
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

    virtual int PrecacheModel(const std::string&) {
        return 0;
    }
    virtual int PrecacheSound(const std::string&) {
        return 0;
    }
    virtual void SetEntityModel(int, const std::string&) {}
    virtual void SetEntitySize(int, const Vec3Value&, const Vec3Value&) {}
    virtual void SetEntityOrigin(int, const Vec3Value&) {}
    virtual void EmitSound(int, int, const std::string&, float, float, int = 0, int = 100) {}
    virtual void PlaySentence(int, const std::string&, float, float, int = 0, int = 100) {}
    virtual void InsertSound(int, const Vec3Value&, int, float) {}
    virtual int RandomLong(int low, int high) noexcept {
        return low <= high ? low : high;
    }
    virtual float RandomFloat(float low, float) noexcept {
        return low;
    }
    virtual void MakeVectors(const Vec3Value&) noexcept {}
    virtual void MakeAimVectors(const Vec3Value&) noexcept {}
    virtual float VecToYaw(const Vec3Value&) const noexcept {
        return 0.0f;
    }
    virtual Vec3Value VectorAngles(const Vec3Value&) const noexcept {
        return Vec3Value{};
    }
    virtual TraceResultValue TraceLine(const Vec3Value&, const Vec3Value&, int, int) const noexcept {
        return TraceResultValue{};
    }
    virtual TraceResultValue TraceHull(const Vec3Value&, const Vec3Value&, int, int, int) const noexcept {
        return TraceResultValue{};
    }
    virtual Vec3Value VecCheckThrow(int, const Vec3Value&, const Vec3Value&, float, float) const noexcept {
        return Vec3Value{};
    }
    virtual Vec3Value VecCheckToss(int, const Vec3Value&, const Vec3Value&, float) const noexcept {
        return Vec3Value{};
    }
    virtual int DropToFloor(int) noexcept {
        return 0;
    }
    virtual int DropItem(int, const std::string&, const Vec3Value&, const Vec3Value&) {
        return -1;
    }
    virtual void BloodDrips(const Vec3Value&, const Vec3Value&, int, int) noexcept {}
    virtual void Ricochet(const Vec3Value&, float) noexcept {}
    virtual void EjectBrass(const Vec3Value&, const Vec3Value&, float, int, int) noexcept {}
    virtual void ClearMultiDamage() noexcept {}
    virtual void ApplyMultiDamage(int, int) noexcept {}
    virtual int ShootTimedGrenade(int, const Vec3Value&, const Vec3Value&, float) {
        return -1;
    }
    virtual int ShootContactGrenade(int, const Vec3Value&, const Vec3Value&) {
        return -1;
    }
    virtual float GetSkillFloat(const std::string&) const noexcept {
        return 0.0f;
    }
    virtual SoundInfoValue GetBestSound(int) const noexcept {
        return SoundInfoValue{};
    }

    virtual void EntityFireBullets(int, std::uint32_t, const Vec3Value&, const Vec3Value&, const Vec3Value&, float, int,
                                   int, int, int) {}
    virtual Vec3Value EntityCenter(int index) const noexcept {
        return GetEntityOrigin(index);
    }
    virtual Vec3Value EntityEyePosition(int index) const noexcept {
        return GetEntityOrigin(index);
    }
    virtual bool EntityFVisibleVec(int, const Vec3Value&) const noexcept {
        return false;
    }
    virtual bool EntityFInViewConeVec(int, const Vec3Value&) const noexcept {
        return false;
    }

    virtual void AnimSetBodygroup(int, int, int) noexcept {}
    virtual int AnimGetBodygroup(int, int) const noexcept {
        return 0;
    }
    virtual void AnimGetAttachment(int, int, Vec3Value& origin, Vec3Value& angles) const noexcept {
        origin = Vec3Value{};
        angles = Vec3Value{};
    }
    virtual int AnimLookupActivity(int, int) noexcept {
        return -1;
    }
    virtual void AnimResetSequenceInfo(int) noexcept {}
    virtual float AnimSetBoneController(int, int, float) noexcept {
        return 0.0f;
    }

    virtual void MonsterInit(int) {}
    virtual void MonsterInitDead(int) {}
    virtual bool MonsterHasConditions(int, int) const noexcept {
        return false;
    }
    virtual void MonsterSetConditions(int, int) noexcept {}
    virtual void MonsterClearConditions(int, int) noexcept {}
    virtual bool MonsterHasMemory(int, int) const noexcept {
        return false;
    }
    virtual void MonsterRemember(int, int) noexcept {}
    virtual void MonsterForget(int, int) noexcept {}
    virtual void MonsterTaskComplete(int) noexcept {}
    virtual void MonsterTaskFail(int) noexcept {}
    virtual void MonsterChangeSchedule(int, int) {}
    virtual int MonsterGetIdealState(int) const noexcept {
        return 0;
    }
    virtual void MonsterSetIdealState(int, int) noexcept {}
    virtual bool MonsterMovementIsComplete(int) const noexcept {
        return true;
    }
    virtual void MonsterRouteClear(int) noexcept {}
    virtual bool MonsterFRouteClear(int) const noexcept {
        return true;
    }
    virtual void MonsterMakeIdealYaw(int, const Vec3Value&) noexcept {}
    virtual float MonsterChangeYaw(int, int) noexcept {
        return 0.0f;
    }
    virtual bool MonsterFacingIdeal(int) const noexcept {
        return false;
    }
    virtual void MonsterSpawnBlood(int, const Vec3Value&, int, float) noexcept {}
    virtual TaskValue MonsterGetCurrentTask(int) const noexcept {
        return TaskValue{};
    }
    virtual bool MonsterHasEnemy(int) const noexcept {
        return false;
    }
    virtual int MonsterGetEnemy(int) const noexcept {
        return -1;
    }
    virtual Vec3Value MonsterGetEnemyLKP(int) const noexcept {
        return Vec3Value{};
    }
    virtual void MonsterSetEnemyLKP(int, const Vec3Value&) noexcept {}

    virtual int CallBaseIRelationship(int, int) {
        return 0;
    }
    virtual void CallBaseTraceAttack(int, int, float, const Vec3Value&, const TraceResultValue&, int) {}
    virtual void CallBaseStartTask(int, const TaskValue&) {}
    virtual void CallBaseRunTask(int, const TaskValue&) {}
    virtual void CallBaseHandleAnimEvent(int, const MonsterEventValue&) {}
    virtual void CallBaseSetActivity(int, int) {}
    virtual int CallBaseGetSchedule(int) {
        return 0;
    }
    virtual int CallBaseGetScheduleOfType(int, int) {
        return 0;
    }
    virtual void CallBasePrescheduleThink(int) {}
    virtual void CallBaseGibMonster(int) {}
    virtual bool CallBaseFCanCheckAttacks(int) {
        return false;
    }
    virtual bool CallBaseCheckMeleeAttack1(int, float, float) {
        return false;
    }
    virtual bool CallBaseCheckRangeAttack1(int, float, float) {
        return false;
    }
    virtual bool CallBaseCheckRangeAttack2(int, float, float) {
        return false;
    }
    virtual int CallBaseISoundMask(int) {
        return 0;
    }
    virtual void CallBaseSetYawSpeed(int) {}

    virtual bool SquadInSquad(int) const noexcept {
        return false;
    }
    virtual bool SquadIsLeader(int) const noexcept {
        return false;
    }
    virtual bool SquadOccupySlot(int, int) noexcept {
        return false;
    }
    virtual void SquadVacateSlot(int) noexcept {}
    virtual bool SquadNoFriendlyFire(int) noexcept {
        return true;
    }
    virtual int SquadCount(int) const noexcept {
        return 0;
    }
    virtual int SquadRecruit(int, int, int) {
        return 0;
    }
    virtual int SquadMyLeader(int) const noexcept {
        return -1;
    }
    virtual int SquadMember(int, int) const noexcept {
        return -1;
    }
    virtual void SquadCopyEnemy(int) noexcept {}

    virtual int EntityTakeDamage(int, int, int, float, int) {
        return 0;
    }
    virtual void EntityTraceAttack(int, int, float, const Vec3Value&, const TraceResultValue&, int) {}
    virtual std::uint32_t PrecacheEvent(int, const std::string&) {
        return 0;
    }
    virtual void PlaybackEvent(int, int, std::uint32_t, float, const Vec3Value&, const Vec3Value&, float, float, int,
                               int, int, int) {}
    virtual void DecalGunshot(const TraceResultValue&, int) {}
    virtual float TextureTypePlaySound(const TraceResultValue&, const Vec3Value&, const Vec3Value&, int) {
        return 0.0f;
    }
    virtual float GetWeaponTimeBase() const noexcept {
        return GetTime();
    }
    virtual bool IsMultiplayer() const noexcept {
        return false;
    }
    virtual bool IsEntityBSPModel(int) const noexcept {
        return false;
    }
    virtual bool CallBaseKeyValue(int, const std::string&, const std::string&) {
        return false;
    }

    virtual void WeaponFallInit(int) {}
    virtual int WeaponGetPlayer(int) const noexcept {
        return -1;
    }
    virtual bool WeaponDefaultDeploy(int, const std::string&, const std::string&, int, const std::string&, int, int) {
        return false;
    }
    virtual bool WeaponDefaultReload(int, int, int, float, int) {
        return false;
    }
    virtual void WeaponSendAnim(int, int, int, int) {}
    virtual float WeaponGetNextAttackDelay(int, float delay) noexcept {
        return delay;
    }
    virtual bool WeaponCallBaseDeploy(int) {
        return false;
    }
    virtual void WeaponCallBaseHolster(int, int) {}
    virtual bool WeaponCallBaseCanDeploy(int) {
        return true;
    }
    virtual bool WeaponCallBaseCanHolster(int) {
        return true;
    }
    virtual void WeaponCallBasePrimaryAttack(int) {}
    virtual void WeaponCallBaseSecondaryAttack(int) {}
    virtual void WeaponCallBaseReload(int) {}
    virtual void WeaponCallBaseWeaponIdle(int) {}
    virtual void WeaponCallBaseItemPostFrame(int) {}
    virtual bool WeaponCallBaseAddToPlayer(int, int) {
        return false;
    }
    virtual bool WeaponCallBaseUseDecrement(int) {
        return false;
    }

    virtual void PlayerSetAnimation(int, int) {}
    virtual Vec3Value PlayerGetGunPosition(int index) const noexcept {
        return EntityEyePosition(index);
    }
    virtual void PlayerSetNextAttack(int, float) {}
    virtual void PlayerSetWeaponVolume(int, int) {}
    virtual void PlayerAddPunchAngle(int, const Vec3Value&) {}

    struct FastEntVarsOps {
        float (*getFloat)(void* ctx, int index, int serial, EntVarsFieldId field) noexcept = nullptr;
        void (*setFloat)(void* ctx, int index, int serial, EntVarsFieldId field, float value) noexcept = nullptr;
        int (*getInt)(void* ctx, int index, int serial, EntVarsFieldId field) noexcept = nullptr;
        void (*setInt)(void* ctx, int index, int serial, EntVarsFieldId field, int value) noexcept = nullptr;
        Vec3Value (*getVec)(void* ctx, int index, int serial, EntVarsFieldId field) noexcept = nullptr;
        void (*setVec)(void* ctx, int index, int serial, EntVarsFieldId field,
                       const Vec3Value& value) noexcept = nullptr;
        void* ctx = nullptr;
    };
    virtual const FastEntVarsOps* GetFastEntVarsOps() const noexcept {
        return nullptr;
    }
    virtual bool GetRawEntVarsBinding(int, RawEntVarsBinding&) const noexcept {
        return false;
    }
    virtual const EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept {
        return nullptr;
    }
    virtual ScriptSkillData* GetSkillDataPtr() noexcept {
        return nullptr;
    }
    virtual int GetUserMsgId(const char*) const noexcept {
        return 0;
    }
    virtual int RegUserMsg(const char*, int) {
        return 0;
    }
    virtual bool MessageBegin(int, int, const Vec3Value*, int) noexcept {
        return false;
    }
    virtual void WriteByte(int) noexcept {}
    virtual void WriteChar(int) noexcept {}
    virtual void WriteShort(int) noexcept {}
    virtual void WriteLong(int) noexcept {}
    virtual void WriteAngle(float) noexcept {}
    virtual void WriteCoord(float) noexcept {}
    virtual void WriteString(const std::string&) noexcept {}
    virtual void WriteEntity(int) noexcept {}
    virtual void MessageEnd() noexcept {}
    virtual void MessageAbort() noexcept {}

    virtual bool IsDeathmatch() const noexcept {
        return false;
    }
    virtual bool IsTeamplay() const noexcept {
        return false;
    }
    virtual bool IsCoOp() const noexcept {
        return false;
    }
    virtual int GameRulesItemShouldRespawn(int) const noexcept {
        return 0;
    }
    virtual float GameRulesFlItemRespawnTime(int) const noexcept {
        return 0.0f;
    }
    virtual Vec3Value GameRulesVecItemRespawnSpot(int index) const noexcept {
        return GetEntityOrigin(index);
    }
    virtual int GameRulesWeaponShouldRespawn(int) const noexcept {
        return 0;
    }
    virtual float GameRulesFlWeaponRespawnTime(int) const noexcept {
        return 0.0f;
    }
    virtual bool GameRulesCanHavePlayerItem(int, int) const noexcept {
        return true;
    }

    virtual void StopSound(int, int, const std::string&) noexcept {}
    virtual void EmitSoundSuit(int, const std::string&) noexcept {}
    virtual float SharedRandomFloat(std::uint32_t seed, float low, float high) const noexcept {
        const float t = static_cast<float>((seed * 1664525u + 1013904223u) & 0x00FFFFFFu) / 16777216.0f;
        return low + (high - low) * t;
    }
    virtual int SharedRandomLong(std::uint32_t seed, int low, int high) const noexcept {
        if (high <= low) {
            return low;
        }
        const std::uint32_t span = static_cast<std::uint32_t>(high - low + 1);
        return low + static_cast<int>(((seed * 1664525u + 1013904223u) >> 8) % span);
    }

    virtual int EntityTakeHealth(int, float, int) {
        return 0;
    }
    virtual int EntityGiveAmmo(int, int, const std::string&, int) {
        return -1;
    }
    virtual bool EntityIsPlayer(int) const noexcept {
        return false;
    }
    virtual void EntityUse(int, int, int, int, float) {}
    virtual void EntityTouch(int, int) {}
    virtual void EntitySubUseTargets(int, int, int, float) {}
    virtual int EntityObjectCaps(int) const noexcept {
        return 0;
    }
    virtual void FireTargets(const std::string&, int, int, int, float) {}
    virtual int FindEntityByString(int, const std::string&, const std::string&) const {
        return -1;
    }
    virtual int FindEntityInSphere(int, const Vec3Value&, float) const {
        return -1;
    }
    virtual void RadiusDamage(const Vec3Value&, int, int, float, float, int, int) {}

    virtual Vec3Value PlayerGetAutoaimVector(int, float) const noexcept {
        return GetGlobalVForward();
    }
    virtual Vec3Value PlayerFireBulletsPlayer(int, std::uint32_t, const Vec3Value&, const Vec3Value& dir,
                                              const Vec3Value&, float, int, int, int, int, int) {
        return dir;
    }
    virtual void PlayerSetSuitUpdate(int, const std::string&, bool, int) {}
    virtual float PlayerGetNextAttack(int) const noexcept {
        return 0.0f;
    }
    virtual int PlayerGetWeaponVolume(int) const noexcept {
        return 0;
    }
    virtual int PlayerGetWeaponFlash(int) const noexcept {
        return 0;
    }
    virtual void PlayerSetWeaponFlash(int, int) noexcept {}
    virtual int PlayerGetExtraSoundTypes(int) const noexcept {
        return 0;
    }
    virtual void PlayerSetExtraSoundTypes(int, int) noexcept {}
    virtual int PlayerGetButtonPressed(int) const noexcept {
        return 0;
    }
    virtual int PlayerGetButtonLast(int) const noexcept {
        return 0;
    }
    virtual int PlayerGetButtonReleased(int) const noexcept {
        return 0;
    }
    virtual std::uint32_t PlayerGetRandomSeed(int) const noexcept {
        return 0;
    }
    virtual int PlayerGetAmmo(int, int) const noexcept {
        return 0;
    }
    virtual void PlayerSetAmmo(int, int, int) noexcept {}

    virtual void WeaponPlayEmptySound(int) {}
    virtual void WeaponResetEmptySound(int) noexcept {}
    virtual int WeaponGetPrimaryAmmoType(int) const noexcept {
        return 0;
    }
    virtual void WeaponSetPrimaryAmmoType(int, int) noexcept {}
    virtual int WeaponGetClip(int) const noexcept {
        return -1;
    }
    virtual void WeaponSetClip(int, int) noexcept {}
    virtual int WeaponGetId(int) const noexcept {
        return 0;
    }
    virtual void WeaponSetId(int, int) noexcept {}
    virtual int WeaponGetDefaultAmmo(int) const noexcept {
        return 0;
    }
    virtual void WeaponSetDefaultAmmo(int, int) noexcept {}
    virtual bool WeaponGetFireOnEmpty(int) const noexcept {
        return false;
    }
    virtual void WeaponSetFireOnEmpty(int, bool) noexcept {}
    virtual float WeaponGetNextPrimaryAttack(int) const noexcept {
        return 0.0f;
    }
    virtual void WeaponSetNextPrimaryAttack(int, float) noexcept {}
    virtual float WeaponGetNextSecondaryAttack(int) const noexcept {
        return 0.0f;
    }
    virtual void WeaponSetNextSecondaryAttack(int, float) noexcept {}
    virtual float WeaponGetTimeWeaponIdle(int) const noexcept {
        return 0.0f;
    }
    virtual void WeaponSetTimeWeaponIdle(int, float) noexcept {}

    virtual void ItemCallBaseSpawn(int) {}
    virtual void ItemRespawn(int) {}
    virtual void AmmoCallBaseSpawn(int) {}
    virtual bool AmmoCallBaseAddAmmo(int, int) {
        return false;
    }
};

} // namespace hl::scripting

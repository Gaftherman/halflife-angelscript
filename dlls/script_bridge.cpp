#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "weapons.h"
#include "script_bridge.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "scripting/core/HookTable.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptRuntime.h"
#ifdef HL_ENABLE_STAGE3_CODEGEN
#include "schedule.h"
#include "monsters.h"
#include "squadmonster.h"
#include "talkmonster.h"
#include "flyingmonster.h"
#include "items.h"
#include "soundent.h"
#include "player.h"
#include "gamerules.h"
#include "stage5_fields_gen.h"
#include "as_hooks_gen.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"
#include "scripting/hl1/ScriptAiBindings.h"
#include "scripting/hl1/ScriptSkillData.h"

extern int gmsgItemPickup;
extern int gmsgAmmoPickup;
extern int gmsgWeapPickup;
extern int gmsgCurWeapon;
extern int gmsgDamage;
extern int gmsgSetFOV;

static_assert(sizeof(hl::scripting::ScriptSkillData) == sizeof(skilldata_t), "ScriptSkillData size mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, iSkillLevel) == offsetof(skilldata_t, iSkillLevel),
              "ScriptSkillData::iSkillLevel mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, hgruntHealth) == offsetof(skilldata_t, hgruntHealth),
              "ScriptSkillData::hgruntHealth mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, plrDmgCrowbar) == offsetof(skilldata_t, plrDmgCrowbar),
              "ScriptSkillData::plrDmgCrowbar mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, plrDmg9MM) == offsetof(skilldata_t, plrDmg9MM),
              "ScriptSkillData::plrDmg9MM mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, healthkitCapacity) == offsetof(skilldata_t, healthkitCapacity),
              "ScriptSkillData::healthkitCapacity mismatch");
static_assert(offsetof(hl::scripting::ScriptSkillData, plrArm) == offsetof(skilldata_t, plrArm),
              "ScriptSkillData::plrArm mismatch");

static_assert(sizeof(hl::scripting::ScriptTask) == sizeof(Task_t), "ScriptTask size mismatch");
static_assert(offsetof(hl::scripting::ScriptTask, iTask) == offsetof(Task_t, iTask), "ScriptTask::iTask mismatch");
static_assert(offsetof(hl::scripting::ScriptTask, flData) == offsetof(Task_t, flData), "ScriptTask::flData mismatch");
static_assert(sizeof(hl::scripting::ScriptSchedule) == sizeof(Schedule_t), "ScriptSchedule size mismatch");
static_assert(offsetof(hl::scripting::ScriptSchedule, pTasklist) == offsetof(Schedule_t, pTasklist),
              "ScriptSchedule::pTasklist mismatch");
static_assert(offsetof(hl::scripting::ScriptSchedule, cTasks) == offsetof(Schedule_t, cTasks),
              "ScriptSchedule::cTasks mismatch");
static_assert(offsetof(hl::scripting::ScriptSchedule, iInterruptMask) == offsetof(Schedule_t, iInterruptMask),
              "ScriptSchedule::iInterruptMask mismatch");
static_assert(offsetof(hl::scripting::ScriptSchedule, iSoundMask) == offsetof(Schedule_t, iSoundMask),
              "ScriptSchedule::iSoundMask mismatch");
static_assert(offsetof(hl::scripting::ScriptSchedule, pName) == offsetof(Schedule_t, pName),
              "ScriptSchedule::pName mismatch");
#endif

namespace {

cvar_t g_cvarAsEnable = {const_cast<char*>("hl_as_enable"), const_cast<char*>("0"), FCVAR_SERVER};
cvar_t g_cvarAsTraceLifecycle = {const_cast<char*>("hl_as_trace_lifecycle"), const_cast<char*>("0"), FCVAR_SERVER};
cvar_t g_cvarAsBudgetMs = {const_cast<char*>("hl_as_budget_ms"), const_cast<char*>("10"), FCVAR_SERVER};
cvar_t g_cvarAsBudgetSteps = {const_cast<char*>("hl_as_budget_steps"), const_cast<char*>("250000"), FCVAR_SERVER};
#ifdef HL_ENABLE_JIT
cvar_t g_cvarAsJitMode = {const_cast<char*>("hl_as_jit_mode"), const_cast<char*>("1"), FCVAR_SERVER};
#else
cvar_t g_cvarAsJitMode = {const_cast<char*>("hl_as_jit_mode"), const_cast<char*>("0"), FCVAR_SERVER};
#endif

bool g_cvarsRegistered = false;
bool g_firstFrameTraced = false;

bool ShouldTrace() {
    return g_cvarsRegistered && g_cvarAsTraceLifecycle.value != 0.0f;
}

void ServerPrintLine(const std::string& line) noexcept {
    if (g_engfuncs.pfnServerPrint == nullptr) {
        return;
    }
    if (!line.empty() && line.back() == '\n') {
        g_engfuncs.pfnServerPrint(line.c_str());
    } else {
        std::string withNl = line + "\n";
        g_engfuncs.pfnServerPrint(withNl.c_str());
    }
}

void TraceLog(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    buf[sizeof(buf) - 1] = '\0';
    if (g_engfuncs.pfnServerPrint != nullptr) {
        g_engfuncs.pfnServerPrint(buf);
    }
}

class GoldSrcHost final : public hl::scripting::IGoldSrcHost {
public:
    void LogInfo(const std::string& message) noexcept override {
        try {
            ServerPrintLine(message);
        } catch (...) {
        }
    }

    void LogWarning(const std::string& message) noexcept override {
        try {
            ServerPrintLine(message);
        } catch (...) {
        }
    }

    void LogError(const std::string& message) noexcept override {
        try {
            ServerPrintLine(message);
        } catch (...) {
        }
    }

    std::string GetGameDir() const override {
        if (g_engfuncs.pfnGetGameDir == nullptr) {
            return "valve";
        }
        char buf[512] = {};
        g_engfuncs.pfnGetGameDir(buf);
        buf[sizeof(buf) - 1] = '\0';
        return buf[0] != '\0' ? std::string(buf) : std::string("valve");
    }

    std::string GetMapName() const override {
        if (gpGlobals == nullptr || gpGlobals->mapname == 0) {
            return "";
        }
        const char* s = STRING(gpGlobals->mapname);
        return s != nullptr ? std::string(s) : std::string();
    }

    float GetTime() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->time : 0.0f;
    }

    int GetMaxEntities() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->maxEntities : 0;
    }

    bool IsRuntimeEnabled() const noexcept override {
        return g_cvarsRegistered && g_cvarAsEnable.value != 0.0f;
    }

    int GetBudgetMs() const noexcept override {
        const int ms = static_cast<int>(g_cvarAsBudgetMs.value);
        return ms >= 1 ? ms : 1;
    }

    std::uint64_t GetBudgetSteps() const noexcept override {
        const double steps = static_cast<double>(g_cvarAsBudgetSteps.value);
        return steps >= 100.0 ? static_cast<std::uint64_t>(steps) : 100u;
    }

    bool IsEdictSlotLive(int index) const noexcept override {
        if (index < 0 || index >= GetMaxEntities() || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr && !ent->free;
    }

    int GetEdictSerial(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr ? ent->serialnumber : 0;
    }

    std::string GetEntityClassname(int index) const override {
        if (!IsEdictSlotLive(index)) {
            return "";
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr || ent->v.classname == 0) {
            return "";
        }
        const char* s = STRING(ent->v.classname);
        return s != nullptr ? std::string(s) : std::string();
    }

    std::string GetEntityTargetname(int index) const override {
        if (!IsEdictSlotLive(index)) {
            return "";
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr || ent->v.targetname == 0) {
            return "";
        }
        const char* s = STRING(ent->v.targetname);
        return s != nullptr ? std::string(s) : std::string();
    }

    hl::scripting::Vec3Value GetEntityOrigin(int index) const noexcept override {
        hl::scripting::Vec3Value out{};
        if (!IsEdictSlotLive(index)) {
            return out;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent != nullptr) {
            out.x = ent->v.origin.x;
            out.y = ent->v.origin.y;
            out.z = ent->v.origin.z;
        }
        return out;
    }

    float GetEntityHealth(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0.0f;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr ? ent->v.health : 0.0f;
    }

    bool SetEntityHealth(int index, float health) noexcept override {
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr) {
            return false;
        }
        ent->v.health = health;
        return true;
    }

    int CreateNamedEntity(const std::string& classname) override {
        if (classname.empty() || g_engfuncs.pfnAllocString == nullptr || g_engfuncs.pfnCreateNamedEntity == nullptr) {
            return -1;
        }
        const int isz = g_engfuncs.pfnAllocString(classname.c_str());
        edict_t* ent = g_engfuncs.pfnCreateNamedEntity(isz);
        if (ent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
            return -1;
        }
        return g_engfuncs.pfnIndexOfEdict(ent);
    }

    bool RemoveEntity(int index) noexcept override {
        if (index <= 0 || !IsEdictSlotLive(index) || g_engfuncs.pfnRemoveEntity == nullptr) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr) {
            return false;
        }
        g_engfuncs.pfnRemoveEntity(ent);
        return true;
    }

    int FindEntityByClassname(int startIndex, const std::string& classname) const override {
        if (classname.empty() || g_engfuncs.pfnFindEntityByString == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
            return -1;
        }
        edict_t* startEnt = nullptr;
        if (startIndex >= 0 && g_engfuncs.pfnPEntityOfEntIndex != nullptr) {
            startEnt = g_engfuncs.pfnPEntityOfEntIndex(startIndex);
        }
        edict_t* found = g_engfuncs.pfnFindEntityByString(startEnt, "classname", classname.c_str());
        if (FNullEnt(found) || found->free) {
            return -1;
        }
        return g_engfuncs.pfnIndexOfEdict(found);
    }

    void ClientPrint(int clientIndex, const std::string& message) noexcept override {
        if (clientIndex <= 0 || g_engfuncs.pfnPEntityOfEntIndex == nullptr || g_engfuncs.pfnClientPrintf == nullptr) {
            return;
        }
        edict_t* client = g_engfuncs.pfnPEntityOfEntIndex(clientIndex);
        if (client != nullptr && !client->free) {
            g_engfuncs.pfnClientPrintf(client, print_console, message.c_str());
        }
    }

    std::string GetGeneratedScriptsDir() const override {
        const std::filesystem::path scriptsDir = std::filesystem::path(GetGameDir()) / "scripts";
        std::error_code ec;
        if (std::filesystem::exists(scriptsDir / "hl_generated_base.as", ec)) {
            return scriptsDir.string();
        }
        return "";
    }

    int GetEntityClassify(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBaseEntity* base = ent != nullptr ? static_cast<CBaseEntity*>(GET_PRIVATE(ent)) : nullptr;
        return base != nullptr ? base->Classify() : 0;
    }

    bool IsEntityAlive(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBaseEntity* base = ent != nullptr ? static_cast<CBaseEntity*>(GET_PRIVATE(ent)) : nullptr;
        return base != nullptr && base->IsAlive() != 0;
    }

    int GetWeaponPrimaryAmmoIndex(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return -1;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBasePlayerWeapon* wep =
            ent != nullptr ? dynamic_cast<CBasePlayerWeapon*>(static_cast<CBaseEntity*>(GET_PRIVATE(ent))) : nullptr;
        return wep != nullptr ? wep->PrimaryAmmoIndex() : -1;
    }

    int GetWeaponItemSlot(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBasePlayerWeapon* wep =
            ent != nullptr ? dynamic_cast<CBasePlayerWeapon*>(static_cast<CBaseEntity*>(GET_PRIVATE(ent))) : nullptr;
        return wep != nullptr ? wep->iItemSlot() : 0;
    }

    bool CanWeaponDeploy(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBasePlayerWeapon* wep =
            ent != nullptr ? dynamic_cast<CBasePlayerWeapon*>(static_cast<CBaseEntity*>(GET_PRIVATE(ent))) : nullptr;
        return wep != nullptr && wep->CanDeploy() != 0;
    }

    bool IsWeaponUseable(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        CBasePlayerWeapon* wep =
            ent != nullptr ? dynamic_cast<CBasePlayerWeapon*>(static_cast<CBaseEntity*>(GET_PRIVATE(ent))) : nullptr;
        return wep != nullptr && wep->IsUseable() != 0;
    }

    int ApplyEntityTakeDamage(int index, float damage, int bitsDamageType) override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr) {
            return 0;
        }
        CBaseEntity* base = static_cast<CBaseEntity*>(GET_PRIVATE(ent));
        if (base == nullptr) {
            return 0;
        }
        edict_t* world = g_engfuncs.pfnPEntityOfEntIndex(0);
        entvars_t* worldVars = world != nullptr ? &world->v : &ent->v;
        return base->TakeDamage(worldVars, worldVars, damage, bitsDamageType);
    }

    int GetJitMode() const noexcept override {
        if (!g_cvarsRegistered) {
            return 0;
        }
        const int mode = static_cast<int>(g_cvarAsJitMode.value);
        return mode < 0 ? 0 : (mode > 2 ? 2 : mode);
    }

    float GetEntVarsFloat(int index, hl::scripting::EntVarsFieldId field) const noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return 0.0f;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return 0.0f;
        const entvars_t& v = ent->v;
        switch (field) {
        case F::Health:
            return v.health;
        case F::MaxHealth:
            return v.max_health;
        case F::ArmorValue:
            return v.armorvalue;
        case F::ArmorType:
            return v.armortype;
        case F::TakeDamage:
            return v.takedamage;
        case F::Frags:
            return v.frags;
        case F::Dmg:
            return v.dmg;
        case F::DmgTake:
            return v.dmg_take;
        case F::DmgSave:
            return v.dmg_save;
        case F::DmgTime:
            return v.dmgtime;
        case F::Speed:
            return v.speed;
        case F::MaxSpeed:
            return v.maxspeed;
        case F::YawSpeed:
            return v.yaw_speed;
        case F::Gravity:
            return v.gravity;
        case F::Friction:
            return v.friction;
        case F::NextThink:
            return v.nextthink;
        case F::LTime:
            return v.ltime;
        case F::Frame:
            return v.frame;
        case F::FrameRate:
            return v.framerate;
        case F::AnimTime:
            return v.animtime;
        case F::Scale:
            return v.scale;
        case F::RenderAmt:
            return v.renderamt;
        case F::AirFinished:
            return v.air_finished;
        case F::PainFinished:
            return v.pain_finished;
        case F::RadsuitFinished:
            return v.radsuit_finished;
        case F::Fov:
            return v.fov;
        case F::FallVelocity:
            return v.flFallVelocity;
        case F::FUser1:
            return v.fuser1;
        case F::FUser2:
            return v.fuser2;
        case F::FUser3:
            return v.fuser3;
        case F::FUser4:
            return v.fuser4;
        default:
            return 0.0f;
        }
    }

    bool SetEntVarsFloat(int index, hl::scripting::EntVarsFieldId field, float value) noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return false;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return false;
        entvars_t& v = ent->v;
        switch (field) {
        case F::Health:
            v.health = value;
            return true;
        case F::MaxHealth:
            v.max_health = value;
            return true;
        case F::ArmorValue:
            v.armorvalue = value;
            return true;
        case F::ArmorType:
            v.armortype = value;
            return true;
        case F::TakeDamage:
            v.takedamage = value;
            return true;
        case F::Frags:
            v.frags = value;
            return true;
        case F::Dmg:
            v.dmg = value;
            return true;
        case F::DmgTake:
            v.dmg_take = value;
            return true;
        case F::DmgSave:
            v.dmg_save = value;
            return true;
        case F::DmgTime:
            v.dmgtime = value;
            return true;
        case F::Speed:
            v.speed = value;
            return true;
        case F::MaxSpeed:
            v.maxspeed = value;
            return true;
        case F::YawSpeed:
            v.yaw_speed = value;
            return true;
        case F::Gravity:
            v.gravity = value;
            return true;
        case F::Friction:
            v.friction = value;
            return true;
        case F::NextThink:
            v.nextthink = value;
            return true;
        case F::LTime:
            v.ltime = value;
            return true;
        case F::Frame:
            v.frame = value;
            return true;
        case F::FrameRate:
            v.framerate = value;
            return true;
        case F::AnimTime:
            v.animtime = value;
            return true;
        case F::Scale:
            v.scale = value;
            return true;
        case F::RenderAmt:
            v.renderamt = value;
            return true;
        case F::AirFinished:
            v.air_finished = value;
            return true;
        case F::PainFinished:
            v.pain_finished = value;
            return true;
        case F::RadsuitFinished:
            v.radsuit_finished = value;
            return true;
        case F::Fov:
            v.fov = value;
            return true;
        case F::FallVelocity:
            v.flFallVelocity = value;
            return true;
        case F::FUser1:
            v.fuser1 = value;
            return true;
        case F::FUser2:
            v.fuser2 = value;
            return true;
        case F::FUser3:
            v.fuser3 = value;
            return true;
        case F::FUser4:
            v.fuser4 = value;
            return true;
        default:
            return false;
        }
    }

    int GetEntVarsInt(int index, hl::scripting::EntVarsFieldId field) const noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return 0;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return 0;
        const entvars_t& v = ent->v;
        switch (field) {
        case F::DeadFlag:
            return v.deadflag;
        case F::Effects:
            return v.effects;
        case F::Skin:
            return v.skin;
        case F::Body:
            return v.body;
        case F::Sequence:
            return v.sequence;
        case F::GaitSequence:
            return v.gaitsequence;
        case F::Solid:
            return v.solid;
        case F::MoveType:
            return v.movetype;
        case F::Flags:
            return v.flags;
        case F::SpawnFlags:
            return v.spawnflags;
        case F::WaterLevel:
            return v.waterlevel;
        case F::WaterType:
            return v.watertype;
        case F::RenderMode:
            return v.rendermode;
        case F::RenderFx:
            return v.renderfx;
        case F::ModelIndex:
            return v.modelindex;
        case F::ViewModel:
            return v.viewmodel;
        case F::WeaponModel:
            return v.weaponmodel;
        case F::Weapons:
            return v.weapons;
        case F::Button:
            return v.button;
        case F::OldButtons:
            return v.oldbuttons;
        case F::Impulse:
            return v.impulse;
        case F::ColorMap:
            return v.colormap;
        case F::Team:
            return v.team;
        case F::LightLevel:
            return v.light_level;
        case F::FixAngle:
            return v.fixangle;
        case F::PlayerClass:
            return v.playerclass;
        case F::WeaponAnim:
            return v.weaponanim;
        case F::PushMsec:
            return v.pushmsec;
        case F::BInDuck:
            return v.bInDuck;
        case F::GroupInfo:
            return v.groupinfo;
        case F::IUser1:
            return v.iuser1;
        case F::IUser2:
            return v.iuser2;
        case F::IUser3:
            return v.iuser3;
        case F::IUser4:
            return v.iuser4;
        default:
            return 0;
        }
    }

    bool SetEntVarsInt(int index, hl::scripting::EntVarsFieldId field, int value) noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return false;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return false;
        entvars_t& v = ent->v;
        switch (field) {
        case F::DeadFlag:
            v.deadflag = value;
            return true;
        case F::Effects:
            v.effects = value;
            return true;
        case F::Skin:
            v.skin = value;
            return true;
        case F::Body:
            v.body = value;
            return true;
        case F::Sequence:
            v.sequence = value;
            return true;
        case F::GaitSequence:
            v.gaitsequence = value;
            return true;
        case F::Solid:
            v.solid = value;
            return true;
        case F::MoveType:
            v.movetype = value;
            return true;
        case F::Flags:
            v.flags = value;
            return true;
        case F::SpawnFlags:
            v.spawnflags = value;
            return true;
        case F::WaterLevel:
            v.waterlevel = value;
            return true;
        case F::WaterType:
            v.watertype = value;
            return true;
        case F::RenderMode:
            v.rendermode = value;
            return true;
        case F::RenderFx:
            v.renderfx = value;
            return true;
        case F::ModelIndex:
            v.modelindex = value;
            return true;
        case F::ViewModel:
            v.viewmodel = value;
            return true;
        case F::WeaponModel:
            v.weaponmodel = value;
            return true;
        case F::Weapons:
            v.weapons = value;
            return true;
        case F::Button:
            v.button = value;
            return true;
        case F::OldButtons:
            v.oldbuttons = value;
            return true;
        case F::Impulse:
            v.impulse = value;
            return true;
        case F::ColorMap:
            v.colormap = value;
            return true;
        case F::Team:
            v.team = value;
            return true;
        case F::LightLevel:
            v.light_level = value;
            return true;
        case F::FixAngle:
            v.fixangle = value;
            return true;
        case F::PlayerClass:
            v.playerclass = value;
            return true;
        case F::WeaponAnim:
            v.weaponanim = value;
            return true;
        case F::PushMsec:
            v.pushmsec = value;
            return true;
        case F::BInDuck:
            v.bInDuck = value;
            return true;
        case F::GroupInfo:
            v.groupinfo = value;
            return true;
        case F::IUser1:
            v.iuser1 = value;
            return true;
        case F::IUser2:
            v.iuser2 = value;
            return true;
        case F::IUser3:
            v.iuser3 = value;
            return true;
        case F::IUser4:
            v.iuser4 = value;
            return true;
        default:
            return false;
        }
    }

    std::string GetEntVarsString(int index, hl::scripting::EntVarsFieldId field) const override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return "";
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return "";
        const entvars_t& v = ent->v;
        string_t st = 0;
        switch (field) {
        case F::Classname:
            st = v.classname;
            break;
        case F::Globalname:
            st = v.globalname;
            break;
        case F::Targetname:
            st = v.targetname;
            break;
        case F::Target:
            st = v.target;
            break;
        case F::Netname:
            st = v.netname;
            break;
        case F::Message:
            st = v.message;
            break;
        case F::Model:
            st = v.model;
            break;
        case F::Noise:
            st = v.noise;
            break;
        case F::Noise1:
            st = v.noise1;
            break;
        case F::Noise2:
            st = v.noise2;
            break;
        case F::Noise3:
            st = v.noise3;
            break;
        default:
            return "";
        }
        return st != 0 ? std::string(STRING(st)) : std::string();
    }

    bool SetEntVarsString(int index, hl::scripting::EntVarsFieldId field, const std::string& value) override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index) || g_engfuncs.pfnAllocString == nullptr)
            return false;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return false;
        const string_t st = g_engfuncs.pfnAllocString(value.c_str());
        entvars_t& v = ent->v;
        switch (field) {
        case F::Classname:
            v.classname = st;
            return true;
        case F::Globalname:
            v.globalname = st;
            return true;
        case F::Targetname:
            v.targetname = st;
            return true;
        case F::Target:
            v.target = st;
            return true;
        case F::Netname:
            v.netname = st;
            return true;
        case F::Message:
            v.message = st;
            return true;
        case F::Model:
            v.model = st;
            return true;
        case F::Noise:
            v.noise = st;
            return true;
        case F::Noise1:
            v.noise1 = st;
            return true;
        case F::Noise2:
            v.noise2 = st;
            return true;
        case F::Noise3:
            v.noise3 = st;
            return true;
        default:
            return false;
        }
    }

    hl::scripting::Vec3Value GetEntVarsVec(int index, hl::scripting::EntVarsFieldId field) const noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        hl::scripting::Vec3Value out{};
        if (!IsEdictSlotLive(index))
            return out;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return out;
        const entvars_t& v = ent->v;
        const vec3_t* src = nullptr;
        switch (field) {
        case F::Origin:
            src = &v.origin;
            break;
        case F::OldOrigin:
            src = &v.oldorigin;
            break;
        case F::Velocity:
            src = &v.velocity;
            break;
        case F::BaseVelocity:
            src = &v.basevelocity;
            break;
        case F::MoveDir:
            src = &v.movedir;
            break;
        case F::Angles:
            src = &v.angles;
            break;
        case F::AVelocity:
            src = &v.avelocity;
            break;
        case F::PunchAngle:
            src = &v.punchangle;
            break;
        case F::VAngle:
            src = &v.v_angle;
            break;
        case F::AbsMin:
            src = &v.absmin;
            break;
        case F::AbsMax:
            src = &v.absmax;
            break;
        case F::Mins:
            src = &v.mins;
            break;
        case F::Maxs:
            src = &v.maxs;
            break;
        case F::Size:
            src = &v.size;
            break;
        case F::ViewOfs:
            src = &v.view_ofs;
            break;
        case F::RenderColor:
            src = &v.rendercolor;
            break;
        case F::VUser1:
            src = &v.vuser1;
            break;
        case F::VUser2:
            src = &v.vuser2;
            break;
        case F::VUser3:
            src = &v.vuser3;
            break;
        case F::VUser4:
            src = &v.vuser4;
            break;
        default:
            return out;
        }
        out.x = src->x;
        out.y = src->y;
        out.z = src->z;
        return out;
    }

    bool SetEntVarsVec(int index, hl::scripting::EntVarsFieldId field,
                       const hl::scripting::Vec3Value& value) noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return false;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return false;
        entvars_t& v = ent->v;
        vec3_t* dst = nullptr;
        switch (field) {
        case F::Origin:
            dst = &v.origin;
            break;
        case F::OldOrigin:
            dst = &v.oldorigin;
            break;
        case F::Velocity:
            dst = &v.velocity;
            break;
        case F::BaseVelocity:
            dst = &v.basevelocity;
            break;
        case F::MoveDir:
            dst = &v.movedir;
            break;
        case F::Angles:
            dst = &v.angles;
            break;
        case F::AVelocity:
            dst = &v.avelocity;
            break;
        case F::PunchAngle:
            dst = &v.punchangle;
            break;
        case F::VAngle:
            dst = &v.v_angle;
            break;
        case F::AbsMin:
            dst = &v.absmin;
            break;
        case F::AbsMax:
            dst = &v.absmax;
            break;
        case F::Mins:
            dst = &v.mins;
            break;
        case F::Maxs:
            dst = &v.maxs;
            break;
        case F::Size:
            dst = &v.size;
            break;
        case F::ViewOfs:
            dst = &v.view_ofs;
            break;
        case F::RenderColor:
            dst = &v.rendercolor;
            break;
        case F::VUser1:
            dst = &v.vuser1;
            break;
        case F::VUser2:
            dst = &v.vuser2;
            break;
        case F::VUser3:
            dst = &v.vuser3;
            break;
        case F::VUser4:
            dst = &v.vuser4;
            break;
        default:
            return false;
        }
        dst->x = value.x;
        dst->y = value.y;
        dst->z = value.z;
        return true;
    }

    int GetEntVarsEdict(int index, hl::scripting::EntVarsFieldId field) const noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index) || g_engfuncs.pfnIndexOfEdict == nullptr)
            return -1;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return -1;
        const entvars_t& v = ent->v;
        edict_t* target = nullptr;
        switch (field) {
        case F::Owner:
            target = v.owner;
            break;
        case F::Enemy:
            target = v.enemy;
            break;
        case F::AimEnt:
            target = v.aiment;
            break;
        case F::GroundEntity:
            target = v.groundentity;
            break;
        case F::Chain:
            target = v.chain;
            break;
        case F::DmgInflictor:
            target = v.dmg_inflictor;
            break;
        case F::EUser1:
            target = v.euser1;
            break;
        case F::EUser2:
            target = v.euser2;
            break;
        case F::EUser3:
            target = v.euser3;
            break;
        case F::EUser4:
            target = v.euser4;
            break;
        default:
            return -1;
        }
        return (target != nullptr && !target->free) ? g_engfuncs.pfnIndexOfEdict(target) : -1;
    }

    bool SetEntVarsEdict(int index, hl::scripting::EntVarsFieldId field, int targetIndex) noexcept override {
        using F = hl::scripting::EntVarsFieldId;
        if (!IsEdictSlotLive(index))
            return false;
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr)
            return false;
        edict_t* target = nullptr;
        if (targetIndex >= 0 && IsEdictSlotLive(targetIndex)) {
            target = g_engfuncs.pfnPEntityOfEntIndex(targetIndex);
        }
        entvars_t& v = ent->v;
        switch (field) {
        case F::Owner:
            v.owner = target;
            return true;
        case F::Enemy:
            v.enemy = target;
            return true;
        case F::AimEnt:
            v.aiment = target;
            return true;
        case F::GroundEntity:
            v.groundentity = target;
            return true;
        case F::Chain:
            v.chain = target;
            return true;
        case F::DmgInflictor:
            v.dmg_inflictor = target;
            return true;
        case F::EUser1:
            v.euser1 = target;
            return true;
        case F::EUser2:
            v.euser2 = target;
            return true;
        case F::EUser3:
            v.euser3 = target;
            return true;
        case F::EUser4:
            v.euser4 = target;
            return true;
        default:
            return false;
        }
    }

    float GetGlobalFrametime() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->frametime : 0.0f;
    }
    int GetGlobalMaxClients() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->maxClients : 0;
    }
    float GetGlobalDeathmatch() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->deathmatch : 0.0f;
    }
    float GetGlobalCoop() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->coop : 0.0f;
    }
    float GetGlobalTeamplay() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->teamplay : 0.0f;
    }
    hl::scripting::Vec3Value GetGlobalVForward() const noexcept override {
        return gpGlobals != nullptr
                   ? hl::scripting::Vec3Value{gpGlobals->v_forward.x, gpGlobals->v_forward.y, gpGlobals->v_forward.z}
                   : hl::scripting::Vec3Value{};
    }
    hl::scripting::Vec3Value GetGlobalVRight() const noexcept override {
        return gpGlobals != nullptr
                   ? hl::scripting::Vec3Value{gpGlobals->v_right.x, gpGlobals->v_right.y, gpGlobals->v_right.z}
                   : hl::scripting::Vec3Value{};
    }
    hl::scripting::Vec3Value GetGlobalVUp() const noexcept override {
        return gpGlobals != nullptr ? hl::scripting::Vec3Value{gpGlobals->v_up.x, gpGlobals->v_up.y, gpGlobals->v_up.z}
                                    : hl::scripting::Vec3Value{};
    }

#ifdef HL_ENABLE_STAGE3_CODEGEN
    int GetEntityFieldInt(int idx, int fieldId) const noexcept override {
        return hl::scripting::generated::HL_GetEntityFieldInt(idx, fieldId);
    }
    bool SetEntityFieldInt(int idx, int fieldId, int v) noexcept override {
        return hl::scripting::generated::HL_SetEntityFieldInt(idx, fieldId, v);
    }
    float GetEntityFieldFloat(int idx, int fieldId) const noexcept override {
        return hl::scripting::generated::HL_GetEntityFieldFloat(idx, fieldId);
    }
    bool SetEntityFieldFloat(int idx, int fieldId, float v) noexcept override {
        return hl::scripting::generated::HL_SetEntityFieldFloat(idx, fieldId, v);
    }
    bool GetEntityFieldBool(int idx, int fieldId) const noexcept override {
        return hl::scripting::generated::HL_GetEntityFieldBool(idx, fieldId);
    }
    bool SetEntityFieldBool(int idx, int fieldId, bool v) noexcept override {
        return hl::scripting::generated::HL_SetEntityFieldBool(idx, fieldId, v);
    }
    hl::scripting::Vec3Value GetEntityFieldVec(int idx, int fieldId) const noexcept override {
        return hl::scripting::generated::HL_GetEntityFieldVec(idx, fieldId);
    }
    bool SetEntityFieldVec(int idx, int fieldId, const hl::scripting::Vec3Value& v) noexcept override {
        return hl::scripting::generated::HL_SetEntityFieldVec(idx, fieldId, v);
    }
    std::string GetEntityFieldString(int idx, int fieldId) const override {
        return hl::scripting::generated::HL_GetEntityFieldString(idx, fieldId);
    }
    bool SetEntityFieldString(int idx, int fieldId, const std::string& v) override {
        return hl::scripting::generated::HL_SetEntityFieldString(idx, fieldId, v);
    }
    int GetEntityFieldEdict(int idx, int fieldId) const noexcept override {
        return hl::scripting::generated::HL_GetEntityFieldEdict(idx, fieldId);
    }
    bool SetEntityFieldEdict(int idx, int fieldId, int t) noexcept override {
        return hl::scripting::generated::HL_SetEntityFieldEdict(idx, fieldId, t);
    }
    int CallBaseTakeDamage(int idx, hl::scripting::BaseClassId bc, int inf, int atk, float dmg, int bits) override {
        return hl::scripting::generated::HL_CallBaseTakeDamage(idx, bc, inf, atk, dmg, bits);
    }
    void CallBaseSpawn(int idx, hl::scripting::BaseClassId bc) override {
        hl::scripting::generated::HL_CallBaseSpawn(idx, bc);
    }
    void CallBasePrecache(int idx, hl::scripting::BaseClassId bc) override {
        hl::scripting::generated::HL_CallBasePrecache(idx, bc);
    }
    bool IsEntityOfClass(int idx, hl::scripting::BaseClassId cls) const noexcept override {
        return hl::scripting::generated::HL_IsEntityOfClass(idx, cls);
    }

    int PrecacheModel(const std::string& path) override {
        return g_engfuncs.pfnPrecacheModel != nullptr ? g_engfuncs.pfnPrecacheModel(const_cast<char*>(path.c_str()))
                                                      : 0;
    }
    int PrecacheSound(const std::string& path) override {
        return g_engfuncs.pfnPrecacheSound != nullptr ? g_engfuncs.pfnPrecacheSound(const_cast<char*>(path.c_str()))
                                                      : 0;
    }
    void SetEntityModel(int idx, const std::string& model) override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr && g_engfuncs.pfnSetModel != nullptr) {
            g_engfuncs.pfnSetModel(e, const_cast<char*>(model.c_str()));
        }
    }
    void SetEntitySize(int idx, const hl::scripting::Vec3Value& mins, const hl::scripting::Vec3Value& maxs) override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr) {
            UTIL_SetSize(&e->v, Vector(mins.x, mins.y, mins.z), Vector(maxs.x, maxs.y, maxs.z));
        }
    }
    void SetEntityOrigin(int idx, const hl::scripting::Vec3Value& origin) override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr) {
            UTIL_SetOrigin(&e->v, Vector(origin.x, origin.y, origin.z));
        }
    }
    void EmitSound(int idx, int channel, const std::string& sample, float vol, float attn, int flags,
                   int pitch) override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr && g_engfuncs.pfnEmitSound != nullptr) {
            g_engfuncs.pfnEmitSound(e, channel, sample.c_str(), vol, attn, flags, pitch);
        }
    }
    void PlaySentence(int idx, const std::string& group, float vol, float attn, int flags, int pitch) override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr) {
            SENTENCEG_PlayRndSz(e, group.c_str(), vol, attn, flags, pitch);
        }
    }
    void InsertSound(int type, const hl::scripting::Vec3Value& origin, int volume, float duration) override {
        CSoundEnt::InsertSound(type, Vector(origin.x, origin.y, origin.z), volume, duration);
    }
    int RandomLong(int low, int high) noexcept override {
        return g_engfuncs.pfnRandomLong != nullptr ? g_engfuncs.pfnRandomLong(low, high) : low;
    }
    float RandomFloat(float low, float high) noexcept override {
        return g_engfuncs.pfnRandomFloat != nullptr ? g_engfuncs.pfnRandomFloat(low, high) : low;
    }
    void MakeVectors(const hl::scripting::Vec3Value& angles) noexcept override {
        if (g_engfuncs.pfnMakeVectors != nullptr) {
            float a[3] = {angles.x, angles.y, angles.z};
            g_engfuncs.pfnMakeVectors(a);
        }
    }
    void MakeAimVectors(const hl::scripting::Vec3Value& angles) noexcept override {
        UTIL_MakeAimVectors(Vector(angles.x, angles.y, angles.z));
    }
    float VecToYaw(const hl::scripting::Vec3Value& dir) const noexcept override {
        return UTIL_VecToYaw(Vector(dir.x, dir.y, dir.z));
    }
    hl::scripting::Vec3Value VectorAngles(const hl::scripting::Vec3Value& dir) const noexcept override {
        const Vector r = UTIL_VecToAngles(Vector(dir.x, dir.y, dir.z));
        return {r.x, r.y, r.z};
    }
    hl::scripting::TraceResultValue TraceLine(const hl::scripting::Vec3Value& start,
                                              const hl::scripting::Vec3Value& end, int igmon,
                                              int ignoreIdx) const noexcept override {
        TraceResult tr{};
        edict_t* ignore = ResolveLiveEdict(ignoreIdx);
        UTIL_TraceLine(Vector(start.x, start.y, start.z), Vector(end.x, end.y, end.z),
                       static_cast<IGNORE_MONSTERS>(igmon), ignore, &tr);
        hl::scripting::TraceResultValue out;
        out.fAllSolid = tr.fAllSolid != 0;
        out.fStartSolid = tr.fStartSolid != 0;
        out.fInOpen = tr.fInOpen != 0;
        out.fInWater = tr.fInWater != 0;
        out.flFraction = tr.flFraction;
        out.vecEndPos = {tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z};
        out.vecPlaneNormal = {tr.vecPlaneNormal.x, tr.vecPlaneNormal.y, tr.vecPlaneNormal.z};
        out.hitEdictIndex = (tr.pHit != nullptr && !tr.pHit->free && g_engfuncs.pfnIndexOfEdict != nullptr)
                                ? g_engfuncs.pfnIndexOfEdict(tr.pHit)
                                : -1;
        out.iHitgroup = tr.iHitgroup;
        return out;
    }
    hl::scripting::TraceResultValue TraceHull(const hl::scripting::Vec3Value& start,
                                              const hl::scripting::Vec3Value& end, int igmon, int hull,
                                              int ignoreIdx) const noexcept override {
        TraceResult tr{};
        edict_t* ignore = ResolveLiveEdict(ignoreIdx);
        UTIL_TraceHull(Vector(start.x, start.y, start.z), Vector(end.x, end.y, end.z),
                       static_cast<IGNORE_MONSTERS>(igmon), hull, ignore, &tr);
        hl::scripting::TraceResultValue out;
        out.fAllSolid = tr.fAllSolid != 0;
        out.fStartSolid = tr.fStartSolid != 0;
        out.fInOpen = tr.fInOpen != 0;
        out.fInWater = tr.fInWater != 0;
        out.flFraction = tr.flFraction;
        out.vecEndPos = {tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z};
        out.vecPlaneNormal = {tr.vecPlaneNormal.x, tr.vecPlaneNormal.y, tr.vecPlaneNormal.z};
        out.hitEdictIndex = (tr.pHit != nullptr && !tr.pHit->free && g_engfuncs.pfnIndexOfEdict != nullptr)
                                ? g_engfuncs.pfnIndexOfEdict(tr.pHit)
                                : -1;
        out.iHitgroup = tr.iHitgroup;
        return out;
    }
    hl::scripting::Vec3Value VecCheckThrow(int idx, const hl::scripting::Vec3Value& src,
                                           const hl::scripting::Vec3Value& spot, float speed,
                                           float gravMul) const noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e == nullptr) {
            return {};
        }
        const Vector r =
            ::VecCheckThrow(&e->v, Vector(src.x, src.y, src.z), Vector(spot.x, spot.y, spot.z), speed, gravMul);
        return {r.x, r.y, r.z};
    }
    hl::scripting::Vec3Value VecCheckToss(int idx, const hl::scripting::Vec3Value& src,
                                          const hl::scripting::Vec3Value& spot, float gravMul) const noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e == nullptr) {
            return {};
        }
        const Vector r = ::VecCheckToss(&e->v, Vector(src.x, src.y, src.z), Vector(spot.x, spot.y, spot.z), gravMul);
        return {r.x, r.y, r.z};
    }
    int DropToFloor(int idx) noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        return (e != nullptr && g_engfuncs.pfnDropToFloor != nullptr) ? g_engfuncs.pfnDropToFloor(e) : 0;
    }
    int DropItem(int idx, const std::string& itemClass, const hl::scripting::Vec3Value& pos,
                 const hl::scripting::Vec3Value& ang) override {
        CBaseMonster* m = ResolveMonster(idx);
        if (m == nullptr) {
            return -1;
        }
        CBaseEntity* item =
            m->DropItem(const_cast<char*>(itemClass.c_str()), Vector(pos.x, pos.y, pos.z), Vector(ang.x, ang.y, ang.z));
        return (item != nullptr && item->pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
                   ? g_engfuncs.pfnIndexOfEdict(ENT(item->pev))
                   : -1;
    }
    void BloodDrips(const hl::scripting::Vec3Value& origin, const hl::scripting::Vec3Value& dir, int color,
                    int amount) noexcept override {
        UTIL_BloodDrips(Vector(origin.x, origin.y, origin.z), Vector(dir.x, dir.y, dir.z), color, amount);
    }
    void Ricochet(const hl::scripting::Vec3Value& pos, float scale) noexcept override {
        UTIL_Ricochet(Vector(pos.x, pos.y, pos.z), scale);
    }
    void EjectBrass(const hl::scripting::Vec3Value& origin, const hl::scripting::Vec3Value& vel, float rot,
                    int modelIdx, int soundType) noexcept override {
        ::EjectBrass(Vector(origin.x, origin.y, origin.z), Vector(vel.x, vel.y, vel.z), rot, modelIdx, soundType);
    }
    void ClearMultiDamage() noexcept override {
        ::ClearMultiDamage();
    }
    void ApplyMultiDamage(int infIdx, int atkIdx) noexcept override {
        edict_t* infE = ResolveLiveEdict(infIdx);
        edict_t* atkE = ResolveLiveEdict(atkIdx);
        if (infE != nullptr && atkE != nullptr) {
            ::ApplyMultiDamage(&infE->v, &atkE->v);
        }
    }
    int ShootTimedGrenade(int ownerIdx, const hl::scripting::Vec3Value& src, const hl::scripting::Vec3Value& vel,
                          float time) override {
        edict_t* o = ResolveLiveEdict(ownerIdx);
        CGrenade* g = CGrenade::ShootTimed(o != nullptr ? &o->v : nullptr, Vector(src.x, src.y, src.z),
                                           Vector(vel.x, vel.y, vel.z), time);
        return (g != nullptr && g->pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
                   ? g_engfuncs.pfnIndexOfEdict(ENT(g->pev))
                   : -1;
    }
    int ShootContactGrenade(int ownerIdx, const hl::scripting::Vec3Value& src,
                            const hl::scripting::Vec3Value& vel) override {
        edict_t* o = ResolveLiveEdict(ownerIdx);
        CGrenade* g = CGrenade::ShootContact(o != nullptr ? &o->v : nullptr, Vector(src.x, src.y, src.z),
                                             Vector(vel.x, vel.y, vel.z));
        return (g != nullptr && g->pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
                   ? g_engfuncs.pfnIndexOfEdict(ENT(g->pev))
                   : -1;
    }
    float GetSkillFloat(const std::string& name) const noexcept override {
        if (name == "hgruntHealth")
            return gSkillData.hgruntHealth;
        if (name == "hgruntDmgKick")
            return gSkillData.hgruntDmgKick;
        if (name == "hgruntShotgunPellets")
            return gSkillData.hgruntShotgunPellets;
        if (name == "hgruntGrenadeSpeed")
            return gSkillData.hgruntGrenadeSpeed;
        if (name == "plrDmgCrowbar")
            return gSkillData.plrDmgCrowbar;
        return g_engfuncs.pfnCVarGetFloat != nullptr ? g_engfuncs.pfnCVarGetFloat(const_cast<char*>(name.c_str()))
                                                     : 0.0f;
    }
    hl::scripting::SoundInfoValue GetBestSound(int idx) const noexcept override {
        hl::scripting::SoundInfoValue out;
        CBaseMonster* m = ResolveMonster(idx);
        if (m == nullptr) {
            return out;
        }
        CSound* s = m->PBestSound();
        if (s != nullptr) {
            out.valid = true;
            out.origin = {s->m_vecOrigin.x, s->m_vecOrigin.y, s->m_vecOrigin.z};
            out.type = s->m_iType;
            out.volume = s->m_iVolume;
        }
        return out;
    }

    void EntityFireBullets(int idx, std::uint32_t shots, const hl::scripting::Vec3Value& src,
                           const hl::scripting::Vec3Value& dir, const hl::scripting::Vec3Value& spread, float dist,
                           int bulletType, int tracerFreq, int dmg, int atkIdx) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return;
        }
        edict_t* atkE = ResolveLiveEdict(atkIdx);
        ent->FireBullets(shots, Vector(src.x, src.y, src.z), Vector(dir.x, dir.y, dir.z),
                         Vector(spread.x, spread.y, spread.z), dist, bulletType, tracerFreq, dmg,
                         atkE != nullptr ? &atkE->v : nullptr);
    }
    hl::scripting::Vec3Value EntityCenter(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return {};
        }
        const Vector c = ent->Center();
        return {c.x, c.y, c.z};
    }
    hl::scripting::Vec3Value EntityEyePosition(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return {};
        }
        const Vector c = ent->EyePosition();
        return {c.x, c.y, c.z};
    }
    bool EntityFVisibleVec(int idx, const hl::scripting::Vec3Value& origin) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr && ent->FVisible(Vector(origin.x, origin.y, origin.z)) != 0;
    }
    bool EntityFInViewConeVec(int idx, const hl::scripting::Vec3Value& origin) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        Vector tmp(origin.x, origin.y, origin.z);
        return m != nullptr && m->FInViewCone(&tmp) != 0;
    }

    void AnimSetBodygroup(int idx, int group, int val) noexcept override {
        if (CBaseAnimating* a = ResolveAnimating(idx)) {
            a->SetBodygroup(group, val);
        }
    }
    int AnimGetBodygroup(int idx, int group) const noexcept override {
        CBaseAnimating* a = ResolveAnimating(idx);
        return a != nullptr ? a->GetBodygroup(group) : 0;
    }
    void AnimGetAttachment(int idx, int att, hl::scripting::Vec3Value& origin,
                           hl::scripting::Vec3Value& angles) const noexcept override {
        origin = {};
        angles = {};
        if (CBaseAnimating* a = ResolveAnimating(idx)) {
            Vector o, an;
            a->GetAttachment(att, o, an);
            origin = {o.x, o.y, o.z};
            angles = {an.x, an.y, an.z};
        }
    }
    int AnimLookupActivity(int idx, int act) noexcept override {
        CBaseAnimating* a = ResolveAnimating(idx);
        return a != nullptr ? a->LookupActivity(act) : -1;
    }
    void AnimResetSequenceInfo(int idx) noexcept override {
        if (CBaseAnimating* a = ResolveAnimating(idx)) {
            a->ResetSequenceInfo();
        }
    }
    float AnimSetBoneController(int idx, int ctrl, float val) noexcept override {
        CBaseAnimating* a = ResolveAnimating(idx);
        return a != nullptr ? a->SetBoneController(ctrl, val) : 0.0f;
    }

    void MonsterInit(int idx) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->MonsterInit();
        }
    }
    void MonsterInitDead(int idx) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->MonsterInitDead();
        }
    }
    bool MonsterHasConditions(int idx, int c) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->HasConditions(c) != 0;
    }
    void MonsterSetConditions(int idx, int c) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->SetConditions(c);
        }
    }
    void MonsterClearConditions(int idx, int c) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->ClearConditions(c);
        }
    }
    bool MonsterHasMemory(int idx, int mem) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->HasMemory(mem) != 0;
    }
    void MonsterRemember(int idx, int mem) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->Remember(mem);
        }
    }
    void MonsterForget(int idx, int mem) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->Forget(mem);
        }
    }
    void MonsterTaskComplete(int idx) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->TaskComplete();
        }
    }
    void MonsterTaskFail(int idx) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->TaskFail();
        }
    }
    void MonsterChangeSchedule(int idx, int schedId) override;
    int MonsterGetIdealState(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr ? static_cast<int>(m->m_IdealMonsterState) : 0;
    }
    void MonsterSetIdealState(int idx, int st) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->m_IdealMonsterState = static_cast<MONSTERSTATE>(st);
        }
    }
    bool MonsterMovementIsComplete(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m == nullptr || m->MovementIsComplete() != 0;
    }
    void MonsterRouteClear(int idx) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->RouteClear();
        }
    }
    bool MonsterFRouteClear(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m == nullptr || m->FRouteClear() != 0;
    }
    void MonsterMakeIdealYaw(int idx, const hl::scripting::Vec3Value& target) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->MakeIdealYaw(Vector(target.x, target.y, target.z));
        }
    }
    float MonsterChangeYaw(int idx, int speed) noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr ? m->ChangeYaw(speed) : 0.0f;
    }
    bool MonsterFacingIdeal(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->FacingIdeal() != 0;
    }
    void MonsterSpawnBlood(int idx, const hl::scripting::Vec3Value& spot, int color, float dmg) noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        if (m != nullptr) {
            ::SpawnBlood(Vector(spot.x, spot.y, spot.z), color, dmg);
        }
    }
    hl::scripting::TaskValue MonsterGetCurrentTask(int idx) const noexcept override {
        hl::scripting::TaskValue out;
        if (CBaseMonster* m = ResolveMonster(idx)) {
            if (Task_t* t = m->GetTask()) {
                out.iTask = t->iTask;
                out.flData = t->flData;
            }
        }
        return out;
    }
    bool MonsterHasEnemy(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->m_hEnemy != nullptr;
    }
    int MonsterGetEnemy(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        if (m == nullptr) {
            return -1;
        }
        edict_t* e = m->m_hEnemy.Get();
        return (e != nullptr && !e->free && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
    }
    hl::scripting::Vec3Value MonsterGetEnemyLKP(int idx) const noexcept override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr ? hl::scripting::Vec3Value{m->m_vecEnemyLKP.x, m->m_vecEnemyLKP.y, m->m_vecEnemyLKP.z}
                            : hl::scripting::Vec3Value{};
    }
    void MonsterSetEnemyLKP(int idx, const hl::scripting::Vec3Value& pos) noexcept override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->m_vecEnemyLKP = Vector(pos.x, pos.y, pos.z);
        }
    }

    int CallBaseIRelationship(int idx, int targetIdx) override {
        CBaseMonster* m = ResolveMonster(idx);
        CBaseEntity* t = ResolveBaseEntity(targetIdx);
        return (m != nullptr && t != nullptr) ? m->CBaseMonster::IRelationship(t) : 0;
    }
    void CallBaseTraceAttack(int idx, int atkIdx, float dmg, const hl::scripting::Vec3Value& dir,
                             const hl::scripting::TraceResultValue& trIn, int bits) override {
        CBaseMonster* m = ResolveMonster(idx);
        if (m == nullptr) {
            return;
        }
        edict_t* atkE = ResolveLiveEdict(atkIdx);
        TraceResult tr{};
        tr.fAllSolid = trIn.fAllSolid ? 1 : 0;
        tr.fStartSolid = trIn.fStartSolid ? 1 : 0;
        tr.fInOpen = trIn.fInOpen ? 1 : 0;
        tr.fInWater = trIn.fInWater ? 1 : 0;
        tr.flFraction = trIn.flFraction;
        tr.vecEndPos = Vector(trIn.vecEndPos.x, trIn.vecEndPos.y, trIn.vecEndPos.z);
        tr.vecPlaneNormal = Vector(trIn.vecPlaneNormal.x, trIn.vecPlaneNormal.y, trIn.vecPlaneNormal.z);
        tr.pHit = ResolveLiveEdict(trIn.hitEdictIndex);
        tr.iHitgroup = trIn.iHitgroup;
        m->CBaseMonster::TraceAttack(atkE != nullptr ? &atkE->v : nullptr, dmg, Vector(dir.x, dir.y, dir.z), &tr, bits);
    }
    void CallBaseStartTask(int idx, const hl::scripting::TaskValue& task) override {
        if (CSquadMonster* s = ResolveSquad(idx)) {
            Task_t t{task.iTask, task.flData};
            s->CSquadMonster::StartTask(&t);
        } else if (CBaseMonster* m = ResolveMonster(idx)) {
            Task_t t{task.iTask, task.flData};
            m->CBaseMonster::StartTask(&t);
        }
    }
    void CallBaseRunTask(int idx, const hl::scripting::TaskValue& task) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            Task_t t{task.iTask, task.flData};
            m->CBaseMonster::RunTask(&t);
        }
    }
    void CallBaseHandleAnimEvent(int idx, const hl::scripting::MonsterEventValue& evt) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            MonsterEvent_t me{evt.eventId, const_cast<char*>(evt.options.c_str())};
            m->CBaseMonster::HandleAnimEvent(&me);
        }
    }
    void CallBaseSetActivity(int idx, int act) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->CBaseMonster::SetActivity(static_cast<Activity>(act));
        }
    }
    int CallBaseGetSchedule(int idx) override {
        CBaseMonster* m = ResolveMonster(idx);
        if (m == nullptr) {
            return SCHED_FAIL;
        }
        Schedule_t* sched = m->CBaseMonster::GetSchedule();
        if (sched == nullptr) {
            return SCHED_FAIL;
        }
        for (int id = SCHED_NONE + 1; id < LAST_COMMON_SCHEDULE; ++id) {
            if (m->CBaseMonster::GetScheduleOfType(id) == sched) {
                return id;
            }
        }
        return SCHED_IDLE_STAND;
    }
    int CallBaseGetScheduleOfType(int idx, int st) override {
        (void)idx;
        return st;
    }
    void CallBasePrescheduleThink(int idx) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->CBaseMonster::PrescheduleThink();
        }
    }
    void CallBaseGibMonster(int idx) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->CBaseMonster::GibMonster();
        }
    }
    bool CallBaseFCanCheckAttacks(int idx) override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->CBaseMonster::FCanCheckAttacks() != 0;
    }
    bool CallBaseCheckMeleeAttack1(int idx, float dot, float dist) override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->CBaseMonster::CheckMeleeAttack1(dot, dist) != 0;
    }
    bool CallBaseCheckRangeAttack1(int idx, float dot, float dist) override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->CBaseMonster::CheckRangeAttack1(dot, dist) != 0;
    }
    bool CallBaseCheckRangeAttack2(int idx, float dot, float dist) override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr && m->CBaseMonster::CheckRangeAttack2(dot, dist) != 0;
    }
    int CallBaseISoundMask(int idx) override {
        CBaseMonster* m = ResolveMonster(idx);
        return m != nullptr ? m->CBaseMonster::ISoundMask() : 0;
    }
    void CallBaseSetYawSpeed(int idx) override {
        if (CBaseMonster* m = ResolveMonster(idx)) {
            m->CBaseMonster::SetYawSpeed();
        }
    }

    bool SquadInSquad(int idx) const noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        return s != nullptr && s->InSquad() != 0;
    }
    bool SquadIsLeader(int idx) const noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        return s != nullptr && s->IsLeader() != 0;
    }
    bool SquadOccupySlot(int idx, int slot) noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        return s != nullptr && s->OccupySlot(slot) != 0;
    }
    void SquadVacateSlot(int idx) noexcept override {
        if (CSquadMonster* s = ResolveSquad(idx)) {
            s->VacateSlot();
        }
    }
    bool SquadNoFriendlyFire(int idx) noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        return s == nullptr || s->NoFriendlyFire() != 0;
    }
    int SquadCount(int idx) const noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        return s != nullptr ? s->SquadCount() : 0;
    }
    int SquadRecruit(int idx, int radius, int maxMembers) override {
        CSquadMonster* s = ResolveSquad(idx);
        return s != nullptr ? s->SquadRecruit(radius, maxMembers) : 0;
    }
    int SquadMyLeader(int idx) const noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        if (s == nullptr) {
            return -1;
        }
        edict_t* e = s->m_hSquadLeader.Get();
        return (e != nullptr && !e->free && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
    }
    int SquadMember(int idx, int member) const noexcept override {
        CSquadMonster* s = ResolveSquad(idx);
        if (s == nullptr || member < 0 || member >= MAX_SQUAD_MEMBERS - 1) {
            return -1;
        }
        edict_t* e = s->m_hSquadMember[member].Get();
        return (e != nullptr && !e->free && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
    }
    void SquadCopyEnemy(int idx) noexcept override {
        if (CSquadMonster* s = ResolveSquad(idx)) {
            s->SquadCopyEnemyInfo();
        }
    }

    int EntityTakeDamage(int idx, int infIdx, int atkIdx, float dmg, int bits) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return 0;
        }
        edict_t* infE = ResolveLiveEdict(infIdx);
        edict_t* atkE = ResolveLiveEdict(atkIdx);
        return ent->TakeDamage(infE != nullptr ? &infE->v : nullptr, atkE != nullptr ? &atkE->v : nullptr, dmg, bits);
    }
    void EntityTraceAttack(int idx, int atkIdx, float dmg, const hl::scripting::Vec3Value& dir,
                           const hl::scripting::TraceResultValue& trIn, int bits) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return;
        }
        edict_t* atkE = ResolveLiveEdict(atkIdx);
        TraceResult tr = ToValveTrace(trIn);
        ent->TraceAttack(atkE != nullptr ? &atkE->v : nullptr, dmg, Vector(dir.x, dir.y, dir.z), &tr, bits);
    }
    std::uint32_t PrecacheEvent(int type, const std::string& path) override {
        return g_engfuncs.pfnPrecacheEvent != nullptr
                   ? static_cast<std::uint32_t>(g_engfuncs.pfnPrecacheEvent(type, path.c_str()))
                   : 0u;
    }
    void PlaybackEvent(int flags, int invokerIdx, std::uint32_t eventIdx, float delay,
                       const hl::scripting::Vec3Value& origin, const hl::scripting::Vec3Value& angles, float fp1,
                       float fp2, int ip1, int ip2, int bp1, int bp2) override {
        if (g_engfuncs.pfnPlaybackEvent == nullptr) {
            return;
        }
        edict_t* inv = ResolveLiveEdict(invokerIdx);
        float org[3] = {origin.x, origin.y, origin.z};
        float ang[3] = {angles.x, angles.y, angles.z};
        g_engfuncs.pfnPlaybackEvent(flags, inv, static_cast<unsigned short>(eventIdx), delay, org, ang, fp1, fp2, ip1,
                                    ip2, bp1, bp2);
    }
    void DecalGunshot(const hl::scripting::TraceResultValue& trIn, int bulletType) override {
        TraceResult tr = ToValveTrace(trIn);
        ::DecalGunshot(&tr, bulletType);
    }
    float TextureTypePlaySound(const hl::scripting::TraceResultValue& trIn, const hl::scripting::Vec3Value& src,
                               const hl::scripting::Vec3Value& end, int bulletType) override {
        TraceResult tr = ToValveTrace(trIn);
        return TEXTURETYPE_PlaySound(&tr, Vector(src.x, src.y, src.z), Vector(end.x, end.y, end.z), bulletType);
    }
    float GetWeaponTimeBase() const noexcept override {
        return UTIL_WeaponTimeBase();
    }
    bool IsMultiplayer() const noexcept override {
        return g_pGameRules != nullptr && g_pGameRules->IsMultiplayer() != 0;
    }
    bool IsEntityBSPModel(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr && ent->IsBSPModel() != 0;
    }
    bool CallBaseKeyValue(int idx, const std::string& k, const std::string& v) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent == nullptr) {
            return false;
        }
        KeyValueData kvd{};
        kvd.szKeyName = const_cast<char*>(k.c_str());
        kvd.szValue = const_cast<char*>(v.c_str());
        if (CSquadMonster* s = dynamic_cast<CSquadMonster*>(ent)) {
            s->CSquadMonster::KeyValue(&kvd);
        } else if (CBaseMonster* m = dynamic_cast<CBaseMonster*>(ent)) {
            m->CBaseMonster::KeyValue(&kvd);
        } else {
            ent->CBaseEntity::KeyValue(&kvd);
        }
        return kvd.fHandled != 0;
    }

    void WeaponFallInit(int idx) override {
        if (CBasePlayerItem* item = ResolveWeaponItem(idx)) {
            item->FallInit();
        }
    }
    int WeaponGetPlayer(int idx) const noexcept override {
        CBasePlayerItem* item = ResolveWeaponItem(idx);
        if (item == nullptr || item->m_pPlayer == nullptr || item->m_pPlayer->pev == nullptr ||
            g_engfuncs.pfnIndexOfEdict == nullptr) {
            return -1;
        }
        edict_t* e = ENT(item->m_pPlayer->pev);
        return (e != nullptr && !e->free) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
    }
    bool WeaponDefaultDeploy(int idx, const std::string& vm, const std::string& wm, int anim, const std::string& ext,
                             int skiplocal, int body) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        if (w == nullptr) {
            return false;
        }
        return w->DefaultDeploy(const_cast<char*>(vm.c_str()), const_cast<char*>(wm.c_str()), anim,
                                const_cast<char*>(ext.c_str()), skiplocal, body) != 0;
    }
    bool WeaponDefaultReload(int idx, int clipSize, int anim, float delay, int body) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr && w->DefaultReload(clipSize, anim, delay, body) != 0;
    }
    void WeaponSendAnim(int idx, int anim, int skiplocal, int body) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->SendWeaponAnim(anim, skiplocal, body);
        }
    }
    float WeaponGetNextAttackDelay(int idx, float delay) noexcept override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr ? w->GetNextAttackDelay(delay) : delay;
    }
    bool WeaponCallBaseDeploy(int idx) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr && w->CBasePlayerWeapon::Deploy() != 0;
    }
    void WeaponCallBaseHolster(int idx, int skiplocal) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::Holster(skiplocal);
        }
    }
    bool WeaponCallBaseCanDeploy(int idx) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr && w->CBasePlayerWeapon::CanDeploy() != 0;
    }
    bool WeaponCallBaseCanHolster(int idx) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr && w->CBasePlayerWeapon::CanHolster() != 0;
    }
    void WeaponCallBasePrimaryAttack(int idx) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::PrimaryAttack();
        }
    }
    void WeaponCallBaseSecondaryAttack(int idx) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::SecondaryAttack();
        }
    }
    void WeaponCallBaseReload(int idx) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::Reload();
        }
    }
    void WeaponCallBaseWeaponIdle(int idx) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::WeaponIdle();
        }
    }
    void WeaponCallBaseItemPostFrame(int idx) override {
        if (CBasePlayerWeapon* w = ResolveWeapon(idx)) {
            w->CBasePlayerWeapon::ItemPostFrame();
        }
    }
    bool WeaponCallBaseAddToPlayer(int idx, int playerIdx) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        CBasePlayer* p = ResolvePlayer(playerIdx);
        return (w != nullptr && p != nullptr) && w->CBasePlayerWeapon::AddToPlayer(p) != 0;
    }
    bool WeaponCallBaseUseDecrement(int idx) override {
        CBasePlayerWeapon* w = ResolveWeapon(idx);
        return w != nullptr && w->CBasePlayerWeapon::UseDecrement() != 0;
    }

    void PlayerSetAnimation(int idx, int anim) override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            p->SetAnimation(static_cast<PLAYER_ANIM>(anim));
        }
    }
    hl::scripting::Vec3Value PlayerGetGunPosition(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        if (p == nullptr) {
            return {};
        }
        const Vector g = p->GetGunPosition();
        return {g.x, g.y, g.z};
    }
    void PlayerSetNextAttack(int idx, float delay) override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            p->m_flNextAttack = delay;
        }
    }
    void PlayerSetWeaponVolume(int idx, int volume) override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            p->m_iWeaponVolume = volume;
        }
    }
    void PlayerAddPunchAngle(int idx, const hl::scripting::Vec3Value& delta) override {
        if (CBasePlayer* p = ResolvePlayer(idx); p != nullptr && p->pev != nullptr) {
            p->pev->punchangle.x += delta.x;
            p->pev->punchangle.y += delta.y;
            p->pev->punchangle.z += delta.z;
        }
    }

    bool GetRawEntVarsBinding(int idx, hl::scripting::RawEntVarsBinding& out) const noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e == nullptr) {
            return false;
        }
        out.rawPtr = &e->v;
        out.liveFreePtr = &e->free;
        out.liveSerialPtr = &e->serialnumber;
        out.cachedSerial = e->serialnumber;
        return true;
    }

    const hl::scripting::EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept override {
        static const hl::scripting::EntVarsLayoutDesc kDesc = []() {
            hl::scripting::EntVarsLayoutDesc d;
            hl::scripting::ScriptEntVars::FillIntrinsicLayout(d);
            d.fieldHealth = offsetof(entvars_t, health);
            d.fieldMaxHealth = offsetof(entvars_t, max_health);
            d.fieldYawSpeed = offsetof(entvars_t, yaw_speed);
            d.fieldNextThink = offsetof(entvars_t, nextthink);
            d.fieldDeadFlag = offsetof(entvars_t, deadflag);
            d.fieldFlags = offsetof(entvars_t, flags);
            d.fieldBody = offsetof(entvars_t, body);
            d.fieldEffects = offsetof(entvars_t, effects);
            d.fieldWeapons = offsetof(entvars_t, weapons);
            d.fieldSpawnFlags = offsetof(entvars_t, spawnflags);
            d.fieldOrigin = offsetof(entvars_t, origin);
            d.fieldAngles = offsetof(entvars_t, angles);
            d.fieldVAngle = offsetof(entvars_t, v_angle);
            d.fieldVelocity = offsetof(entvars_t, velocity);
            d.fieldPunchAngle = offsetof(entvars_t, punchangle);
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }

    hl::scripting::ScriptSkillData* GetSkillDataPtr() noexcept override {
        return reinterpret_cast<hl::scripting::ScriptSkillData*>(&::gSkillData);
    }

    int GetUserMsgId(const char* name) const noexcept override {
        if (name == nullptr)
            return 0;
        if (std::strcmp(name, "ItemPickup") == 0)
            return gmsgItemPickup;
        if (std::strcmp(name, "AmmoPickup") == 0)
            return gmsgAmmoPickup;
        if (std::strcmp(name, "WeapPickup") == 0)
            return gmsgWeapPickup;
        if (std::strcmp(name, "CurWeapon") == 0)
            return gmsgCurWeapon;
        if (std::strcmp(name, "Damage") == 0)
            return gmsgDamage;
        if (std::strcmp(name, "SetFOV") == 0)
            return gmsgSetFOV;
        return 0;
    }

    bool MessageBegin(int dest, int msgType, const hl::scripting::Vec3Value* origin, int edictIdx) noexcept override {
        if (m_msgOpen || g_engfuncs.pfnMessageBegin == nullptr || msgType <= 0 || msgType > 255)
            return false;
        edict_t* e = edictIdx >= 0 ? ResolveLiveEdict(edictIdx) : nullptr;
        if (dest == MSG_ONE || dest == MSG_ONE_UNRELIABLE) {
            if (e == nullptr || e->free || gpGlobals == nullptr || edictIdx < 1 || edictIdx > gpGlobals->maxClients) {
                return false;
            }
        }
        float org[3] = {origin ? origin->x : 0.0f, origin ? origin->y : 0.0f, origin ? origin->z : 0.0f};
        g_engfuncs.pfnMessageBegin(dest, msgType, origin != nullptr ? org : nullptr, e);
        m_msgOpen = true;
        return true;
    }
    void WriteByte(int v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteByte != nullptr)
            g_engfuncs.pfnWriteByte(v);
    }
    void WriteChar(int v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteChar != nullptr)
            g_engfuncs.pfnWriteChar(v);
    }
    void WriteShort(int v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteShort != nullptr)
            g_engfuncs.pfnWriteShort(v);
    }
    void WriteLong(int v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteLong != nullptr)
            g_engfuncs.pfnWriteLong(v);
    }
    void WriteAngle(float v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteAngle != nullptr)
            g_engfuncs.pfnWriteAngle(v);
    }
    void WriteCoord(float v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteCoord != nullptr)
            g_engfuncs.pfnWriteCoord(v);
    }
    void WriteString(const std::string& v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteString != nullptr)
            g_engfuncs.pfnWriteString(v.c_str());
    }
    void WriteEntity(int v) noexcept override {
        if (m_msgOpen && g_engfuncs.pfnWriteEntity != nullptr)
            g_engfuncs.pfnWriteEntity(v);
    }
    void MessageEnd() noexcept override {
        if (m_msgOpen) {
            m_msgOpen = false;
            if (g_engfuncs.pfnMessageEnd != nullptr)
                g_engfuncs.pfnMessageEnd();
        }
    }
    void MessageAbort() noexcept override {
        if (m_msgOpen) {
            m_msgOpen = false;
            if (g_engfuncs.pfnMessageEnd != nullptr)
                g_engfuncs.pfnMessageEnd();
        }
    }

    bool IsDeathmatch() const noexcept override {
        return g_pGameRules != nullptr && g_pGameRules->IsDeathmatch() != 0;
    }
    bool IsTeamplay() const noexcept override {
        return g_pGameRules != nullptr && g_pGameRules->IsTeamplay() != 0;
    }
    bool IsCoOp() const noexcept override {
        return g_pGameRules != nullptr && g_pGameRules->IsCoOp() != 0;
    }
    int GameRulesItemShouldRespawn(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CItem* item = ent != nullptr ? dynamic_cast<CItem*>(ent) : nullptr;
        return (g_pGameRules != nullptr && item != nullptr) ? g_pGameRules->ItemShouldRespawn(item) : 0;
    }
    float GameRulesFlItemRespawnTime(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CItem* item = ent != nullptr ? dynamic_cast<CItem*>(ent) : nullptr;
        return (g_pGameRules != nullptr && item != nullptr) ? g_pGameRules->FlItemRespawnTime(item) : 0.0f;
    }
    hl::scripting::Vec3Value GameRulesVecItemRespawnSpot(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CItem* item = ent != nullptr ? dynamic_cast<CItem*>(ent) : nullptr;
        if (g_pGameRules != nullptr && item != nullptr) {
            Vector v = g_pGameRules->VecItemRespawnSpot(item);
            return {v.x, v.y, v.z};
        }
        return GetEntityOrigin(idx);
    }
    int GameRulesWeaponShouldRespawn(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CBasePlayerItem* weap = ent != nullptr ? dynamic_cast<CBasePlayerItem*>(ent) : nullptr;
        return (g_pGameRules != nullptr && weap != nullptr) ? g_pGameRules->WeaponShouldRespawn(weap) : 0;
    }
    float GameRulesFlWeaponRespawnTime(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CBasePlayerItem* weap = ent != nullptr ? dynamic_cast<CBasePlayerItem*>(ent) : nullptr;
        return (g_pGameRules != nullptr && weap != nullptr) ? g_pGameRules->FlWeaponRespawnTime(weap) : 0.0f;
    }
    bool GameRulesCanHavePlayerItem(int pidx, int iidx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(pidx);
        CBaseEntity* it = ResolveBaseEntity(iidx);
        CBasePlayerItem* weap = it != nullptr ? dynamic_cast<CBasePlayerItem*>(it) : nullptr;
        return (g_pGameRules != nullptr && p != nullptr && weap != nullptr) &&
               g_pGameRules->CanHavePlayerItem(p, weap) != 0;
    }

    void StopSound(int idx, int chan, const std::string& sample) noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr)
            STOP_SOUND(e, chan, sample.c_str());
    }
    void EmitSoundSuit(int idx, const std::string& sample) noexcept override {
        edict_t* e = ResolveLiveEdict(idx);
        if (e != nullptr)
            EMIT_SOUND_SUIT(e, sample.c_str());
    }
    float SharedRandomFloat(std::uint32_t seed, float low, float high) const noexcept override {
        return UTIL_SharedRandomFloat(seed, low, high);
    }
    int SharedRandomLong(std::uint32_t seed, int low, int high) const noexcept override {
        return UTIL_SharedRandomLong(seed, low, high);
    }

    int EntityTakeHealth(int idx, float amt, int bits) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr ? ent->TakeHealth(amt, bits) : 0;
    }
    int EntityGiveAmmo(int idx, int count, const std::string& name, int maxAmmo) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr ? ent->GiveAmmo(count, const_cast<char*>(name.c_str()), maxAmmo) : -1;
    }
    bool EntityIsPlayer(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr && ent->IsPlayer() != 0;
    }
    void EntityUse(int idx, int actIdx, int callIdx, int useType, float val) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent != nullptr)
            ent->Use(ResolveBaseEntity(actIdx), ResolveBaseEntity(callIdx), static_cast<USE_TYPE>(useType), val);
    }
    void EntityTouch(int idx, int otherIdx) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        CBaseEntity* other = ResolveBaseEntity(otherIdx);
        if (ent != nullptr && other != nullptr)
            ent->Touch(other);
    }
    void EntitySubUseTargets(int idx, int actIdx, int useType, float val) override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        if (ent != nullptr)
            ent->SUB_UseTargets(ResolveBaseEntity(actIdx), static_cast<USE_TYPE>(useType), val);
    }
    int EntityObjectCaps(int idx) const noexcept override {
        CBaseEntity* ent = ResolveBaseEntity(idx);
        return ent != nullptr ? ent->ObjectCaps() : 0;
    }
    void FireTargets(const std::string& targetName, int actIdx, int callIdx, int useType, float val) override {
        ::FireTargets(targetName.c_str(), ResolveBaseEntity(actIdx), ResolveBaseEntity(callIdx),
                      static_cast<USE_TYPE>(useType), val);
    }
    int FindEntityByString(int startIdx, const std::string& field, const std::string& value) const override {
        if (g_engfuncs.pfnFindEntityByString == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr)
            return -1;
        edict_t* start = startIdx >= 0 ? ResolveLiveEdict(startIdx) : nullptr;
        edict_t* found = g_engfuncs.pfnFindEntityByString(start, field.c_str(), value.c_str());
        if (found == nullptr || FNullEnt(found) || found->free)
            return -1;
        return g_engfuncs.pfnIndexOfEdict(found);
    }
    int FindEntityInSphere(int startIdx, const hl::scripting::Vec3Value& center, float radius) const override {
        if (g_engfuncs.pfnFindEntityInSphere == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr)
            return -1;
        edict_t* start = startIdx >= 0 ? ResolveLiveEdict(startIdx) : nullptr;
        Vector c(center.x, center.y, center.z);
        edict_t* found = g_engfuncs.pfnFindEntityInSphere(start, c, radius);
        if (found == nullptr || FNullEnt(found) || found->free)
            return -1;
        return g_engfuncs.pfnIndexOfEdict(found);
    }
    void RadiusDamage(const hl::scripting::Vec3Value& src, int infIdx, int atkIdx, float dmg, float flRadius,
                      int classIgnore, int bits) override {
        edict_t* inf = infIdx >= 0 ? ResolveLiveEdict(infIdx) : nullptr;
        edict_t* atk = atkIdx >= 0 ? ResolveLiveEdict(atkIdx) : nullptr;
        if (inf == nullptr)
            inf = atk;
        if (inf == nullptr)
            return;
        Vector s(src.x, src.y, src.z);
        ::RadiusDamage(s, VARS(inf), atk ? VARS(atk) : VARS(inf), dmg, flRadius, classIgnore, bits);
    }

    hl::scripting::Vec3Value PlayerGetAutoaimVector(int idx, float delta) const noexcept override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            Vector v = p->GetAutoaimVector(delta);
            return {v.x, v.y, v.z};
        }
        return GetGlobalVForward();
    }
    hl::scripting::Vec3Value PlayerFireBulletsPlayer(int idx, std::uint32_t shots, const hl::scripting::Vec3Value& src,
                                                     const hl::scripting::Vec3Value& dir,
                                                     const hl::scripting::Vec3Value& spread, float dist, int bulletType,
                                                     int tracerFreq, int dmg, int atkIdx, int sharedRand) override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            edict_t* atk = atkIdx >= 0 ? ResolveLiveEdict(atkIdx) : nullptr;
            Vector v = p->FireBulletsPlayer(shots, Vector(src.x, src.y, src.z), Vector(dir.x, dir.y, dir.z),
                                            Vector(spread.x, spread.y, spread.z), dist, bulletType, tracerFreq, dmg,
                                            atk ? VARS(atk) : p->pev, sharedRand);
            return {v.x, v.y, v.z};
        }
        return dir;
    }
    void PlayerSetSuitUpdate(int idx, const std::string& name, bool fgroup, int noRepeat) override {
        if (CBasePlayer* p = ResolvePlayer(idx)) {
            p->SetSuitUpdate(const_cast<char*>(name.c_str()), fgroup ? TRUE : FALSE, noRepeat);
        }
    }
    float PlayerGetNextAttack(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_flNextAttack : 0.0f;
    }
    int PlayerGetWeaponVolume(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_iWeaponVolume : 0;
    }
    int PlayerGetWeaponFlash(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_iWeaponFlash : 0;
    }
    void PlayerSetWeaponFlash(int idx, int val) noexcept override {
        if (CBasePlayer* p = ResolvePlayer(idx))
            p->m_iWeaponFlash = val;
    }
    int PlayerGetExtraSoundTypes(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_iExtraSoundTypes : 0;
    }
    void PlayerSetExtraSoundTypes(int idx, int val) noexcept override {
        if (CBasePlayer* p = ResolvePlayer(idx))
            p->m_iExtraSoundTypes = val;
    }
    int PlayerGetButtonPressed(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_afButtonPressed : 0;
    }
    int PlayerGetButtonLast(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_afButtonLast : 0;
    }
    int PlayerGetButtonReleased(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? p->m_afButtonReleased : 0;
    }
    std::uint32_t PlayerGetRandomSeed(int idx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return p != nullptr ? static_cast<std::uint32_t>(p->random_seed) : 0u;
    }
    int PlayerGetAmmo(int idx, int ammoIdx) const noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        return (p != nullptr && ammoIdx >= 0 && ammoIdx < MAX_AMMO_SLOTS) ? p->m_rgAmmo[ammoIdx] : 0;
    }
    void PlayerSetAmmo(int idx, int ammoIdx, int count) noexcept override {
        CBasePlayer* p = ResolvePlayer(idx);
        if (p != nullptr && ammoIdx >= 0 && ammoIdx < MAX_AMMO_SLOTS)
            p->m_rgAmmo[ammoIdx] = count;
    }

    void WeaponPlayEmptySound(int idx) override {
        if (auto* w = ResolveWeapon(idx))
            w->PlayEmptySound();
    }
    void WeaponResetEmptySound(int idx) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->ResetEmptySound();
    }
    int WeaponGetId(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_iId : 0;
    }
    void WeaponSetId(int idx, int v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_iId = v;
    }
    int WeaponGetPrimaryAmmoType(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_iPrimaryAmmoType : 0;
    }
    void WeaponSetPrimaryAmmoType(int idx, int v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_iPrimaryAmmoType = v;
    }
    int WeaponGetClip(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_iClip : -1;
    }
    void WeaponSetClip(int idx, int v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_iClip = v;
    }
    int WeaponGetDefaultAmmo(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_iDefaultAmmo : 0;
    }
    void WeaponSetDefaultAmmo(int idx, int v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_iDefaultAmmo = v;
    }
    bool WeaponGetFireOnEmpty(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr && w->m_fFireOnEmpty != 0;
    }
    void WeaponSetFireOnEmpty(int idx, bool v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_fFireOnEmpty = v ? TRUE : FALSE;
    }
    float WeaponGetNextPrimaryAttack(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_flNextPrimaryAttack : 0.0f;
    }
    void WeaponSetNextPrimaryAttack(int idx, float v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_flNextPrimaryAttack = v;
    }
    float WeaponGetNextSecondaryAttack(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_flNextSecondaryAttack : 0.0f;
    }
    void WeaponSetNextSecondaryAttack(int idx, float v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_flNextSecondaryAttack = v;
    }
    float WeaponGetTimeWeaponIdle(int idx) const noexcept override {
        auto* w = ResolveWeapon(idx);
        return w != nullptr ? w->m_flTimeWeaponIdle : 0.0f;
    }
    void WeaponSetTimeWeaponIdle(int idx, float v) noexcept override {
        if (auto* w = ResolveWeapon(idx))
            w->m_flTimeWeaponIdle = v;
    }

    void ItemCallBaseSpawn(int idx) override {
        if (auto* it = dynamic_cast<CItem*>(ResolveBaseEntity(idx)))
            it->CItem::Spawn();
    }
    void ItemRespawn(int idx) override {
        if (auto* it = dynamic_cast<CItem*>(ResolveBaseEntity(idx)))
            it->Respawn();
    }
    void AmmoCallBaseSpawn(int idx) override {
        if (auto* a = dynamic_cast<CBasePlayerAmmo*>(ResolveBaseEntity(idx)))
            a->CBasePlayerAmmo::Spawn();
    }
    bool AmmoCallBaseAddAmmo(int idx, int otherIdx) override {
        auto* a = dynamic_cast<CBasePlayerAmmo*>(ResolveBaseEntity(idx));
        CBaseEntity* other = ResolveBaseEntity(otherIdx);
        return a != nullptr && other != nullptr && a->CBasePlayerAmmo::AddAmmo(other) != 0;
    }

    bool m_msgOpen = false;

    const FastEntVarsOps* GetFastEntVarsOps() const noexcept override {
        static const FastEntVarsOps kOps = {
            &FastGetEntVarsFloat,
            &FastSetEntVarsFloat,
            &FastGetEntVarsInt,
            &FastSetEntVarsInt,
            &FastGetEntVarsVec,
            &FastSetEntVarsVec,
            nullptr,
        };
        return &kOps;
    }

private:
    static TraceResult ToValveTrace(const hl::scripting::TraceResultValue& trIn) noexcept {
        TraceResult tr{};
        tr.fAllSolid = trIn.fAllSolid ? 1 : 0;
        tr.fStartSolid = trIn.fStartSolid ? 1 : 0;
        tr.fInOpen = trIn.fInOpen ? 1 : 0;
        tr.fInWater = trIn.fInWater ? 1 : 0;
        tr.flFraction = trIn.flFraction;
        tr.vecEndPos = Vector(trIn.vecEndPos.x, trIn.vecEndPos.y, trIn.vecEndPos.z);
        tr.vecPlaneNormal = Vector(trIn.vecPlaneNormal.x, trIn.vecPlaneNormal.y, trIn.vecPlaneNormal.z);
        tr.pHit = ResolveLiveEdict(trIn.hitEdictIndex);
        tr.iHitgroup = trIn.iHitgroup;
        return tr;
    }
    static edict_t* ResolveLiveEdictFast(int idx, int serial) noexcept {
        if (idx < 0 || gpGlobals == nullptr || idx >= gpGlobals->maxEntities ||
            g_engfuncs.pfnPEntityOfEntIndex == nullptr) {
            return nullptr;
        }
        edict_t* e = g_engfuncs.pfnPEntityOfEntIndex(idx);
        return (e != nullptr && !e->free && e->serialnumber == serial) ? e : nullptr;
    }
    static float FastGetEntVarsFloat(void*, int idx, int serial, hl::scripting::EntVarsFieldId field) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return 0.0f;
        const entvars_t& v = e->v;
        switch (field) {
        case F::Health:
            return v.health;
        case F::MaxHealth:
            return v.max_health;
        case F::ArmorValue:
            return v.armorvalue;
        case F::ArmorType:
            return v.armortype;
        case F::TakeDamage:
            return v.takedamage;
        case F::Frags:
            return v.frags;
        case F::Dmg:
            return v.dmg;
        case F::DmgTake:
            return v.dmg_take;
        case F::DmgSave:
            return v.dmg_save;
        case F::DmgTime:
            return v.dmgtime;
        case F::Speed:
            return v.speed;
        case F::MaxSpeed:
            return v.maxspeed;
        case F::YawSpeed:
            return v.yaw_speed;
        case F::Gravity:
            return v.gravity;
        case F::Friction:
            return v.friction;
        case F::NextThink:
            return v.nextthink;
        case F::LTime:
            return v.ltime;
        case F::Frame:
            return v.frame;
        case F::FrameRate:
            return v.framerate;
        case F::AnimTime:
            return v.animtime;
        case F::Scale:
            return v.scale;
        case F::RenderAmt:
            return v.renderamt;
        case F::AirFinished:
            return v.air_finished;
        case F::PainFinished:
            return v.pain_finished;
        case F::RadsuitFinished:
            return v.radsuit_finished;
        case F::Fov:
            return v.fov;
        case F::FallVelocity:
            return v.flFallVelocity;
        case F::FUser1:
            return v.fuser1;
        case F::FUser2:
            return v.fuser2;
        case F::FUser3:
            return v.fuser3;
        case F::FUser4:
            return v.fuser4;
        default:
            return 0.0f;
        }
    }
    static void FastSetEntVarsFloat(void*, int idx, int serial, hl::scripting::EntVarsFieldId field,
                                    float value) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return;
        entvars_t& v = e->v;
        switch (field) {
        case F::Health:
            v.health = value;
            break;
        case F::MaxHealth:
            v.max_health = value;
            break;
        case F::ArmorValue:
            v.armorvalue = value;
            break;
        case F::ArmorType:
            v.armortype = value;
            break;
        case F::TakeDamage:
            v.takedamage = value;
            break;
        case F::Frags:
            v.frags = value;
            break;
        case F::Dmg:
            v.dmg = value;
            break;
        case F::DmgTake:
            v.dmg_take = value;
            break;
        case F::DmgSave:
            v.dmg_save = value;
            break;
        case F::DmgTime:
            v.dmgtime = value;
            break;
        case F::Speed:
            v.speed = value;
            break;
        case F::MaxSpeed:
            v.maxspeed = value;
            break;
        case F::YawSpeed:
            v.yaw_speed = value;
            break;
        case F::Gravity:
            v.gravity = value;
            break;
        case F::Friction:
            v.friction = value;
            break;
        case F::NextThink:
            v.nextthink = value;
            break;
        case F::LTime:
            v.ltime = value;
            break;
        case F::Frame:
            v.frame = value;
            break;
        case F::FrameRate:
            v.framerate = value;
            break;
        case F::AnimTime:
            v.animtime = value;
            break;
        case F::Scale:
            v.scale = value;
            break;
        case F::RenderAmt:
            v.renderamt = value;
            break;
        case F::AirFinished:
            v.air_finished = value;
            break;
        case F::PainFinished:
            v.pain_finished = value;
            break;
        case F::RadsuitFinished:
            v.radsuit_finished = value;
            break;
        case F::Fov:
            v.fov = value;
            break;
        case F::FallVelocity:
            v.flFallVelocity = value;
            break;
        case F::FUser1:
            v.fuser1 = value;
            break;
        case F::FUser2:
            v.fuser2 = value;
            break;
        case F::FUser3:
            v.fuser3 = value;
            break;
        case F::FUser4:
            v.fuser4 = value;
            break;
        default:
            break;
        }
    }
    static int FastGetEntVarsInt(void*, int idx, int serial, hl::scripting::EntVarsFieldId field) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return 0;
        const entvars_t& v = e->v;
        switch (field) {
        case F::DeadFlag:
            return v.deadflag;
        case F::Effects:
            return v.effects;
        case F::Skin:
            return v.skin;
        case F::Body:
            return v.body;
        case F::Sequence:
            return v.sequence;
        case F::GaitSequence:
            return v.gaitsequence;
        case F::Solid:
            return v.solid;
        case F::MoveType:
            return v.movetype;
        case F::Flags:
            return v.flags;
        case F::SpawnFlags:
            return v.spawnflags;
        case F::WaterLevel:
            return v.waterlevel;
        case F::WaterType:
            return v.watertype;
        case F::RenderMode:
            return v.rendermode;
        case F::RenderFx:
            return v.renderfx;
        case F::ModelIndex:
            return v.modelindex;
        case F::ViewModel:
            return v.viewmodel;
        case F::WeaponModel:
            return v.weaponmodel;
        case F::Weapons:
            return v.weapons;
        case F::Button:
            return v.button;
        case F::OldButtons:
            return v.oldbuttons;
        case F::Impulse:
            return v.impulse;
        case F::ColorMap:
            return v.colormap;
        case F::Team:
            return v.team;
        case F::LightLevel:
            return v.light_level;
        case F::FixAngle:
            return v.fixangle;
        case F::PlayerClass:
            return v.playerclass;
        case F::WeaponAnim:
            return v.weaponanim;
        case F::PushMsec:
            return v.pushmsec;
        case F::BInDuck:
            return v.bInDuck;
        case F::GroupInfo:
            return v.groupinfo;
        case F::IUser1:
            return v.iuser1;
        case F::IUser2:
            return v.iuser2;
        case F::IUser3:
            return v.iuser3;
        case F::IUser4:
            return v.iuser4;
        default:
            return 0;
        }
    }
    static void FastSetEntVarsInt(void*, int idx, int serial, hl::scripting::EntVarsFieldId field, int value) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return;
        entvars_t& v = e->v;
        switch (field) {
        case F::DeadFlag:
            v.deadflag = value;
            break;
        case F::Effects:
            v.effects = value;
            break;
        case F::Skin:
            v.skin = value;
            break;
        case F::Body:
            v.body = value;
            break;
        case F::Sequence:
            v.sequence = value;
            break;
        case F::GaitSequence:
            v.gaitsequence = value;
            break;
        case F::Solid:
            v.solid = value;
            break;
        case F::MoveType:
            v.movetype = value;
            break;
        case F::Flags:
            v.flags = value;
            break;
        case F::SpawnFlags:
            v.spawnflags = value;
            break;
        case F::WaterLevel:
            v.waterlevel = value;
            break;
        case F::WaterType:
            v.watertype = value;
            break;
        case F::RenderMode:
            v.rendermode = value;
            break;
        case F::RenderFx:
            v.renderfx = value;
            break;
        case F::ModelIndex:
            v.modelindex = value;
            break;
        case F::ViewModel:
            v.viewmodel = value;
            break;
        case F::WeaponModel:
            v.weaponmodel = value;
            break;
        case F::Weapons:
            v.weapons = value;
            break;
        case F::Button:
            v.button = value;
            break;
        case F::OldButtons:
            v.oldbuttons = value;
            break;
        case F::Impulse:
            v.impulse = value;
            break;
        case F::ColorMap:
            v.colormap = value;
            break;
        case F::Team:
            v.team = value;
            break;
        case F::LightLevel:
            v.light_level = value;
            break;
        case F::FixAngle:
            v.fixangle = value;
            break;
        case F::PlayerClass:
            v.playerclass = value;
            break;
        case F::WeaponAnim:
            v.weaponanim = value;
            break;
        case F::PushMsec:
            v.pushmsec = value;
            break;
        case F::BInDuck:
            v.bInDuck = value;
            break;
        case F::GroupInfo:
            v.groupinfo = value;
            break;
        case F::IUser1:
            v.iuser1 = value;
            break;
        case F::IUser2:
            v.iuser2 = value;
            break;
        case F::IUser3:
            v.iuser3 = value;
            break;
        case F::IUser4:
            v.iuser4 = value;
            break;
        default:
            break;
        }
    }
    static hl::scripting::Vec3Value FastGetEntVarsVec(void*, int idx, int serial,
                                                      hl::scripting::EntVarsFieldId field) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        hl::scripting::Vec3Value out{};
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return out;
        const entvars_t& v = e->v;
        const vec3_t* src = nullptr;
        switch (field) {
        case F::Origin:
            src = &v.origin;
            break;
        case F::OldOrigin:
            src = &v.oldorigin;
            break;
        case F::Velocity:
            src = &v.velocity;
            break;
        case F::BaseVelocity:
            src = &v.basevelocity;
            break;
        case F::MoveDir:
            src = &v.movedir;
            break;
        case F::Angles:
            src = &v.angles;
            break;
        case F::AVelocity:
            src = &v.avelocity;
            break;
        case F::PunchAngle:
            src = &v.punchangle;
            break;
        case F::VAngle:
            src = &v.v_angle;
            break;
        case F::AbsMin:
            src = &v.absmin;
            break;
        case F::AbsMax:
            src = &v.absmax;
            break;
        case F::Mins:
            src = &v.mins;
            break;
        case F::Maxs:
            src = &v.maxs;
            break;
        case F::Size:
            src = &v.size;
            break;
        case F::ViewOfs:
            src = &v.view_ofs;
            break;
        case F::RenderColor:
            src = &v.rendercolor;
            break;
        case F::VUser1:
            src = &v.vuser1;
            break;
        case F::VUser2:
            src = &v.vuser2;
            break;
        case F::VUser3:
            src = &v.vuser3;
            break;
        case F::VUser4:
            src = &v.vuser4;
            break;
        default:
            return out;
        }
        return {src->x, src->y, src->z};
    }
    static void FastSetEntVarsVec(void*, int idx, int serial, hl::scripting::EntVarsFieldId field,
                                  const hl::scripting::Vec3Value& value) noexcept {
        using F = hl::scripting::EntVarsFieldId;
        edict_t* e = ResolveLiveEdictFast(idx, serial);
        if (e == nullptr)
            return;
        entvars_t& v = e->v;
        vec3_t* dst = nullptr;
        switch (field) {
        case F::Origin:
            dst = &v.origin;
            break;
        case F::OldOrigin:
            dst = &v.oldorigin;
            break;
        case F::Velocity:
            dst = &v.velocity;
            break;
        case F::BaseVelocity:
            dst = &v.basevelocity;
            break;
        case F::MoveDir:
            dst = &v.movedir;
            break;
        case F::Angles:
            dst = &v.angles;
            break;
        case F::AVelocity:
            dst = &v.avelocity;
            break;
        case F::PunchAngle:
            dst = &v.punchangle;
            break;
        case F::VAngle:
            dst = &v.v_angle;
            break;
        case F::AbsMin:
            dst = &v.absmin;
            break;
        case F::AbsMax:
            dst = &v.absmax;
            break;
        case F::Mins:
            dst = &v.mins;
            break;
        case F::Maxs:
            dst = &v.maxs;
            break;
        case F::Size:
            dst = &v.size;
            break;
        case F::ViewOfs:
            dst = &v.view_ofs;
            break;
        case F::RenderColor:
            dst = &v.rendercolor;
            break;
        case F::VUser1:
            dst = &v.vuser1;
            break;
        case F::VUser2:
            dst = &v.vuser2;
            break;
        case F::VUser3:
            dst = &v.vuser3;
            break;
        case F::VUser4:
            dst = &v.vuser4;
            break;
        default:
            return;
        }
        dst->x = value.x;
        dst->y = value.y;
        dst->z = value.z;
    }

    static edict_t* ResolveLiveEdict(int idx) noexcept {
        if (idx < 0 || gpGlobals == nullptr || idx >= gpGlobals->maxEntities ||
            g_engfuncs.pfnPEntityOfEntIndex == nullptr) {
            return nullptr;
        }
        edict_t* e = g_engfuncs.pfnPEntityOfEntIndex(idx);
        return (e != nullptr && !e->free) ? e : nullptr;
    }
    static CBaseEntity* ResolveBaseEntity(int idx) noexcept {
        edict_t* e = ResolveLiveEdict(idx);
        return e != nullptr ? static_cast<CBaseEntity*>(GET_PRIVATE(e)) : nullptr;
    }
    static CBaseAnimating* ResolveAnimating(int idx) noexcept {
        return dynamic_cast<CBaseAnimating*>(ResolveBaseEntity(idx));
    }
    static CBaseMonster* ResolveMonster(int idx) noexcept {
        return dynamic_cast<CBaseMonster*>(ResolveBaseEntity(idx));
    }
    static CSquadMonster* ResolveSquad(int idx) noexcept {
        return dynamic_cast<CSquadMonster*>(ResolveBaseEntity(idx));
    }
    static CBasePlayerItem* ResolveWeaponItem(int idx) noexcept {
        return dynamic_cast<CBasePlayerItem*>(ResolveBaseEntity(idx));
    }
    static CBasePlayerWeapon* ResolveWeapon(int idx) noexcept {
        return dynamic_cast<CBasePlayerWeapon*>(ResolveBaseEntity(idx));
    }
    static CBasePlayer* ResolvePlayer(int idx) noexcept {
        return dynamic_cast<CBasePlayer*>(ResolveBaseEntity(idx));
    }
#endif
};

using TypedZombieTakeDamageOrigFn = int (*)(void*, entvars_s*, entvars_s*, float, int);
thread_local TypedZombieTakeDamageOrigFn g_tlsZombieOrigFn = nullptr;

int CallTypedZombieOrig(void* self, void* inflictor, void* attacker, float damage, int bitsDamageType) {
    return g_tlsZombieOrigFn != nullptr ? g_tlsZombieOrigFn(self, static_cast<entvars_s*>(inflictor),
                                                            static_cast<entvars_s*>(attacker), damage, bitsDamageType)
                                        : 0;
}

GoldSrcHost g_host;
hl::scripting::ScriptRuntime g_runtime;

void EnsureRuntimeInitFromCommand() {
    std::string err;
    if (!g_runtime.EnsureInitialized(err) && !err.empty()) {
        ServerPrintLine("[hl_as] init error: " + err);
    }
}

void Cmd_AsStatus() {
    ServerPrintLine(g_runtime.FormatStatus());
}

void Cmd_AsCmd() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr) {
        return;
    }
    const int argc = g_engfuncs.pfnCmd_Argc();
    if (argc < 2) {
        ServerPrintLine("[hl_as] usage: as_cmd <command> [clientIndex]");
        return;
    }
    const char* name = g_engfuncs.pfnCmd_Argv(1);
    const int clientIndex = argc >= 3 ? std::atoi(g_engfuncs.pfnCmd_Argv(2)) : 0;
    EnsureRuntimeInitFromCommand();
    std::string err;
    if (!g_runtime.ExecuteCommand(name != nullptr ? name : "", hl::scripting::CommandScope::ServerOnly, clientIndex,
                                  err)) {
        ServerPrintLine("[hl_as] as_cmd failed: " + err);
    }
}

void Cmd_AsPluginLoad() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_load <relativePath>");
        return;
    }
    const char* path = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.LoadPlugin(path != nullptr ? path : "", err)) {
        ServerPrintLine(std::string("[hl_as] loaded plugin: ") + (path != nullptr ? path : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_load failed: " + err);
    }
}

void Cmd_AsPluginUnload() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_unload <nameOrPath>");
        return;
    }
    const char* key = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.UnloadPlugin(key != nullptr ? key : "", err)) {
        ServerPrintLine(std::string("[hl_as] unloaded plugin: ") + (key != nullptr ? key : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_unload failed: " + err);
    }
}

void Cmd_AsPluginReload() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_reload <nameOrPath>");
        return;
    }
    const char* key = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.ReloadPlugin(key != nullptr ? key : "", err)) {
        ServerPrintLine(std::string("[hl_as] reloaded plugin: ") + (key != nullptr ? key : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_reload failed: " + err);
    }
}

void Cmd_AsMapReload() {
    std::string err;
    if (g_runtime.ReloadMapModule(err)) {
        ServerPrintLine("[hl_as] reloaded map module");
    } else {
        ServerPrintLine("[hl_as] as_map_reload failed: " + err);
    }
}

void Cmd_AsMapUnload() {
    if (g_runtime.UnloadMapModule()) {
        ServerPrintLine("[hl_as] unloaded map module");
    } else {
        ServerPrintLine("[hl_as] no active map module to unload");
    }
}

void Cmd_AsGc() {
    std::uint32_t passes = 4;
    if (g_engfuncs.pfnCmd_Argc != nullptr && g_engfuncs.pfnCmd_Argv != nullptr && g_engfuncs.pfnCmd_Argc() >= 2) {
        const int parsed = std::atoi(g_engfuncs.pfnCmd_Argv(1));
        if (parsed >= 1) {
            passes = static_cast<std::uint32_t>(parsed);
        }
    }
    const std::uint32_t remaining = g_runtime.RunGC(passes);
    TraceLog("[hl_as] gc passes=%u remaining=%u\n", passes, remaining);
}

void Cmd_AsDispatchStatus() {
    ServerPrintLine(g_runtime.FormatDispatchStatus());
}

void Cmd_AsJitStatus() {
    ServerPrintLine(g_runtime.FormatJitStatus());
}

void Cmd_AsProfile() {
    if (g_engfuncs.pfnCmd_Argc != nullptr && g_engfuncs.pfnCmd_Argv != nullptr && g_engfuncs.pfnCmd_Argc() >= 2) {
        const char* sub = g_engfuncs.pfnCmd_Argv(1);
        if (sub != nullptr && std::strcmp(sub, "reset") == 0) {
            g_runtime.ResetProfileSamples();
            ServerPrintLine("[hl_as] profile reset");
            return;
        }
        if (sub != nullptr && std::strcmp(sub, "entities") == 0) {
            const std::size_t n = g_runtime.GetEntityRegistry().GetInstanceCount();
            const std::size_t r = g_runtime.GetEntityReplacements().GetCount();
            std::ostringstream oss;
            oss << "[hl_as] profile entities active_instances=" << n << " replaced_classes=" << r
                << " aot_mods=" << g_runtime.GetJitManager().GetStats().aotModulesLoaded
                << " aot_funcs=" << g_runtime.GetJitManager().GetStats().aotFunctionsLoaded
                << " aot_fallbacks=" << g_runtime.GetJitManager().GetStats().aotFallbacks;
            ServerPrintLine(oss.str());
            return;
        }
    }
    ServerPrintLine(g_runtime.FormatProfileReport());
}

#ifdef HL_ENABLE_STAGE3_TEST_COMMANDS
CBaseEntity* FindOrCreateTestZombie(const char* targetname) {
    edict_t* found = nullptr;
    if (targetname != nullptr && targetname[0] != '\0') {
        found = g_engfuncs.pfnFindEntityByString(nullptr, "targetname", targetname);
    }
    if (FNullEnt(found) || found->free) {
        found = g_engfuncs.pfnFindEntityByString(nullptr, "classname", "monster_zombie");
    }
    if (FNullEnt(found) || found->free) {
        if (g_runtime.IsMapActivated()) {
            const std::string mapName = g_host.GetMapName();
            ServerPrintLine("[hl_as][stage3] No monster_zombie present on map '" + mapName +
                            "'; load a map with precached monster_zombie (e.g., c1a1b)");
            return nullptr;
        }
        found = g_engfuncs.pfnCreateNamedEntity(g_engfuncs.pfnAllocString("monster_zombie"));
        if (FNullEnt(found)) {
            return nullptr;
        }
        Vector spawnPos(0.0f, 0.0f, 64.0f);
        edict_t* sp = g_engfuncs.pfnFindEntityByString(nullptr, "classname", "info_player_deathmatch");
        if (FNullEnt(sp) || sp->free) {
            sp = g_engfuncs.pfnFindEntityByString(nullptr, "classname", "info_player_start");
        }
        if (!FNullEnt(sp) && !sp->free) {
            spawnPos = sp->v.origin;
        }
        found->v.origin = spawnPos;
        if (targetname != nullptr && targetname[0] != '\0') {
            found->v.targetname = g_engfuncs.pfnAllocString(targetname);
        }
        DispatchSpawn(found);
    }
    if (found->v.health <= 0.0f) {
        found->v.health = 100.0f;
    }
    found->v.takedamage = DAMAGE_YES;
    return static_cast<CBaseEntity*>(GET_PRIVATE(found));
}

void Cmd_AsStage3TestZombie() {
    float dmg = 10.0f;
    int bits = DMG_GENERIC;
    const char* tname = "stage3_test_zombie";
    if (g_engfuncs.pfnCmd_Argc != nullptr && g_engfuncs.pfnCmd_Argv != nullptr) {
        const int argc = g_engfuncs.pfnCmd_Argc();
        if (argc >= 2) {
            dmg = static_cast<float>(std::atof(g_engfuncs.pfnCmd_Argv(1)));
        }
        if (argc >= 3) {
            bits = std::atoi(g_engfuncs.pfnCmd_Argv(2));
        }
        if (argc >= 4) {
            tname = g_engfuncs.pfnCmd_Argv(3);
        }
    }
    EnsureRuntimeInitFromCommand();
    CBaseEntity* z = FindOrCreateTestZombie(tname);
    if (z == nullptr || z->pev == nullptr) {
        ServerPrintLine("[hl_as][stage3_test_zombie] failed to find or create monster_zombie");
        return;
    }
    const int idx = g_engfuncs.pfnIndexOfEdict(ENT(z->pev));
    const float hpBefore = z->pev->health;
    edict_t* world = g_engfuncs.pfnPEntityOfEntIndex(0);
    entvars_t* src = world != nullptr ? &world->v : z->pev;
    const int rc = z->TakeDamage(src, src, dmg, bits);
    const float hpAfter = z->pev->health;
    const auto& st = g_runtime.GetDispatchRegistry().GetStats();
    TraceLog("[hl_as][stage3_test_zombie] edict=%d rc=%d hp_before=%.2f hp_after=%.2f delta=%.2f events=%llu "
             "override_calls=%llu original_calls=%llu fallback_calls=%llu dup_blocked=%llu reentry_blocked=%llu\n",
             idx, rc, hpBefore, hpAfter, hpBefore - hpAfter, static_cast<unsigned long long>(st.events),
             static_cast<unsigned long long>(st.overrideCalls), static_cast<unsigned long long>(st.originalCalls),
             static_cast<unsigned long long>(st.fallbackCalls),
             static_cast<unsigned long long>(st.duplicateOrigBlocked),
             static_cast<unsigned long long>(st.reentryBlocked));
}

void Cmd_AsStage3GameplayDamage() {
    float magnitude = 50.0f;
    const char* tname = "stage3_gameplay_zombie";
    if (g_engfuncs.pfnCmd_Argc != nullptr && g_engfuncs.pfnCmd_Argv != nullptr) {
        const int argc = g_engfuncs.pfnCmd_Argc();
        if (argc >= 2) {
            magnitude = static_cast<float>(std::atof(g_engfuncs.pfnCmd_Argv(1)));
        }
        if (argc >= 3) {
            tname = g_engfuncs.pfnCmd_Argv(2);
        }
    }
    EnsureRuntimeInitFromCommand();
    CBaseEntity* z = FindOrCreateTestZombie(tname);
    if (z == nullptr || z->pev == nullptr) {
        ServerPrintLine("[hl_as][stage3_gameplay] failed to find or create monster_zombie");
        return;
    }
    z->pev->health = 100.0f;
    z->pev->takedamage = DAMAGE_YES;
    const int idx = g_engfuncs.pfnIndexOfEdict(ENT(z->pev));
    const float hpBefore = z->pev->health;
    const auto beforeSt = g_runtime.GetDispatchRegistry().GetStats();

    edict_t* expEnt = g_engfuncs.pfnCreateNamedEntity(g_engfuncs.pfnAllocString("env_explosion"));
    if (FNullEnt(expEnt)) {
        ServerPrintLine("[hl_as][stage3_gameplay] failed to create env_explosion");
        return;
    }
    expEnt->v.origin = z->pev->origin + Vector(0.0f, 0.0f, 16.0f);
    expEnt->v.spawnflags = (2 | 4 | 8 | 16);
    KeyValueData kvd{};
    kvd.szClassName = const_cast<char*>("env_explosion");
    kvd.szKeyName = const_cast<char*>("iMagnitude");
    char magBuf[32];
    std::snprintf(magBuf, sizeof(magBuf), "%.0f", magnitude);
    kvd.szValue = magBuf;
    DispatchKeyValue(expEnt, &kvd);
    DispatchSpawn(expEnt);
    DispatchUse(expEnt, ENT(z->pev));

    const float hpAfter = z->pev->health;
    const auto afterSt = g_runtime.GetDispatchRegistry().GetStats();
    TraceLog("[hl_as][stage3_gameplay] edict=%d mag=%.0f hp_before=%.2f hp_after=%.2f delta=%.2f events_delta=%llu "
             "override_delta=%llu original_delta=%llu\n",
             idx, magnitude, hpBefore, hpAfter, hpBefore - hpAfter,
             static_cast<unsigned long long>(afterSt.events - beforeSt.events),
             static_cast<unsigned long long>(afterSt.overrideCalls - beforeSt.overrideCalls),
             static_cast<unsigned long long>(afterSt.originalCalls - beforeSt.originalCalls));
}
#endif

} // namespace

void HL_Script_GiveFnptrsToDll() {
    g_runtime.AttachHost(g_host);
}

void HL_Script_GetEntityAPI2() {}

void HL_Script_GetNewDLLFunctions() {}

#ifdef HL_ENABLE_STAGE3_CODEGEN
static Schedule_t* ResolveScriptOrStockSchedule(CBaseMonster* m, int schedId) {
    if (m == nullptr) {
        return nullptr;
    }
    if (schedId >= hl::scripting::ScriptScheduleRegistry::kFirstScriptScheduleId) {
        const hl::scripting::ScriptSchedule* s = g_runtime.GetScheduleRegistry().ResolveSchedule(schedId);
        if (s != nullptr) {
            return const_cast<Schedule_t*>(reinterpret_cast<const Schedule_t*>(s));
        }
        return m->GetScheduleOfType(SCHED_FAIL);
    }
    if (schedId < 0) {
        return nullptr;
    }
    return m->GetScheduleOfType(schedId);
}

void GoldSrcHost::MonsterChangeSchedule(int idx, int schedId) {
    CBaseMonster* m = ResolveMonster(idx);
    if (m == nullptr) {
        return;
    }
    if (Schedule_t* target = ResolveScriptOrStockSchedule(m, schedId)) {
        m->ChangeSchedule(target);
    }
}

static void ResetSchedulesForUnloadingModule(std::uint64_t moduleId) {
    if (gpGlobals == nullptr || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {
        return;
    }
    auto& scheds = g_runtime.GetScheduleRegistry();
    for (int i = 1; i < gpGlobals->maxEntities; ++i) {
        edict_t* e = g_engfuncs.pfnPEntityOfEntIndex(i);
        if (e == nullptr || e->free) {
            continue;
        }
        auto* m = dynamic_cast<CBaseMonster*>(static_cast<CBaseEntity*>(GET_PRIVATE(e)));
        if (m == nullptr || m->m_pSchedule == nullptr) {
            continue;
        }
        const bool match = (moduleId == 0) ? scheds.OwnsAnySchedulePointer(m->m_pSchedule)
                                           : scheds.OwnsSchedulePointer(m->m_pSchedule, moduleId);
        if (match) {
            m->m_pSchedule = nullptr;
            m->m_iScheduleIndex = 0;
        }
    }
}

struct ScriptedEntityCache {
    std::uint64_t epoch = 0;
    std::uint64_t gen = 0;
    const hl::scripting::EntityReplacementEntry* entry = nullptr;
    asIScriptObject* obj = nullptr;

    void Reset() noexcept {
        epoch = 0;
        gen = 0;
        entry = nullptr;
        obj = nullptr;
    }

    const hl::scripting::EntityReplacementEntry* ResolveCallable(const char* mapClassname,
                                                                 hl::scripting::EntityVirtualSlot slot,
                                                                 std::uint64_t activeMask,
                                                                 asIScriptFunction*& outFn) noexcept {
        outFn = nullptr;
        const std::uint64_t bit = 1ULL << static_cast<std::uint64_t>(slot);
        if ((activeMask & bit) != 0u || mapClassname[0] == '\0' || !g_runtime.IsInitialized()) {
            return nullptr;
        }
        const std::uint64_t curEpoch = g_runtime.GetMapEpoch();
        const std::uint64_t curGen = g_runtime.GetEntityReplacements().GetGeneration();
        if (entry == nullptr || epoch != curEpoch || gen != curGen) {
            entry = g_runtime.GetEntityReplacements().Find(mapClassname);
            epoch = curEpoch;
            gen = curGen;
            obj = nullptr;
        }
        if (entry == nullptr || !g_runtime.GetModuleManager().IsModuleCallable(entry->moduleId)) {
            return nullptr;
        }
        asIScriptFunction* fn = entry->vtable.Get(slot);
        if (fn == nullptr) {
            return nullptr;
        }
        outFn = fn;
        return entry;
    }

    asIScriptObject* AcquireInstance(const char* mapClassname, const hl::scripting::EntityHandle& handle) {
        const std::uint64_t curEpoch = g_runtime.GetMapEpoch();
        const std::uint64_t curGen = g_runtime.GetEntityReplacements().GetGeneration();
        if (obj != nullptr && epoch == curEpoch && gen == curGen) {
            if (g_runtime.GetEntityRegistry().GetAttachedInstanceByEdict(handle) == obj) {
                obj->AddRef();
                return obj;
            }
            obj = nullptr;
        }
        asIScriptObject* created = g_runtime.CreateReplacedEntityInstance(mapClassname, handle);
        if (created != nullptr) {
            epoch = curEpoch;
            gen = curGen;
            obj = created;
        }
        return created;
    }
};

class CScriptedMonster : public CSquadMonster {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            edict_t* entEdict = ENT(pev);
            if (entEdict != nullptr) {
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));
            }
        }
    }

    const hl::scripting::EntityReplacementEntry* ResolveCallable(hl::scripting::EntityVirtualSlot slot,
                                                                 asIScriptFunction*& outFn) noexcept {
        return m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, outFn);
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = ResolveCallable(slot, fn);
        if (entry == nullptr || fn == nullptr) {
            return false;
        }
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            return false;
        }
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    bool InvokeVoidFast(hl::scripting::EntityVirtualSlot slot) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = ResolveCallable(slot, fn);
        if (entry == nullptr || fn == nullptr) {
            return false;
        }
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            return false;
        }
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionStatus status;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            status = g_runtime.GetContextPool().ExecuteVoidNoArgFast(*fn, obj, modId);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return status == hl::scripting::ExecutionStatus::Ok;
    }

    void InvokeVoid(hl::scripting::EntityVirtualSlot slot) {
        if (!InvokeVoidFast(slot)) {
            switch (slot) {
            case hl::scripting::EntityVirtualSlot::Spawn:
                CSquadMonster::Spawn();
                break;
            case hl::scripting::EntityVirtualSlot::Precache:
                CSquadMonster::Precache();
                break;
            case hl::scripting::EntityVirtualSlot::SetYawSpeed:
                CSquadMonster::SetYawSpeed();
                break;
            case hl::scripting::EntityVirtualSlot::CheckAmmo:
                CSquadMonster::CheckAmmo();
                break;
            case hl::scripting::EntityVirtualSlot::DeathSound:
                CSquadMonster::DeathSound();
                break;
            case hl::scripting::EntityVirtualSlot::PainSound:
                CSquadMonster::PainSound();
                break;
            case hl::scripting::EntityVirtualSlot::IdleSound:
                CSquadMonster::IdleSound();
                break;
            case hl::scripting::EntityVirtualSlot::PrescheduleThink:
                CSquadMonster::PrescheduleThink();
                break;
            case hl::scripting::EntityVirtualSlot::GibMonster:
                CSquadMonster::GibMonster();
                break;
            default:
                break;
            }
        }
    }

    int InvokeInt(hl::scripting::EntityVirtualSlot slot, int fallback) {
        int out = fallback;
        if (InvokeSlot(
                slot, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {
            return out;
        }
        return fallback;
    }

    bool InvokeBool(hl::scripting::EntityVirtualSlot slot, bool fallback) {
        bool out = fallback;
        if (InvokeSlot(
                slot, [](asIScriptContext&) {}, [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {
            return out;
        }
        return fallback;
    }

    hl::scripting::ScriptEntVars* AcquireEdictEntVars(entvars_t* raw) {
        edict_t* e = raw != nullptr ? ENT(raw) : nullptr;
        const int idx = (e != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
        return g_runtime.GetDispatchRegistry().AcquireEntVars(
            &g_runtime, idx >= 0 ? g_runtime.MakeEntityHandle(idx) : hl::scripting::EntityHandle::Invalid());
    }

    void Spawn() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::Spawn);
    }
    void Precache() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::Precache);
    }
    void KeyValue(KeyValueData* pkvd) override {
        if (pkvd == nullptr) {
            return;
        }
        std::string k = pkvd->szKeyName != nullptr ? pkvd->szKeyName : "";
        std::string v = pkvd->szValue != nullptr ? pkvd->szValue : "";
        bool handled = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::KeyValue,
            [&k, &v](asIScriptContext& ctx) {
                ctx.SetArgObject(0, &k);
                ctx.SetArgObject(1, &v);
            },
            [&handled](asIScriptContext& ctx) { handled = ctx.GetReturnByte() != 0; });
        if (ok && handled) {
            pkvd->fHandled = TRUE;
        } else {
            CSquadMonster::KeyValue(pkvd);
        }
    }
    void SetYawSpeed() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::SetYawSpeed);
    }
    int Classify() override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::Classify, fn) == nullptr) {
            return CSquadMonster::Classify();
        }
        return InvokeInt(hl::scripting::EntityVirtualSlot::Classify, CSquadMonster::Classify());
    }
    int ISoundMask() override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::ISoundMask, fn) == nullptr) {
            return CSquadMonster::ISoundMask();
        }
        return InvokeInt(hl::scripting::EntityVirtualSlot::ISoundMask, CSquadMonster::ISoundMask());
    }
    int IRelationship(CBaseEntity* pTarget) override {
        asIScriptFunction* fn = nullptr;
        if (pTarget == nullptr || pTarget->pev == nullptr ||
            ResolveCallable(hl::scripting::EntityVirtualSlot::IRelationship, fn) == nullptr) {
            return CSquadMonster::IRelationship(pTarget);
        }
        edict_t* te = ENT(pTarget->pev);
        hl::scripting::EntityHandle th = (te != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
                                             ? g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(te))
                                             : hl::scripting::EntityHandle::Invalid();
        int out = 0;
        if (InvokeSlot(
                hl::scripting::EntityVirtualSlot::IRelationship,
                [&th](asIScriptContext& ctx) { ctx.SetArgObject(0, &th); },
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {
            return out;
        }
        return CSquadMonster::IRelationship(pTarget);
    }
    Vector GetGunPosition() override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::GetGunPosition, fn) == nullptr) {
            return CSquadMonster::GetGunPosition();
        }
        hl::scripting::Vec3Value out{};
        if (InvokeSlot(
                hl::scripting::EntityVirtualSlot::GetGunPosition, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) {
                    if (auto* p = static_cast<hl::scripting::Vec3Value*>(ctx.GetReturnObject())) {
                        out = *p;
                    }
                })) {
            return Vector(out.x, out.y, out.z);
        }
        return CSquadMonster::GetGunPosition();
    }
    void HandleAnimEvent(MonsterEvent_t* pEvent) override {
        asIScriptFunction* fn = nullptr;
        if (pEvent == nullptr || ResolveCallable(hl::scripting::EntityVirtualSlot::HandleAnimEvent, fn) == nullptr) {
            CSquadMonster::HandleAnimEvent(pEvent);
            return;
        }
        hl::scripting::ScriptMonsterEvent ev{pEvent->event, pEvent->options != nullptr ? pEvent->options : ""};
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::HandleAnimEvent,
                [&ev](asIScriptContext& ctx) { ctx.SetArgObject(0, &ev); }, [](asIScriptContext&) {})) {
            CSquadMonster::HandleAnimEvent(pEvent);
        }
    }
    BOOL FCanCheckAttacks() override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::FCanCheckAttacks, fn) == nullptr) {
            return CSquadMonster::FCanCheckAttacks();
        }
        return InvokeBool(hl::scripting::EntityVirtualSlot::FCanCheckAttacks, CSquadMonster::FCanCheckAttacks() != 0)
                   ? TRUE
                   : FALSE;
    }
    BOOL CheckMeleeAttack1(float flDot, float flDist) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::CheckMeleeAttack1, fn) == nullptr) {
            return CSquadMonster::CheckMeleeAttack1(flDot, flDist);
        }
        bool out = false;
        if (InvokeSlot(
                hl::scripting::EntityVirtualSlot::CheckMeleeAttack1,
                [flDot, flDist](asIScriptContext& ctx) {
                    ctx.SetArgFloat(0, flDot);
                    ctx.SetArgFloat(1, flDist);
                },
                [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {
            return out ? TRUE : FALSE;
        }
        return CSquadMonster::CheckMeleeAttack1(flDot, flDist);
    }
    BOOL CheckRangeAttack1(float flDot, float flDist) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::CheckRangeAttack1, fn) == nullptr) {
            return CSquadMonster::CheckRangeAttack1(flDot, flDist);
        }
        bool out = false;
        if (InvokeSlot(
                hl::scripting::EntityVirtualSlot::CheckRangeAttack1,
                [flDot, flDist](asIScriptContext& ctx) {
                    ctx.SetArgFloat(0, flDot);
                    ctx.SetArgFloat(1, flDist);
                },
                [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {
            return out ? TRUE : FALSE;
        }
        return CSquadMonster::CheckRangeAttack1(flDot, flDist);
    }
    BOOL CheckRangeAttack2(float flDot, float flDist) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::CheckRangeAttack2, fn) == nullptr) {
            return CSquadMonster::CheckRangeAttack2(flDot, flDist);
        }
        bool out = false;
        if (InvokeSlot(
                hl::scripting::EntityVirtualSlot::CheckRangeAttack2,
                [flDot, flDist](asIScriptContext& ctx) {
                    ctx.SetArgFloat(0, flDot);
                    ctx.SetArgFloat(1, flDist);
                },
                [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {
            return out ? TRUE : FALSE;
        }
        return CSquadMonster::CheckRangeAttack2(flDot, flDist);
    }
    void CheckAmmo() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::CheckAmmo);
    }
    void SetActivity(Activity NewActivity) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::SetActivity, fn) == nullptr) {
            CSquadMonster::SetActivity(NewActivity);
            return;
        }
        const int act = static_cast<int>(NewActivity);
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::SetActivity,
                [act](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(act)); },
                [](asIScriptContext&) {})) {
            CSquadMonster::SetActivity(NewActivity);
        }
    }
    void StartTask(Task_t* pTask) override {
        asIScriptFunction* fn = nullptr;
        if (pTask == nullptr || ResolveCallable(hl::scripting::EntityVirtualSlot::StartTask, fn) == nullptr) {
            CSquadMonster::StartTask(pTask);
            return;
        }
        hl::scripting::TaskValue t{pTask->iTask, pTask->flData};
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::StartTask, [&t](asIScriptContext& ctx) { ctx.SetArgObject(0, &t); },
                [](asIScriptContext&) {})) {
            CSquadMonster::StartTask(pTask);
        }
    }
    void RunTask(Task_t* pTask) override {
        asIScriptFunction* fn = nullptr;
        if (pTask == nullptr || ResolveCallable(hl::scripting::EntityVirtualSlot::RunTask, fn) == nullptr) {
            CSquadMonster::RunTask(pTask);
            return;
        }
        hl::scripting::TaskValue t{pTask->iTask, pTask->flData};
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::RunTask, [&t](asIScriptContext& ctx) { ctx.SetArgObject(0, &t); },
                [](asIScriptContext&) {})) {
            CSquadMonster::RunTask(pTask);
        }
    }
    void DeathSound() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::DeathSound);
    }
    void PainSound() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::PainSound);
    }
    void IdleSound() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::IdleSound);
    }
    void PrescheduleThink() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::PrescheduleThink);
    }
    void GibMonster() override {
        InvokeVoid(hl::scripting::EntityVirtualSlot::GibMonster);
    }
    Schedule_t* GetSchedule() override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::GetSchedule, fn) == nullptr) {
            return CSquadMonster::GetSchedule();
        }
        int id = -1;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::GetSchedule, [](asIScriptContext&) {},
                [&id](asIScriptContext& ctx) { id = static_cast<int>(ctx.GetReturnDWord()); }) ||
            id < 0) {
            return CSquadMonster::GetSchedule();
        }
        return ResolveScriptOrStockSchedule(this, id);
    }
    Schedule_t* GetScheduleOfType(int Type) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::GetScheduleOfType, fn) == nullptr) {
            return CSquadMonster::GetScheduleOfType(Type);
        }
        int id = -1;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::GetScheduleOfType,
                [Type](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(Type)); },
                [&id](asIScriptContext& ctx) { id = static_cast<int>(ctx.GetReturnDWord()); }) ||
            id < 0) {
            return CSquadMonster::GetScheduleOfType(Type);
        }
        return ResolveScriptOrStockSchedule(this, id);
    }
    void TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* ptr,
                     int bitsDamageType) override {
        asIScriptFunction* fn = nullptr;
        if (ptr == nullptr || ResolveCallable(hl::scripting::EntityVirtualSlot::TraceAttack, fn) == nullptr) {
            CSquadMonster::TraceAttack(pevAttacker, flDamage, vecDir, ptr, bitsDamageType);
            return;
        }
        auto* atkObj = AcquireEdictEntVars(pevAttacker);
        hl::scripting::Vec3Value dir{vecDir.x, vecDir.y, vecDir.z};
        hl::scripting::ScriptTraceResult tr;
        tr.fAllSolid = ptr->fAllSolid != 0;
        tr.fStartSolid = ptr->fStartSolid != 0;
        tr.fInOpen = ptr->fInOpen != 0;
        tr.fInWater = ptr->fInWater != 0;
        tr.flFraction = ptr->flFraction;
        tr.vecEndPos = {ptr->vecEndPos.x, ptr->vecEndPos.y, ptr->vecEndPos.z};
        tr.vecPlaneNormal = {ptr->vecPlaneNormal.x, ptr->vecPlaneNormal.y, ptr->vecPlaneNormal.z};
        tr.pHit = (ptr->pHit != nullptr && !ptr->pHit->free && g_engfuncs.pfnIndexOfEdict != nullptr)
                      ? g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(ptr->pHit))
                      : hl::scripting::EntityHandle::Invalid();
        tr.iHitgroup = ptr->iHitgroup;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::TraceAttack,
            [atkObj, flDamage, &dir, &tr, bitsDamageType](asIScriptContext& ctx) {
                ctx.SetArgObject(0, atkObj);
                ctx.SetArgFloat(1, flDamage);
                ctx.SetArgObject(2, &dir);
                ctx.SetArgObject(3, &tr);
                ctx.SetArgDWord(4, static_cast<asDWORD>(bitsDamageType));
            },
            [](asIScriptContext&) {});
        g_runtime.GetDispatchRegistry().RecycleEntVars(atkObj);
        if (!ok) {
            CSquadMonster::TraceAttack(pevAttacker, flDamage, vecDir, ptr, bitsDamageType);
        }
    }
    int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override {
        asIScriptFunction* fn = nullptr;
        if (ResolveCallable(hl::scripting::EntityVirtualSlot::TakeDamage, fn) == nullptr) {
            return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        auto* infObj = AcquireEdictEntVars(pevInflictor);
        auto* atkObj = AcquireEdictEntVars(pevAttacker);
        int rc = 0;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::TakeDamage,
            [infObj, atkObj, flDamage, bitsDamageType](asIScriptContext& ctx) {
                ctx.SetArgObject(0, infObj);
                ctx.SetArgObject(1, atkObj);
                ctx.SetArgFloat(2, flDamage);
                ctx.SetArgDWord(3, static_cast<asDWORD>(bitsDamageType));
            },
            [&rc](asIScriptContext& ctx) { rc = static_cast<int>(ctx.GetReturnDWord()); });
        g_runtime.GetDispatchRegistry().RecycleEntVars(infObj);
        g_runtime.GetDispatchRegistry().RecycleEntVars(atkObj);
        if (!ok) {
            return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        return rc;
    }
};

class CScriptedWeapon : public CBasePlayerWeapon {
public:
    char m_mapClassname[64] = {};
    char m_itemName[64] = {};
    char m_itemAmmo1[64] = {};
    char m_itemAmmo2[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            edict_t* entEdict = ENT(pev);
            if (entEdict != nullptr) {
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));
            }
        }
    }

    const hl::scripting::EntityReplacementEntry* ResolveCallable(hl::scripting::EntityVirtualSlot slot,
                                                                 asIScriptFunction*& outFn) noexcept {
        return m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, outFn);
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = ResolveCallable(slot, fn);
        if (entry == nullptr || fn == nullptr) {
            return false;
        }
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            return false;
        }
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::Spawn();
        }
    }
    void Precache() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::Precache();
        }
    }
    void KeyValue(KeyValueData* pkvd) override {
        if (pkvd == nullptr) {
            return;
        }
        std::string k = pkvd->szKeyName != nullptr ? pkvd->szKeyName : "";
        std::string v = pkvd->szValue != nullptr ? pkvd->szValue : "";
        bool handled = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::KeyValue,
            [&k, &v](asIScriptContext& ctx) {
                ctx.SetArgObject(0, &k);
                ctx.SetArgObject(1, &v);
            },
            [&handled](asIScriptContext& ctx) { handled = ctx.GetReturnByte() != 0; });
        if (ok && handled) {
            pkvd->fHandled = TRUE;
        } else {
            CBasePlayerWeapon::KeyValue(pkvd);
        }
    }
    int GetItemInfo(ItemInfo* p) override {
        if (p == nullptr) {
            return 0;
        }
        hl::scripting::ScriptItemInfo info;
        bool filled = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::GetItemInfo,
            [&info](asIScriptContext& ctx) { ctx.SetArgObject(0, &info); },
            [&filled](asIScriptContext& ctx) { filled = ctx.GetReturnByte() != 0; });
        if (!ok || !filled) {
            return CBasePlayerWeapon::GetItemInfo(p);
        }
        std::snprintf(m_itemName, sizeof(m_itemName), "%s", info.pszName.c_str());
        std::snprintf(m_itemAmmo1, sizeof(m_itemAmmo1), "%s", info.pszAmmo1.c_str());
        std::snprintf(m_itemAmmo2, sizeof(m_itemAmmo2), "%s", info.pszAmmo2.c_str());
        p->pszName = m_itemName[0] != '\0' ? m_itemName : nullptr;
        p->pszAmmo1 = m_itemAmmo1[0] != '\0' ? m_itemAmmo1 : nullptr;
        p->iMaxAmmo1 = info.iMaxAmmo1;
        p->pszAmmo2 = m_itemAmmo2[0] != '\0' ? m_itemAmmo2 : nullptr;
        p->iMaxAmmo2 = info.iMaxAmmo2;
        p->iMaxClip = info.iMaxClip;
        p->iSlot = info.iSlot;
        p->iPosition = info.iPosition;
        p->iId = info.iId;
        p->iWeight = info.iWeight;
        p->iFlags = info.iFlags;
        return 1;
    }
    void ClearPendingFallThink() noexcept {
        if (m_pPlayer != nullptr && m_pfnThink == static_cast<void (CBaseEntity::*)()>(&CBasePlayerItem::FallThink)) {
            SetThink(nullptr);
        }
    }
    BOOL Deploy() override {
        ClearPendingFallThink();
        bool ret = false;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Deploy, [](asIScriptContext&) {},
                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {
            return CBasePlayerWeapon::Deploy();
        }
        return ret ? TRUE : FALSE;
    }
    void Holster(int skiplocal = 0) override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Holster,
                [skiplocal](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(skiplocal)); },
                [](asIScriptContext&) {})) {
            CBasePlayerWeapon::Holster(skiplocal);
        }
    }
    BOOL CanDeploy() override {
        bool ret = false;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::CanDeploy, [](asIScriptContext&) {},
                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {
            return CBasePlayerWeapon::CanDeploy();
        }
        return ret ? TRUE : FALSE;
    }
    BOOL CanHolster() override {
        bool ret = false;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::CanHolster, [](asIScriptContext&) {},
                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {
            return CBasePlayerWeapon::CanHolster();
        }
        return ret ? TRUE : FALSE;
    }
    void PrimaryAttack() override {
        ClearPendingFallThink();
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::PrimaryAttack, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::PrimaryAttack();
        }
    }
    void SecondaryAttack() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::SecondaryAttack, [](asIScriptContext&) {},
                [](asIScriptContext&) {})) {
            CBasePlayerWeapon::SecondaryAttack();
        }
    }
    void Reload() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Reload, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::Reload();
        }
    }
    void WeaponIdle() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::WeaponIdle, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::WeaponIdle();
        }
    }
    void ItemPostFrame() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::ItemPostFrame, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::ItemPostFrame();
        }
    }
    int AddToPlayer(CBasePlayer* pPlayer) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::AddToPlayer, m_activeVirtualMask,
                                    fn) == nullptr) {
            return CBasePlayerWeapon::AddToPlayer(pPlayer);
        }
        if (pPlayer == nullptr || pPlayer->pev == nullptr) {
            return CBasePlayerWeapon::AddToPlayer(pPlayer);
        }
        edict_t* pe = ENT(pPlayer->pev);
        hl::scripting::EntityHandle ph = (pe != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
                                             ? g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(pe))
                                             : hl::scripting::EntityHandle::Invalid();
        asIScriptObject* playerProxy = g_runtime.GetEntityProxy(ph, true);
        if (playerProxy == nullptr) {
            return CBasePlayerWeapon::AddToPlayer(pPlayer);
        }
        bool ret = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::AddToPlayer,
            [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });
        playerProxy->Release();
        if (!ok) {
            return CBasePlayerWeapon::AddToPlayer(pPlayer);
        }
        return ret ? TRUE : FALSE;
    }
    BOOL UseDecrement() override {
        bool ret = false;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::UseDecrement, [](asIScriptContext&) {},
                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {
            return CBasePlayerWeapon::UseDecrement();
        }
        return ret ? TRUE : FALSE;
    }
    void Think() override {
        if (m_pfnThink != nullptr) {
            CBasePlayerWeapon::Think();
            return;
        }
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Think, [](asIScriptContext&) {}, [](asIScriptContext&) {})) {
            CBasePlayerWeapon::Think();
        }
    }
};

static bool DerivesFromScriptType(const asITypeInfo* type, const char* targetBaseName) noexcept {
    for (const asITypeInfo* cur = type; cur != nullptr; cur = cur->GetBaseType()) {
        const char* name = cur->GetName();
        if (name != nullptr && std::strcmp(name, targetBaseName) == 0) {
            return true;
        }
    }
    return false;
}

class CScriptedEntity : public CBaseToggle {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    hl::scripting::ScriptEntVars* AcquireEntVars(entvars_t* raw) {
        edict_t* e = raw != nullptr ? ENT(raw) : nullptr;
        const int idx = (e != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(e) : -1;
        return g_runtime.GetDispatchRegistry().AcquireEntVars(
            &g_runtime, idx >= 0 ? g_runtime.MakeEntityHandle(idx) : hl::scripting::EntityHandle::Invalid());
    }

    asIScriptObject* WrapEntity(CBaseEntity* ent) {
        if (ent == nullptr || ent->pev == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr)
            return nullptr;
        edict_t* e = ENT(ent->pev);
        if (e == nullptr)
            return nullptr;
        return g_runtime.GetEntityProxy(g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e)), false);
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CBaseToggle::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CBaseToggle::Precache();
    }
    void KeyValue(KeyValueData* pkvd) override {
        if (pkvd == nullptr)
            return;
        std::string k = pkvd->szKeyName != nullptr ? pkvd->szKeyName : "";
        std::string v = pkvd->szValue != nullptr ? pkvd->szValue : "";
        bool handled = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::KeyValue,
            [&k, &v](asIScriptContext& ctx) {
                ctx.SetArgObject(0, &k);
                ctx.SetArgObject(1, &v);
            },
            [&handled](asIScriptContext& ctx) { handled = ctx.GetReturnByte() != 0; });
        if (ok && handled)
            pkvd->fHandled = TRUE;
        else
            CBaseToggle::KeyValue(pkvd);
    }
    void Think() override {
        if (m_pfnThink != nullptr) {
            CBaseToggle::Think();
            return;
        }
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Think, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CBaseToggle::Think();
    }
    void Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::Use, m_activeVirtualMask, fn) ==
            nullptr) {
            CBaseToggle::Use(pActivator, pCaller, useType, value);
            return;
        }
        asIScriptObject* act = WrapEntity(pActivator);
        asIScriptObject* call = WrapEntity(pCaller);
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::Use,
            [act, call, useType, value](asIScriptContext& ctx) {
                ctx.SetArgObject(0, act);
                ctx.SetArgObject(1, call);
                ctx.SetArgDWord(2, static_cast<asDWORD>(useType));
                ctx.SetArgFloat(3, value);
            },
            [](asIScriptContext&) {});
        if (act != nullptr)
            act->Release();
        if (call != nullptr)
            call->Release();
        if (!ok)
            CBaseToggle::Use(pActivator, pCaller, useType, value);
    }
    void Touch(CBaseEntity* pOther) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::Touch, m_activeVirtualMask, fn) ==
            nullptr) {
            CBaseToggle::Touch(pOther);
            return;
        }
        asIScriptObject* other = WrapEntity(pOther);
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::Touch, [other](asIScriptContext& ctx) { ctx.SetArgObject(0, other); },
            [](asIScriptContext&) {});
        if (other != nullptr)
            other->Release();
        if (!ok)
            CBaseToggle::Touch(pOther);
    }
    void Blocked(CBaseEntity* pOther) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::Blocked, m_activeVirtualMask,
                                    fn) == nullptr) {
            CBaseToggle::Blocked(pOther);
            return;
        }
        asIScriptObject* other = WrapEntity(pOther);
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::Blocked, [other](asIScriptContext& ctx) { ctx.SetArgObject(0, other); },
            [](asIScriptContext&) {});
        if (other != nullptr)
            other->Release();
        if (!ok)
            CBaseToggle::Blocked(pOther);
    }
    int ObjectCaps() override {
        int out = 0;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::ObjectCaps, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {
            return CBaseToggle::ObjectCaps();
        }
        return out;
    }
    int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::TakeDamage, m_activeVirtualMask,
                                    fn) == nullptr)
            return CBaseToggle::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        auto* inf = AcquireEntVars(pevInflictor);
        auto* atk = AcquireEntVars(pevAttacker);
        int out = 0;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::TakeDamage,
            [inf, atk, flDamage, bitsDamageType](asIScriptContext& ctx) {
                ctx.SetArgObject(0, inf);
                ctx.SetArgObject(1, atk);
                ctx.SetArgFloat(2, flDamage);
                ctx.SetArgDWord(3, static_cast<asDWORD>(bitsDamageType));
            },
            [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); });
        if (inf != nullptr)
            g_runtime.GetDispatchRegistry().RecycleEntVars(inf);
        if (atk != nullptr)
            g_runtime.GetDispatchRegistry().RecycleEntVars(atk);
        return ok ? out : CBaseToggle::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
    }
    void Killed(entvars_t* pevAttacker, int iGib) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::Killed, m_activeVirtualMask,
                                    fn) == nullptr) {
            CBaseToggle::Killed(pevAttacker, iGib);
            return;
        }
        auto* atk = AcquireEntVars(pevAttacker);
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::Killed,
            [atk, iGib](asIScriptContext& ctx) {
                ctx.SetArgObject(0, atk);
                ctx.SetArgDWord(1, static_cast<asDWORD>(iGib));
            },
            [](asIScriptContext&) {});
        if (atk != nullptr)
            g_runtime.GetDispatchRegistry().RecycleEntVars(atk);
        if (!ok)
            CBaseToggle::Killed(pevAttacker, iGib);
    }
    int Classify() override {
        int out = 0;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Classify, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {
            return CBaseToggle::Classify();
        }
        return out;
    }
    BOOL IsAlive() override {
        return CBaseToggle::IsAlive();
    }
};

class CScriptedItem : public CItem {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CItem::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CItem::Precache();
    }
    BOOL MyTouch(CBasePlayer* pPlayer) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::MyTouch, m_activeVirtualMask,
                                    fn) == nullptr)
            return CItem::MyTouch(pPlayer);
        if (pPlayer == nullptr || pPlayer->pev == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr)
            return FALSE;
        edict_t* pe = ENT(pPlayer->pev);
        asIScriptObject* playerProxy =
            pe != nullptr ? g_runtime.GetEntityProxy(g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(pe)), true)
                          : nullptr;
        if (playerProxy == nullptr)
            return CItem::MyTouch(pPlayer);
        bool ret = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::MyTouch,
            [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });
        playerProxy->Release();
        return ok ? (ret ? TRUE : FALSE) : CItem::MyTouch(pPlayer);
    }
    void Think() override {
        if (m_pfnThink != nullptr) {
            CItem::Think();
            return;
        }
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Think, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CItem::Think();
    }
};

class CScriptedAmmo : public CBasePlayerAmmo {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CBasePlayerAmmo::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CBasePlayerAmmo::Precache();
    }
    BOOL AddAmmo(CBaseEntity* pOther) override {
        asIScriptFunction* fn = nullptr;
        if (m_cache.ResolveCallable(m_mapClassname, hl::scripting::EntityVirtualSlot::AddAmmo, m_activeVirtualMask,
                                    fn) == nullptr)
            return CBasePlayerAmmo::AddAmmo(pOther);
        if (pOther == nullptr || pOther->pev == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr)
            return FALSE;
        edict_t* e = ENT(pOther->pev);
        asIScriptObject* entProxy =
            e != nullptr ? g_runtime.GetEntityProxy(g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e)), false)
                         : nullptr;
        if (entProxy == nullptr)
            return CBasePlayerAmmo::AddAmmo(pOther);
        bool ret = false;
        const bool ok = InvokeSlot(
            hl::scripting::EntityVirtualSlot::AddAmmo,
            [entProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, entProxy); },
            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });
        entProxy->Release();
        return ok ? (ret ? TRUE : FALSE) : CBasePlayerAmmo::AddAmmo(pOther);
    }
};

class CScriptedTalkMonster : public CTalkMonster {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::Precache();
    }
    void SetYawSpeed() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::SetYawSpeed, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::SetYawSpeed();
    }
    int Classify() override {
        int out = 0;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Classify, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); }))
            return CTalkMonster::Classify();
        return out;
    }
    void AlertSound() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::AlertSound, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::AlertSound();
    }
    void PainSound() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::PainSound, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::PainSound();
    }
    void DeathSound() override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::DeathSound, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CTalkMonster::DeathSound();
    }
};

class CScriptedFlyingMonster : public CFlyingMonster {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CFlyingMonster::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CFlyingMonster::Precache();
    }
    void Move(float flInterval = 0.1f) override {
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Move,
                [flInterval](asIScriptContext& ctx) { ctx.SetArgFloat(0, flInterval); }, [](asIScriptContext&) {}))
            CFlyingMonster::Move(flInterval);
    }
    void Stop() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Stop, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CFlyingMonster::Stop();
    }
    int Classify() override {
        int out = 0;
        if (!InvokeSlot(
                hl::scripting::EntityVirtualSlot::Classify, [](asIScriptContext&) {},
                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); }))
            return CFlyingMonster::Classify();
        return out;
    }
};

class CScriptedGrenade : public CGrenade {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    std::uint64_t m_activeVirtualMask = 0;
    ScriptedEntityCache m_cache;

    struct ScopedVirtualBit {
        std::uint64_t* mask;
        std::uint64_t bit;
        ScopedVirtualBit(std::uint64_t* m, hl::scripting::EntityVirtualSlot slot) noexcept
            : mask(m), bit(1ULL << static_cast<std::uint64_t>(slot)) {
            *mask |= bit;
        }
        ~ScopedVirtualBit() noexcept {
            *mask &= ~bit;
        }
    };

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            if (edict_t* e = ENT(pev))
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(e));
        }
    }

    template <typename PrepareFn, typename CaptureFn>
    bool InvokeSlot(hl::scripting::EntityVirtualSlot slot, const PrepareFn& prepare, const CaptureFn& capture) {
        asIScriptFunction* fn = nullptr;
        const auto* entry = m_cache.ResolveCallable(m_mapClassname, slot, m_activeVirtualMask, fn);
        if (entry == nullptr || fn == nullptr)
            return false;
        EnsureValidHandle();
        asIScriptObject* obj = m_cache.AcquireInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr)
            return false;
        const std::uint64_t modId = entry->moduleId;
        g_runtime.GetModuleManager().EnterModuleInvocation(modId);
        hl::scripting::ExecutionResult res;
        {
            ScopedVirtualBit guard(&m_activeVirtualMask, slot);
            res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, &prepare](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    prepare(ctx);
                },
                capture);
        }
        g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return res.status == hl::scripting::ExecutionStatus::Ok;
    }

    void Spawn() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Spawn, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CGrenade::Spawn();
    }
    void Precache() override {
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Precache, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CGrenade::Precache();
    }
    void Think() override {
        if (m_pfnThink != nullptr) {
            CGrenade::Think();
            return;
        }
        if (!InvokeSlot(hl::scripting::EntityVirtualSlot::Think, [](asIScriptContext&) {}, [](asIScriptContext&) {}))
            CGrenade::Think();
    }
};

template <typename AdapterT>
static int SpawnScriptedAdapter(hl::scripting::ScriptRuntime* rt, const char* mapClassname, entvars_s* pev,
                                const hl::scripting::EntityHandle& handle) {
    AdapterT* ent = new (pev) AdapterT;
    if (ent == nullptr) {
        return 0;
    }
    ent->pev = pev;
    std::snprintf(ent->m_mapClassname, sizeof(ent->m_mapClassname), "%s", mapClassname);
    ent->m_scriptHandle = handle;
    asIScriptObject* obj = rt->CreateReplacedEntityInstance(ent->m_mapClassname, ent->m_scriptHandle);
    if (obj != nullptr) {
        obj->Release();
    }
    return 1;
}

static int TrySpawnScriptedEntityTrampoline(const char* mapClassname, entvars_s* pev, void* userData) {
    auto* rt = static_cast<hl::scripting::ScriptRuntime*>(userData);
    if (rt == nullptr || mapClassname == nullptr || pev == nullptr || !rt->IsInitialized() ||
        !rt->GetEntityReplacements().HasReplacements()) {
        return 0;
    }
    if (std::strlen(mapClassname) >= sizeof(CScriptedMonster::m_mapClassname)) {
        return 0;
    }
    if (std::strcmp(mapClassname, "player") == 0 || std::strcmp(mapClassname, "worldspawn") == 0 ||
        std::strcmp(mapClassname, "bodyque") == 0) {
        return 0;
    }
    const auto* entry = rt->GetEntityReplacements().Find(mapClassname);
    if (entry == nullptr) {
        return 0;
    }
    edict_t* entEdict = ENT(pev);
    if (entEdict == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr || GET_PRIVATE(entEdict) != nullptr) {
        return 0;
    }
    const hl::scripting::EntityHandle handle = rt->MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));
    if (DerivesFromScriptType(entry->scriptType, "CBasePlayerWeapon")) {
        return SpawnScriptedAdapter<CScriptedWeapon>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CBasePlayerAmmo")) {
        return SpawnScriptedAdapter<CScriptedAmmo>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CItem")) {
        return SpawnScriptedAdapter<CScriptedItem>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CTalkMonster")) {
        return SpawnScriptedAdapter<CScriptedTalkMonster>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CFlyingMonster")) {
        return SpawnScriptedAdapter<CScriptedFlyingMonster>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CGrenade")) {
        return SpawnScriptedAdapter<CScriptedGrenade>(rt, mapClassname, pev, handle);
    }
    if (DerivesFromScriptType(entry->scriptType, "CBaseMonster")) {
        return SpawnScriptedAdapter<CScriptedMonster>(rt, mapClassname, pev, handle);
    }
    return SpawnScriptedAdapter<CScriptedEntity>(rt, mapClassname, pev, handle);
}
#endif

void HL_Script_GameDLLInit() {
    g_runtime.AttachHost(g_host);
#ifdef HL_ENABLE_STAGE3_CODEGEN
    g_runtime.GetDispatchRegistry().SetTargetHookSlot(
        "CZombie::TakeDamage", hl::scripting::generated::FindGeneratedHookId("CZombie::TakeDamage"));
    hl::scripting::HookTable::SetEntitySpawnCallback(TrySpawnScriptedEntityTrampoline, &g_runtime);
    g_runtime.GetScheduleRegistry().SetUnloadCallback(ResetSchedulesForUnloadingModule);
#endif
    if (!g_cvarsRegistered) {
        CVAR_REGISTER(&g_cvarAsEnable);
        CVAR_REGISTER(&g_cvarAsTraceLifecycle);
        CVAR_REGISTER(&g_cvarAsBudgetMs);
        CVAR_REGISTER(&g_cvarAsBudgetSteps);
        CVAR_REGISTER(&g_cvarAsJitMode);
        g_cvarsRegistered = true;
    }

    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_status"), Cmd_AsStatus);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_cmd"), Cmd_AsCmd);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_load"), Cmd_AsPluginLoad);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_unload"), Cmd_AsPluginUnload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_reload"), Cmd_AsPluginReload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_map_reload"), Cmd_AsMapReload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_map_unload"), Cmd_AsMapUnload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_gc"), Cmd_AsGc);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_dispatch_status"), Cmd_AsDispatchStatus);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_jit_status"), Cmd_AsJitStatus);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_profile"), Cmd_AsProfile);
#ifdef HL_ENABLE_STAGE3_TEST_COMMANDS
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_stage3_test_zombie"), Cmd_AsStage3TestZombie);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_stage3_gameplay_damage"), Cmd_AsStage3GameplayDamage);
#endif

    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] GameDLLInit enabled=%d budget_ms=%.0f budget_steps=%.0f\n",
                 g_cvarAsEnable.value != 0.0f ? 1 : 0, g_cvarAsBudgetMs.value, g_cvarAsBudgetSteps.value);
    }
}

void HL_Script_OnWorldSpawnBegin() {
    g_firstFrameTraced = false;
    g_runtime.OnWorldSpawnBegin();
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldSpawnBegin map=%s map_epoch=%llu enabled=%d vm=%s\n", g_host.GetMapName().c_str(),
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()), g_host.IsRuntimeEnabled() ? 1 : 0,
                 g_runtime.IsInitialized() ? "ready" : "none");
    }
}

void HL_Script_OnWorldPrecache(bool fromSpawn) {
    g_runtime.OnWorldPrecache(fromSpawn);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldPrecache from_spawn=%d map=%s map_epoch=%llu\n", fromSpawn ? 1 : 0,
                 g_host.GetMapName().c_str(), static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

void HL_Script_OnWorldSpawnEnd() {
    g_runtime.OnWorldSpawnEnd();
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldSpawnEnd map_epoch=%llu\n",
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

void HL_Script_OnEntitySpawn(edict_t* pent) {
    if (pent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    g_runtime.OnEntitySpawn(g_engfuncs.pfnIndexOfEdict(pent));
}

void HL_Script_OnEntitySave(edict_t* pent) {
    if (pent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    g_runtime.OnEntitySave(g_engfuncs.pfnIndexOfEdict(pent));
}

void HL_Script_OnEntityRestoreBegin(edict_t* pent) {
    if (pent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    const int idx = g_engfuncs.pfnIndexOfEdict(pent);
    g_runtime.OnEntityRestoreBegin(idx);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] EntityRestoreBegin index=%d map_epoch=%llu\n", idx,
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

void HL_Script_OnEntityRestoreComplete(edict_t* pent) {
    if (pent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    const int idx = g_engfuncs.pfnIndexOfEdict(pent);
    g_runtime.OnEntityRestoreComplete(idx);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] EntityRestoreComplete index=%d map_epoch=%llu\n", idx,
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

extern "C" int HL_Script_Dispatch_CZombie_TakeDamage(int edictIndex, struct entvars_s* pevInflictor,
                                                     struct entvars_s* pevAttacker, float flDamage, int bitsDamageType,
                                                     int (*origFn)(void* self, struct entvars_s* pevInflictor,
                                                                   struct entvars_s* pevAttacker, float flDamage,
                                                                   int bitsDamageType),
                                                     void* self) {
    edict_t* infEnt = pevInflictor != nullptr ? ENT(pevInflictor) : nullptr;
    edict_t* atkEnt = pevAttacker != nullptr ? ENT(pevAttacker) : nullptr;
    const int infIdx =
        (infEnt != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(infEnt) : -1;
    const int atkIdx =
        (atkEnt != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(atkEnt) : -1;
    const TypedZombieTakeDamageOrigFn prevOrig = g_tlsZombieOrigFn;
    g_tlsZombieOrigFn = origFn;
    const int rc = g_runtime.DispatchZombieTakeDamage(edictIndex, infIdx, atkIdx, flDamage, bitsDamageType,
                                                      CallTypedZombieOrig, self, pevInflictor, pevAttacker);
    g_tlsZombieOrigFn = prevOrig;
    return rc;
}

void HL_Script_OnServerActivate(edict_t* pEdictList, int edictCount, int clientMax) {
    (void)pEdictList;
    g_runtime.OnServerActivate(edictCount, clientMax);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ServerActivate map=%s map_epoch=%llu edicts=%d clients=%d vm=%s\n",
                 g_host.GetMapName().c_str(), static_cast<unsigned long long>(g_runtime.GetMapEpoch()), edictCount,
                 clientMax, g_runtime.IsInitialized() ? "ready" : "none");
    }
}

void HL_Script_OnStartFrame() {
    if (!g_firstFrameTraced) {
        g_firstFrameTraced = true;
        if (ShouldTrace()) {
            TraceLog("[hl_as][trace] StartFrame(first) map_epoch=%llu time=%.3f\n",
                     static_cast<unsigned long long>(g_runtime.GetMapEpoch()), g_host.GetTime());
        }
    }
    g_runtime.OnStartFrame();
}

bool HL_Script_OnClientConnect(edict_t* pEntity, const char* pszName, const char* pszAddress) {
    const int idx =
        (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientConnect index=%d name=%s map_epoch=%llu\n", idx,
                 pszName != nullptr ? pszName : "", static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    return g_runtime.OnClientConnect(idx, pszName, pszAddress);
}

void HL_Script_OnClientPutInServer(edict_t* pEntity) {
    const int idx =
        (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientPutInServer index=%d map_epoch=%llu\n", idx,
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnClientPutInServer(idx);
}

bool HL_Script_OnClientCommand(edict_t* pEntity) {
    if (g_engfuncs.pfnCmd_Argv == nullptr) {
        return false;
    }
    const char* rawCmd = g_engfuncs.pfnCmd_Argv(0);
    if (rawCmd == nullptr || rawCmd[0] == '\0') {
        return false;
    }
    if (std::strncmp(rawCmd, "as_", 3) == 0) {
        return false;
    }
    const int idx =
        (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    return g_runtime.OnClientCommand(idx, rawCmd);
}

void HL_Script_OnClientDisconnect(edict_t* pEntity) {
    const int idx =
        (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientDisconnect index=%d map_epoch=%llu\n", idx,
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnClientDisconnect(idx);
}

void HL_Script_OnServerDeactivate() {
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ServerDeactivate map_epoch=%llu\n",
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnServerDeactivate();
}

void HL_Script_OnFreeEntPrivateData(edict_t* pEnt) {
    if (pEnt == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    g_runtime.OnEntityFreed(g_engfuncs.pfnIndexOfEdict(pEnt));
}

void HL_Script_OnGameShutdown() {
    hl::scripting::HookTable::SetEntitySpawnCallback(nullptr, nullptr);
    hl::scripting::HookTable::ResetAll();
    const int remainingRefs = g_runtime.Shutdown();
    if (ShouldTrace() || remainingRefs != 0) {
        TraceLog("[hl_as][trace] GameShutdown map_epoch=%llu remaining_refs=%d\n",
                 static_cast<unsigned long long>(g_runtime.GetMapEpoch()), remainingRefs);
    }
}

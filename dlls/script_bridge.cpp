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
#include "stage5_fields_gen.h"
#include "as_hooks_gen.h"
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
class CScriptedMonster : public CSquadMonster {
public:
    char m_mapClassname[64] = {};
    hl::scripting::EntityHandle m_scriptHandle;
    bool m_inScriptCall = false;

    void EnsureValidHandle() noexcept {
        if (!g_runtime.IsHandleValid(m_scriptHandle) && pev != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) {
            edict_t* entEdict = ENT(pev);
            if (entEdict != nullptr) {
                m_scriptHandle = g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));
            }
        }
    }

    void Spawn() override {
        if (m_inScriptCall || m_mapClassname[0] == '\0' || !g_runtime.IsInitialized()) {
            CSquadMonster::Spawn();
            return;
        }
        const auto* entry = g_runtime.GetEntityReplacements().Find(m_mapClassname);
        if (entry == nullptr || !g_runtime.GetModuleManager().IsModuleCallable(entry->moduleId)) {
            CSquadMonster::Spawn();
            return;
        }
        EnsureValidHandle();
        const std::uint64_t modId = entry->moduleId;
        asIScriptObject* obj = g_runtime.CreateReplacedEntityInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            CSquadMonster::Spawn();
            return;
        }
        asITypeInfo* ti = obj->GetObjectType();
        asIScriptFunction* fn = ti != nullptr ? ti->GetMethodByDecl("void Spawn()") : nullptr;
        if (fn != nullptr) {
            g_runtime.GetModuleManager().EnterModuleInvocation(modId);
            m_inScriptCall = true;
            g_runtime.GetContextPool().ExecuteFunction(*fn, modId, false,
                                                       [obj](asIScriptContext& ctx) { ctx.SetObject(obj); });
            m_inScriptCall = false;
            g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        } else {
            CSquadMonster::Spawn();
        }
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
    }

    void Precache() override {
        if (m_inScriptCall || m_mapClassname[0] == '\0' || !g_runtime.IsInitialized()) {
            CSquadMonster::Precache();
            return;
        }
        const auto* entry = g_runtime.GetEntityReplacements().Find(m_mapClassname);
        if (entry == nullptr || !g_runtime.GetModuleManager().IsModuleCallable(entry->moduleId)) {
            CSquadMonster::Precache();
            return;
        }
        EnsureValidHandle();
        const std::uint64_t modId = entry->moduleId;
        asIScriptObject* obj = g_runtime.CreateReplacedEntityInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            CSquadMonster::Precache();
            return;
        }
        asITypeInfo* ti = obj->GetObjectType();
        asIScriptFunction* fn = ti != nullptr ? ti->GetMethodByDecl("void Precache()") : nullptr;
        if (fn != nullptr) {
            g_runtime.GetModuleManager().EnterModuleInvocation(modId);
            m_inScriptCall = true;
            g_runtime.GetContextPool().ExecuteFunction(*fn, modId, false,
                                                       [obj](asIScriptContext& ctx) { ctx.SetObject(obj); });
            m_inScriptCall = false;
            g_runtime.GetModuleManager().ExitModuleInvocation(modId);
        } else {
            CSquadMonster::Precache();
        }
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
    }

    int Classify() override {
        if (m_inScriptCall || m_mapClassname[0] == '\0' || !g_runtime.IsInitialized()) {
            return CSquadMonster::Classify();
        }
        const auto* entry = g_runtime.GetEntityReplacements().Find(m_mapClassname);
        if (entry == nullptr || !g_runtime.GetModuleManager().IsModuleCallable(entry->moduleId)) {
            return CSquadMonster::Classify();
        }
        EnsureValidHandle();
        const std::uint64_t modId = entry->moduleId;
        asIScriptObject* obj = g_runtime.CreateReplacedEntityInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            return CSquadMonster::Classify();
        }
        int outClass = CSquadMonster::Classify();
        asITypeInfo* ti = obj->GetObjectType();
        asIScriptFunction* fn = ti != nullptr ? ti->GetMethodByDecl("int Classify()") : nullptr;
        if (fn != nullptr) {
            g_runtime.GetModuleManager().EnterModuleInvocation(modId);
            m_inScriptCall = true;
            auto res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false, [obj](asIScriptContext& ctx) { ctx.SetObject(obj); },
                [&outClass](asIScriptContext& ctx) { outClass = static_cast<int>(ctx.GetReturnDWord()); });
            m_inScriptCall = false;
            g_runtime.GetModuleManager().ExitModuleInvocation(modId);
            if (res.status != hl::scripting::ExecutionStatus::Ok) {
                outClass = CSquadMonster::Classify();
            }
        }
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return outClass;
    }

    int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override {
        if (m_inScriptCall || m_mapClassname[0] == '\0' || !g_runtime.IsInitialized()) {
            return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        const auto* entry = g_runtime.GetEntityReplacements().Find(m_mapClassname);
        if (entry == nullptr || !g_runtime.GetModuleManager().IsModuleCallable(entry->moduleId)) {
            return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        EnsureValidHandle();
        const std::uint64_t modId = entry->moduleId;
        asIScriptObject* obj = g_runtime.CreateReplacedEntityInstance(m_mapClassname, m_scriptHandle);
        if (obj == nullptr) {
            return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        asITypeInfo* ti = obj->GetObjectType();
        asIScriptFunction* fn =
            ti != nullptr ? ti->GetMethodByDecl("int TakeDamage(entvars_t@, entvars_t@, float, int)") : nullptr;
        int rc = 0;
        if (fn != nullptr) {
            edict_t* infE = pevInflictor != nullptr ? ENT(pevInflictor) : nullptr;
            edict_t* atkE = pevAttacker != nullptr ? ENT(pevAttacker) : nullptr;
            const int infIdx =
                (infE != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(infE) : -1;
            const int atkIdx =
                (atkE != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr) ? g_engfuncs.pfnIndexOfEdict(atkE) : -1;
            auto* infObj = new hl::scripting::ScriptEntVars(
                &g_runtime, infIdx >= 0 ? g_runtime.MakeEntityHandle(infIdx) : hl::scripting::EntityHandle::Invalid());
            auto* atkObj = new hl::scripting::ScriptEntVars(
                &g_runtime, atkIdx >= 0 ? g_runtime.MakeEntityHandle(atkIdx) : hl::scripting::EntityHandle::Invalid());
            g_runtime.GetModuleManager().EnterModuleInvocation(modId);
            m_inScriptCall = true;
            auto res = g_runtime.GetContextPool().ExecuteFunction(
                *fn, modId, false,
                [obj, infObj, atkObj, flDamage, bitsDamageType](asIScriptContext& ctx) {
                    ctx.SetObject(obj);
                    ctx.SetArgObject(0, infObj);
                    ctx.SetArgObject(1, atkObj);
                    ctx.SetArgFloat(2, flDamage);
                    ctx.SetArgDWord(3, static_cast<asDWORD>(bitsDamageType));
                },
                [&rc](asIScriptContext& ctx) { rc = static_cast<int>(ctx.GetReturnDWord()); });
            m_inScriptCall = false;
            g_runtime.GetModuleManager().ExitModuleInvocation(modId);
            infObj->Release();
            atkObj->Release();
            if (res.status != hl::scripting::ExecutionStatus::Ok) {
                rc = CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            }
        } else {
            rc = CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
        }
        obj->Release();
        g_runtime.GetModuleManager().FlushPendingUnloads();
        return rc;
    }
};

static int TrySpawnScriptedEntityTrampoline(const char* mapClassname, entvars_s* pev, void* userData) {
    auto* rt = static_cast<hl::scripting::ScriptRuntime*>(userData);
    if (rt == nullptr || mapClassname == nullptr || pev == nullptr || !rt->IsInitialized() ||
        !rt->GetEntityReplacements().HasReplacements()) {
        return 0;
    }
    if (std::strlen(mapClassname) >= sizeof(CScriptedMonster::m_mapClassname)) {
        return 0;
    }
    if (rt->GetEntityReplacements().Find(mapClassname) == nullptr) {
        return 0;
    }
    edict_t* entEdict = ENT(pev);
    if (entEdict == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr || GET_PRIVATE(entEdict) != nullptr) {
        return 0;
    }
    CScriptedMonster* ent = new (pev) CScriptedMonster;
    if (ent == nullptr) {
        return 0;
    }
    ent->pev = pev;
    std::snprintf(ent->m_mapClassname, sizeof(ent->m_mapClassname), "%s", mapClassname);
    ent->m_scriptHandle = rt->MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));
    asIScriptObject* obj = rt->CreateReplacedEntityInstance(ent->m_mapClassname, ent->m_scriptHandle);
    if (obj != nullptr) {
        obj->Release();
    }
    return 1;
}
#endif

void HL_Script_GameDLLInit() {
    g_runtime.AttachHost(g_host);
#ifdef HL_ENABLE_STAGE3_CODEGEN
    g_runtime.GetDispatchRegistry().SetTargetHookSlot(
        "CZombie::TakeDamage", hl::scripting::generated::FindGeneratedHookId("CZombie::TakeDamage"));
    hl::scripting::HookTable::SetEntitySpawnCallback(TrySpawnScriptedEntityTrampoline, &g_runtime);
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

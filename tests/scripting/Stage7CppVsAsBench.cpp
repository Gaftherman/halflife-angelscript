#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "as_hooks_gen.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptAiBindings.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting::tests::stage7_bench {

using namespace hl::scripting;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage7_weapon_perf_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawEntVars {
    float health = 100.0f;
    float yawSpeed = 90.0f;
    float nextThink = 0.0f;
    int flags = 0;
    int body = 0;
    int effects = 0;
    int weapons = 0;
    int spawnflags = 0;
    Vec3Value origin{};
    Vec3Value angles{};
    Vec3Value vAngle{};
    Vec3Value velocity{};
    Vec3Value punchAngle{};
};

struct MockEntityState {
    bool live = false;
    int freeFlag = 0;
    int serial = 1;
    std::string classname;
    MockRawEntVars raw{};
};

class Stage7MockHost : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    float time = 10.0f;
    int budgetMs = 500;
    std::uint64_t budgetSteps = 250000;
    int jitMode = 1;
    bool useFastOps = true;
    MockEntityState ents[8];

    int precacheModelCount = 0;
    int precacheSoundCount = 0;
    int precacheEventCount = 0;
    int fallInitCount = 0;
    int defaultDeployCount = 0;
    int sendWeaponAnimCount = 0;
    int playbackEventCount = 0;
    int traceLineCount = 0;
    int traceHullCount = 0;
    int traceAttackCount = 0;
    int clearMultiDmgCount = 0;
    int applyMultiDmgCount = 0;
    int decalGunshotCount = 0;
    int textureSoundCount = 0;
    int emitSoundCount = 0;
    int playerAnimCount = 0;
    int playerNextAttackCount = 0;
    int playerWeaponVolCount = 0;
    int baseKeyValueCount = 0;
    bool traceHit = false;
    int traceHitIndex = 3;
    float traceHitFraction = 1.0f;
    bool hitTargetAlive = true;
    int hitTargetClassify = 2;
    bool hitTargetIsBsp = false;
    float playerNextAttackVal = 0.0f;
    int playerWeaponVolVal = 0;
    int lastWeaponAnim = -1;
    float weaponTimeBase = 10.0f;
    bool multiplayer = false;
    float lastTraceAttackDmg = 0.0f;
    int lastTraceAttackBits = 0;

    Stage7MockHost() {
        ents[1].live = true;
        ents[1].classname = "weapon_crowbar";
        ents[2].live = true;
        ents[2].classname = "player";
        ents[2].raw.origin = {0.0f, 0.0f, 0.0f};
        ents[2].raw.vAngle = {0.0f, 0.0f, 0.0f};
        ents[3].live = true;
        ents[3].classname = "monster_zombie";
        ents[3].raw.health = 80.0f;
        ents[3].raw.origin = {24.0f, 0.0f, 0.0f};
        ents[4].live = true;
        ents[4].classname = "monster_human_grunt";
        ents[4].raw.health = 50.0f;
        ents[4].raw.weapons = 3;
        ents[5].live = true;
        ents[5].classname = "monster_alien_grunt";
        ents[5].raw.health = 60.0f;
    }

    static float FastGetF(void* ctx, int idx, int serial, EntVarsFieldId f) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return 0.0f;
        if (f == EntVarsFieldId::Health)
            return self->ents[idx].raw.health;
        if (f == EntVarsFieldId::YawSpeed)
            return self->ents[idx].raw.yawSpeed;
        if (f == EntVarsFieldId::NextThink)
            return self->ents[idx].raw.nextThink;
        return 0.0f;
    }
    static void FastSetF(void* ctx, int idx, int serial, EntVarsFieldId f, float v) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return;
        if (f == EntVarsFieldId::Health)
            self->ents[idx].raw.health = v;
        else if (f == EntVarsFieldId::YawSpeed)
            self->ents[idx].raw.yawSpeed = v;
        else if (f == EntVarsFieldId::NextThink)
            self->ents[idx].raw.nextThink = v;
    }
    static int FastGetI(void* ctx, int idx, int serial, EntVarsFieldId f) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return 0;
        if (f == EntVarsFieldId::Flags)
            return self->ents[idx].raw.flags;
        if (f == EntVarsFieldId::Body)
            return self->ents[idx].raw.body;
        if (f == EntVarsFieldId::Effects)
            return self->ents[idx].raw.effects;
        if (f == EntVarsFieldId::Weapons)
            return self->ents[idx].raw.weapons;
        if (f == EntVarsFieldId::SpawnFlags)
            return self->ents[idx].raw.spawnflags;
        return 0;
    }
    static void FastSetI(void* ctx, int idx, int serial, EntVarsFieldId f, int v) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return;
        if (f == EntVarsFieldId::Flags)
            self->ents[idx].raw.flags = v;
        else if (f == EntVarsFieldId::Body)
            self->ents[idx].raw.body = v;
        else if (f == EntVarsFieldId::Effects)
            self->ents[idx].raw.effects = v;
        else if (f == EntVarsFieldId::Weapons)
            self->ents[idx].raw.weapons = v;
        else if (f == EntVarsFieldId::SpawnFlags)
            self->ents[idx].raw.spawnflags = v;
    }
    static Vec3Value FastGetV(void* ctx, int idx, int serial, EntVarsFieldId f) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return {};
        if (f == EntVarsFieldId::Origin)
            return self->ents[idx].raw.origin;
        if (f == EntVarsFieldId::Angles)
            return self->ents[idx].raw.angles;
        if (f == EntVarsFieldId::VAngle)
            return self->ents[idx].raw.vAngle;
        if (f == EntVarsFieldId::Velocity)
            return self->ents[idx].raw.velocity;
        if (f == EntVarsFieldId::PunchAngle)
            return self->ents[idx].raw.punchAngle;
        return {};
    }
    static void FastSetV(void* ctx, int idx, int serial, EntVarsFieldId f, const Vec3Value& v) noexcept {
        auto* self = static_cast<Stage7MockHost*>(ctx);
        if (idx < 0 || idx >= 8 || !self->ents[idx].live || self->ents[idx].serial != serial)
            return;
        if (f == EntVarsFieldId::Origin)
            self->ents[idx].raw.origin = v;
        else if (f == EntVarsFieldId::Angles)
            self->ents[idx].raw.angles = v;
        else if (f == EntVarsFieldId::VAngle)
            self->ents[idx].raw.vAngle = v;
        else if (f == EntVarsFieldId::Velocity)
            self->ents[idx].raw.velocity = v;
        else if (f == EntVarsFieldId::PunchAngle)
            self->ents[idx].raw.punchAngle = v;
    }

    FastEntVarsOps fastOps{&FastGetF, &FastSetF, &FastGetI, &FastSetI, &FastGetV, &FastSetV, this};

    const FastEntVarsOps* GetFastEntVarsOps() const noexcept override {
        return useFastOps ? &fastOps : nullptr;
    }

    bool GetRawEntVarsBinding(int idx, RawEntVarsBinding& out) const noexcept override {
        if (!useFastOps || idx < 0 || idx >= 8 || !ents[idx].live) {
            return false;
        }
        auto* self = const_cast<Stage7MockHost*>(this);
        self->ents[idx].freeFlag = self->ents[idx].live ? 0 : 1;
        out.rawPtr = &self->ents[idx].raw;
        out.liveFreePtr = &self->ents[idx].freeFlag;
        out.liveSerialPtr = &self->ents[idx].serial;
        out.cachedSerial = self->ents[idx].serial;
        return true;
    }

    const EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept override {
        if (!useFastOps) {
            return nullptr;
        }
        static const EntVarsLayoutDesc kDesc = []() {
            EntVarsLayoutDesc d;
            ScriptEntVars::FillIntrinsicLayout(d);
            using K = EntVarsIntrinsicKind;
            d.fields = {
                {"health", K::Float, offsetof(MockRawEntVars, health)},
                {"yaw_speed", K::Float, offsetof(MockRawEntVars, yawSpeed)},
                {"nextthink", K::Float, offsetof(MockRawEntVars, nextThink)},
                {"flags", K::Int, offsetof(MockRawEntVars, flags)},
                {"body", K::Int, offsetof(MockRawEntVars, body)},
                {"effects", K::Int, offsetof(MockRawEntVars, effects)},
                {"weapons", K::Int, offsetof(MockRawEntVars, weapons)},
                {"spawnflags", K::Int, offsetof(MockRawEntVars, spawnflags)},
                {"origin", K::Vec, offsetof(MockRawEntVars, origin)},
                {"angles", K::Vec, offsetof(MockRawEntVars, angles)},
                {"v_angle", K::Vec, offsetof(MockRawEntVars, vAngle)},
                {"velocity", K::Vec, offsetof(MockRawEntVars, velocity)},
                {"punchangle", K::Vec, offsetof(MockRawEntVars, punchAngle)},
            };
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[host_err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return gameDir;
    }
    std::string GetGeneratedScriptsDir() const override {
        return genDir;
    }
    std::string GetMapName() const override {
        return "c1a3a";
    }
    float GetTime() const noexcept override {
        return time;
    }
    int GetMaxEntities() const noexcept override {
        return 8;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
    }
    int GetJitMode() const noexcept override {
        return jitMode;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && idx < 8 && ents[idx].live;
    }
    int GetEdictSerial(int idx) const noexcept override {
        return (idx >= 0 && idx < 8) ? ents[idx].serial : 0;
    }
    std::string GetEntityClassname(int idx) const override {
        return IsEdictSlotLive(idx) ? ents[idx].classname : "";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].raw.origin : Vec3Value{};
    }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].raw.health : 0.0f;
    }
    bool SetEntityHealth(int idx, float h) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        ents[idx].raw.health = h;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int) noexcept override {
        return false;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}

    float GetEntVarsFloat(int idx, EntVarsFieldId f) const noexcept override {
        return FastGetF(const_cast<Stage7MockHost*>(this), idx, GetEdictSerial(idx), f);
    }
    bool SetEntVarsFloat(int idx, EntVarsFieldId f, float v) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        FastSetF(this, idx, GetEdictSerial(idx), f, v);
        return true;
    }
    int GetEntVarsInt(int idx, EntVarsFieldId f) const noexcept override {
        return FastGetI(const_cast<Stage7MockHost*>(this), idx, GetEdictSerial(idx), f);
    }
    bool SetEntVarsInt(int idx, EntVarsFieldId f, int v) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        FastSetI(this, idx, GetEdictSerial(idx), f, v);
        return true;
    }
    Vec3Value GetEntVarsVec(int idx, EntVarsFieldId f) const noexcept override {
        return FastGetV(const_cast<Stage7MockHost*>(this), idx, GetEdictSerial(idx), f);
    }
    bool SetEntVarsVec(int idx, EntVarsFieldId f, const Vec3Value& v) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        FastSetV(this, idx, GetEdictSerial(idx), f, v);
        return true;
    }

    int PrecacheModel(const std::string&) override {
        return ++precacheModelCount;
    }
    int PrecacheSound(const std::string&) override {
        return ++precacheSoundCount;
    }
    std::uint32_t PrecacheEvent(int, const std::string&) override {
        return static_cast<std::uint32_t>(++precacheEventCount);
    }
    void PlaybackEvent(int, int, std::uint32_t, float, const Vec3Value&, const Vec3Value&, float, float, int, int, int,
                       int) override {
        ++playbackEventCount;
    }
    void EmitSound(int, int, const std::string&, float, float, int, int) override {
        ++emitSoundCount;
    }
    void ClearMultiDamage() noexcept override {
        ++clearMultiDmgCount;
    }
    void ApplyMultiDamage(int, int) noexcept override {
        ++applyMultiDmgCount;
    }
    void EntityTraceAttack(int, int, float dmg, const Vec3Value&, const TraceResultValue&, int bits) override {
        ++traceAttackCount;
        lastTraceAttackDmg = dmg;
        lastTraceAttackBits = bits;
    }
    void DecalGunshot(const TraceResultValue&, int) override {
        ++decalGunshotCount;
    }
    float TextureTypePlaySound(const TraceResultValue&, const Vec3Value&, const Vec3Value&, int) override {
        ++textureSoundCount;
        return 1.0f;
    }
    float GetWeaponTimeBase() const noexcept override {
        return weaponTimeBase;
    }
    bool IsMultiplayer() const noexcept override {
        return multiplayer;
    }
    bool IsEntityBSPModel(int) const noexcept override {
        return hitTargetIsBsp;
    }
    int GetEntityClassify(int) const noexcept override {
        return hitTargetClassify;
    }
    bool IsEntityAlive(int) const noexcept override {
        return hitTargetAlive;
    }
    bool CallBaseKeyValue(int, const std::string&, const std::string&) override {
        ++baseKeyValueCount;
        return false;
    }
    int CallBaseIRelationship(int, int) override {
        return 0;
    }
    void WeaponFallInit(int) override {
        ++fallInitCount;
    }
    int WeaponGetPlayer(int) const noexcept override {
        return 2;
    }
    bool WeaponDefaultDeploy(int, const std::string&, const std::string&, int, const std::string&, int, int) override {
        ++defaultDeployCount;
        return true;
    }
    void WeaponSendAnim(int, int anim, int, int) override {
        ++sendWeaponAnimCount;
        lastWeaponAnim = anim;
    }
    float WeaponGetNextAttackDelay(int, float delay) noexcept override {
        return weaponTimeBase + delay;
    }
    void PlayerSetAnimation(int, int) override {
        ++playerAnimCount;
    }
    Vec3Value PlayerGetGunPosition(int idx) const noexcept override {
        Vec3Value o = GetEntityOrigin(idx);
        o.z += 28.0f;
        return o;
    }
    void PlayerSetNextAttack(int, float delay) override {
        ++playerNextAttackCount;
        playerNextAttackVal = delay;
    }
    void PlayerSetWeaponVolume(int, int vol) override {
        ++playerWeaponVolCount;
        playerWeaponVolVal = vol;
    }
    void MakeVectors(const Vec3Value&) noexcept override {}
    Vec3Value GetGlobalVForward() const noexcept override {
        return {1.0f, 0.0f, 0.0f};
    }
    Vec3Value GetGlobalVRight() const noexcept override {
        return {0.0f, 1.0f, 0.0f};
    }
    Vec3Value GetGlobalVUp() const noexcept override {
        return {0.0f, 0.0f, 1.0f};
    }
    TraceResultValue TraceLine(const Vec3Value& start, const Vec3Value& end, int, int) const noexcept override {
        const_cast<Stage7MockHost*>(this)->traceLineCount++;
        TraceResultValue tr;
        if (traceHit) {
            tr.flFraction = traceHitFraction;
            tr.vecEndPos = {start.x + (end.x - start.x) * traceHitFraction,
                            start.y + (end.y - start.y) * traceHitFraction,
                            start.z + (end.z - start.z) * traceHitFraction};
            tr.hitEdictIndex = traceHitIndex;
        } else {
            tr.flFraction = 1.0f;
            tr.vecEndPos = end;
            tr.hitEdictIndex = -1;
        }
        return tr;
    }
    TraceResultValue TraceHull(const Vec3Value&, const Vec3Value& end, int, int, int) const noexcept override {
        const_cast<Stage7MockHost*>(this)->traceHullCount++;
        TraceResultValue tr;
        tr.flFraction = 1.0f;
        tr.vecEndPos = end;
        return tr;
    }
    ScriptSkillData skillData{};
    ScriptSkillData* GetSkillDataPtr() noexcept override {
        skillData.plrDmgCrowbar = 10.0f;
        skillData.hgruntHealth = 50.0f;
        skillData.hgruntDmgKick = 10.0f;
        skillData.hgruntShotgunPellets = 5.0f;
        skillData.hgruntGrenadeSpeed = 800.0f;
        skillData.healthkitCapacity = 15.0f;
        return &skillData;
    }
    float GetSkillFloat(const std::string& n) const noexcept override {
        if (n == "plrDmgCrowbar")
            return 10.0f;
        if (n == "hgruntHealth")
            return 50.0f;
        if (n == "hgruntDmgKick")
            return 10.0f;
        return 0.0f;
    }
};

std::filesystem::path MakeTempGameDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage7_" + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p / "scripts" / "entities");
    std::filesystem::create_directories(p / "scripts" / "weapons");
    std::filesystem::create_directories(p / "scripts" / "plugins");
    return p;
}

void WriteFile(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
}

void TestCleanBaseNamesAndNoBaseSuffix(const std::string& genDir) {
    const auto genBase = std::filesystem::path(genDir) / "hl_generated_base.as";
    std::ifstream f(genBase);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    Require(!text.empty(), "hl_generated_base.as readable");

    const char* forbidden[] = {
        "IRelationshipBase(",     "TraceAttackBase(",       "StartTaskBase(",        "RunTaskBase(",
        "HandleAnimEventBase(",   "SetActivityBase(",       "GetScheduleBase(",      "GetScheduleOfTypeBase(",
        "PrescheduleThinkBase(",  "GibMonsterBase(",        "FCanCheckAttacksBase(", "CheckMeleeAttack1Base(",
        "CheckRangeAttack1Base(", "CheckRangeAttack2Base(", "ISoundMaskBase(",       "SetYawSpeedBase(",
    };
    for (const char* sym : forbidden) {
        Require(text.find(sym) == std::string::npos, std::string("removed *Base symbol still present: ") + sym);
    }
    Require(text.find("shared class CBasePlayer ") != std::string::npos, "CBasePlayer emitted");
    Require(text.find("shared class CBasePlayerItem ") != std::string::npos, "CBasePlayerItem emitted");
    Require(text.find("shared class CBasePlayerWeapon ") != std::string::npos, "CBasePlayerWeapon emitted");
    Require(text.find("shared class CCrowbar ") != std::string::npos, "CCrowbar emitted");
    Require(text.find("bool KeyValue(") != std::string::npos, "bool KeyValue emitted");
}

void TestDuplicateScheduleRejected() {
    ScriptScheduleRegistry reg;
    std::string err;
    std::vector<ScriptTask> tasks = {{1, 0.0f}};
    reg.BeginStaging(1, 0);
    const int id1 = reg.RegisterSchedule(1, true, "DupSched", tasks, 0, 0, err);
    Require(id1 >= ScriptScheduleRegistry::kFirstScriptScheduleId, "first DupSched succeeds");
    const int id2 = reg.RegisterSchedule(1, true, "DupSched", tasks, 0, 0, err);
    Require(id2 < 0, "duplicate schedule in same staging module rejected");
    reg.CommitStaging(1, 0);
    const int id3 = reg.RegisterSchedule(1, false, "DupSched", tasks, 0, 0, err);
    Require(id3 < 0, "duplicate schedule in same active module rejected");
    reg.RemoveModule(1);
}

void TestFastEntVarsFailClosed(const std::string& genDir) {
    const auto tempDir = MakeTempGameDir("fastev");
    Stage7MockHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.useFastOps = true;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), "fastev init: " + err);

    const EntityHandle liveHandle = rt.MakeEntityHandle(3);
    auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, liveHandle);
    Require(ev != nullptr, "AcquireEntVars live");
    ev->SetFloat(EntVarsFieldId::Health, 42.5f);
    Require(std::fabs(host.ents[3].raw.health - 42.5f) < 1e-4f, "FastEntVarsOps write health");
    Require(std::fabs(ev->GetFloat(EntVarsFieldId::Health) - 42.5f) < 1e-4f, "FastEntVarsOps read health");

    EntityHandle badEpoch = liveHandle;
    badEpoch.SetMapEpoch(badEpoch.GetMapEpoch() + 1);
    auto* evEpoch = rt.GetDispatchRegistry().AcquireEntVars(&rt, badEpoch);
    evEpoch->SetFloat(EntVarsFieldId::Health, 999.0f);
    Require(std::fabs(host.ents[3].raw.health - 42.5f) < 1e-4f, "epoch mismatch blocked");
    Require(evEpoch->GetFloat(EntVarsFieldId::Health) == 0.0f, "epoch mismatch reads 0");

    EntityHandle badSerial = liveHandle;
    badSerial.serialNumber += 7;
    auto* evSerial = rt.GetDispatchRegistry().AcquireEntVars(&rt, badSerial);
    evSerial->SetFloat(EntVarsFieldId::Health, 888.0f);
    Require(std::fabs(host.ents[3].raw.health - 42.5f) < 1e-4f, "serial mismatch blocked");
    Require(evSerial->GetFloat(EntVarsFieldId::Health) == 0.0f, "serial mismatch reads 0");

    rt.OnEntityFreed(3);
    ev->SetFloat(EntVarsFieldId::Health, 777.0f);
    Require(std::fabs(host.ents[3].raw.health - 42.5f) < 1e-4f, "freed slot generation mismatch blocked");
    Require(ev->GetFloat(EntVarsFieldId::Health) == 0.0f, "freed slot reads 0");

    rt.GetDispatchRegistry().RecycleEntVars(ev);
    rt.GetDispatchRegistry().RecycleEntVars(evEpoch);
    rt.GetDispatchRegistry().RecycleEntVars(evSerial);
    Require(rt.Shutdown() == 0, "fastev shutdown refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

void TestGruntBoolKeyValueAndNemesis(const std::string& genDir, const std::string& modScriptsDir) {
    const auto tempDir = MakeTempGameDir("hgrunt7");
    const auto src = std::filesystem::path(modScriptsDir) / "entities" / "monster_human_grunt.as";
    std::filesystem::copy_file(src, tempDir / "scripts" / "entities" / "monster_human_grunt.as",
                               std::filesystem::copy_options::overwrite_existing);

    Stage7MockHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.jitMode = 1;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), "hgrunt7 init: " + err);
    Require(rt.LoadPlugin("entities/monster_human_grunt.as", err), "hgrunt7 load: " + err);

    const auto* entry = rt.GetEntityReplacements().Find("monster_human_grunt");
    Require(entry != nullptr && entry->vtable.Get(EntityVirtualSlot::KeyValue) != nullptr,
            "hgrunt7 KeyValue slot bound");
    asIScriptObject* obj = rt.CreateReplacedEntityInstance("monster_human_grunt", rt.MakeEntityHandle(4));
    Require(obj != nullptr, "hgrunt7 instance");

    std::string k1 = "weapons";
    std::string v1 = "5";
    bool handled1 = false;
    const auto kv1 = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::KeyValue), entry->moduleId, false,
        [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgObject(0, &k1);
            c.SetArgObject(1, &v1);
        },
        [&](asIScriptContext& c) { handled1 = c.GetReturnByte() != 0; });
    Require(kv1.status == ExecutionStatus::Ok && handled1 && host.baseKeyValueCount == 0,
            "KeyValue('weapons') returns true without base call");

    std::string k2 = "custom_unknown";
    std::string v2 = "1";
    bool handled2 = true;
    const auto kv2 = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::KeyValue), entry->moduleId, false,
        [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgObject(0, &k2);
            c.SetArgObject(1, &v2);
        },
        [&](asIScriptContext& c) { handled2 = c.GetReturnByte() != 0; });
    Require(kv2.status == ExecutionStatus::Ok && !handled2 && host.baseKeyValueCount == 0,
            "KeyValue(unknown) returns false without double-delegating to CBaseEntity::KeyValue");

    WriteFile(tempDir / "scripts" / "plugins" / "kv_base_check.as", R"(
#include "hl_generated_extern.as"
[ReplaceEntity("kv_probe")]
class KvProbe : CBaseEntity {
    bool TestBase(const string &in k, const string &in v) {
        return CBaseEntity::KeyValue(k, v);
    }
}
)");
    Require(rt.LoadPlugin("plugins/kv_base_check.as", err), "kv_base_check load: " + err);
    const auto* kvEntry = rt.GetEntityReplacements().Find("kv_probe");
    Require(kvEntry != nullptr, "kv_probe registered");
    asIScriptObject* kvObj = rt.CreateReplacedEntityInstance("kv_probe", rt.MakeEntityHandle(4));
    Require(kvObj != nullptr, "kv_probe instance created");
    asIScriptFunction* kvProbeFn =
        kvEntry->scriptType->GetMethodByDecl("bool TestBase(const string &in, const string &in)");
    Require(kvProbeFn != nullptr, "KvProbe::TestBase found");
    std::string bk = "unknown_base_key";
    std::string bv = "1";
    bool kvBaseRet = true;
    const auto kvbRes = rt.GetContextPool().ExecuteFunction(
        *kvProbeFn, kvEntry->moduleId, false,
        [&](asIScriptContext& c) {
            c.SetObject(kvObj);
            c.SetArgObject(0, &bk);
            c.SetArgObject(1, &bv);
        },
        [&](asIScriptContext& c) { kvBaseRet = c.GetReturnByte() != 0; });
    kvObj->Release();
    Require(kvbRes.status == ExecutionStatus::Ok && !kvBaseRet && host.baseKeyValueCount == 1,
            "CBaseEntity::KeyValue delegates once to host CallBaseKeyValue");

    EntityHandle alienH = rt.MakeEntityHandle(5);
    int rel = -1;
    const auto relRes = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::IRelationship), entry->moduleId, false,
        [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgObject(0, &alienH);
        },
        [&](asIScriptContext& c) { rel = static_cast<int>(c.GetReturnDWord()); });
    Require(relRes.status == ExecutionStatus::Ok && rel == 3, "hgrunt7 IRelationship alien grunt == R_NM(3)");

    obj->Release();
    Require(rt.Shutdown() == 0, "hgrunt7 shutdown refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

void TestCrowbar1to1(const std::string& genDir, const std::string& modScriptsDir) {
    const auto tempDir = MakeTempGameDir("crowbar");
    const auto src = std::filesystem::path(modScriptsDir) / "weapons" / "weapon_crowbar.as";
    Require(std::filesystem::is_regular_file(src), "weapon_crowbar.as exists");
    std::filesystem::copy_file(src, tempDir / "scripts" / "weapons" / "weapon_crowbar.as",
                               std::filesystem::copy_options::overwrite_existing);

    Stage7MockHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.jitMode = 1;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), "crowbar init: " + err);
    Require(rt.LoadPlugin("weapons/weapon_crowbar.as", err), "crowbar load: " + err);

    const auto* entry = rt.GetEntityReplacements().Find("weapon_crowbar");
    Require(entry != nullptr, "weapon_crowbar [ReplaceEntity] registered");
    asIScriptObject* obj = rt.CreateReplacedEntityInstance("weapon_crowbar", rt.MakeEntityHandle(1));
    Require(obj != nullptr, "ScriptedCrowbar instance created");

    auto callVoid = [&](EntityVirtualSlot s) {
        asIScriptFunction* fn = entry->vtable.Get(s);
        Require(fn != nullptr, "crowbar slot non-null");
        const auto r = rt.GetContextPool().ExecuteFunction(*fn, entry->moduleId, false,
                                                           [obj](asIScriptContext& c) { c.SetObject(obj); });
        Require(r.status == ExecutionStatus::Ok, "crowbar slot call succeeded");
    };

    callVoid(EntityVirtualSlot::Spawn);
    Require(host.precacheModelCount >= 3 && host.precacheSoundCount >= 6 && host.precacheEventCount == 1,
            "crowbar Spawn precaches assets and event");
    Require(host.fallInitCount == 1, "crowbar Spawn calls FallInit");

    ScriptItemInfo info;
    bool gotInfo = false;
    const auto gi = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::GetItemInfo), entry->moduleId, false,
        [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgObject(0, &info);
        },
        [&](asIScriptContext& c) { gotInfo = c.GetReturnByte() != 0; });
    Require(gi.status == ExecutionStatus::Ok && gotInfo, "crowbar GetItemInfo returned true");
    Require(info.pszName == "weapon_crowbar" && info.iId == 1 && info.iMaxClip == -1 && info.iSlot == 0 &&
                info.iPosition == 0 && info.iWeight == 0,
            "crowbar ItemInfo fields match Valve values");

    bool deployed = false;
    const auto dp = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::Deploy), entry->moduleId, false,
        [obj](asIScriptContext& c) { c.SetObject(obj); },
        [&](asIScriptContext& c) { deployed = c.GetReturnByte() != 0; });
    Require(dp.status == ExecutionStatus::Ok && deployed && host.defaultDeployCount == 1, "crowbar Deploy");

    const auto hol = rt.GetContextPool().ExecuteFunction(*entry->vtable.Get(EntityVirtualSlot::Holster),
                                                         entry->moduleId, false, [obj](asIScriptContext& c) {
                                                             c.SetObject(obj);
                                                             c.SetArgDWord(0, 0);
                                                         });
    Require(hol.status == ExecutionStatus::Ok && host.playerNextAttackCount == 1 && host.sendWeaponAnimCount == 1,
            "crowbar Holster");

    host.traceHit = false;
    callVoid(EntityVirtualSlot::PrimaryAttack);
    Require(host.playbackEventCount == 1 && host.playerAnimCount == 1, "crowbar miss playback + player anim");
    const int tracesAfterMiss = host.traceLineCount;
    callVoid(EntityVirtualSlot::Think);
    Require(host.traceLineCount > tracesAfterMiss, "crowbar miss Think runs SwingAgain");

    host.traceHit = true;
    host.traceHitFraction = 0.5f;
    host.traceHitIndex = 3;
    host.hitTargetClassify = 0;
    host.hitTargetIsBsp = true;
    callVoid(EntityVirtualSlot::PrimaryAttack);
    Require(host.clearMultiDmgCount == 1 && host.traceAttackCount == 1 && host.applyMultiDmgCount == 1 &&
                host.textureSoundCount == 1 && host.emitSoundCount >= 1 && host.playerWeaponVolCount >= 1,
            "crowbar wall hit pipeline");
    callVoid(EntityVirtualSlot::Think);
    Require(host.decalGunshotCount == 1, "crowbar hit Think calls DecalGunshot");

    obj->Release();
    Require(rt.Shutdown() == 0, "crowbar shutdown refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

void TestJit007AllocRecursionAndStackElision(const std::string& genDir) {
    const auto tempDir = MakeTempGameDir("jit007");
    WriteFile(tempDir / "scripts" / "plugins" / "jit007.as", R"(
class Node {
    int v;
    Node(int x) { v = x; }
}
void AllocRecurse(int n) {
    Node tmp(n);
    AllocRecurse(tmp.v + 1);
}
int Compute(int n) {
    int acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += (i * 3) ^ (i >> 1);
    }
    return acc;
}
)");

    Stage7MockHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.jitMode = 1;
    host.budgetMs = 200;
    host.budgetSteps = 4096;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), "jit007 init: " + err);
    Require(rt.LoadPlugin("plugins/jit007.as", err), "jit007 load: " + err);

    asIScriptModule* mod = nullptr;
    for (asUINT i = 0; i < rt.GetEngine().Ref().GetModuleCount(); ++i) {
        asIScriptModule* m = rt.GetEngine().Ref().GetModuleByIndex(i);
        if (m != nullptr && m->GetFunctionByName("AllocRecurse") != nullptr) {
            mod = m;
            break;
        }
    }
    Require(mod != nullptr, "jit007 module found");

    asIScriptFunction* compFn = mod->GetFunctionByDecl("int Compute(int)");
    Require(compFn != nullptr, "Compute found");
    int compVal = 0;
    const auto compRes = rt.GetContextPool().ExecuteFunction(
        *compFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); },
        [&](asIScriptContext& c) { compVal = static_cast<int>(c.GetReturnDWord()); });
    int expected = 0;
    for (int i = 0; i < 100; ++i) {
        expected += (i * 3) ^ (i >> 1);
    }
    Require(compRes.status == ExecutionStatus::Ok && compVal == expected, "JIT-007 stackElision Compute parity");

    asIScriptFunction* recFn = mod->GetFunctionByDecl("void AllocRecurse(int)");
    Require(recFn != nullptr, "AllocRecurse found");
    const auto recRes =
        rt.GetContextPool().ExecuteFunction(*recFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 0); });
    Require(recRes.status == ExecutionStatus::Timeout || recRes.status == ExecutionStatus::Exception,
            "JIT-007 asBC_ALLOC recursion terminated cleanly");

    Require(rt.Shutdown() == 0, "jit007 shutdown refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

const char* kBenchTickScript = R"(
int RunEntityTicks(const EHANDLE &in entH, int count) {
    entvars_t@ p = Server::GetEntVars(entH);
    if (p is null) return 0;
    int hits = 0;
    TraceResult tr;
    Vector target(256.0f, 128.0f, 32.0f);
    for (int i = 0; i < count; ++i) {
        Vector orig = p.origin;
        Vector ang = p.angles;
        float hp = p.health;
        Vector delta = target - orig;
        float dist = delta.Length();
        if (dist > 16.0f && hp > 0.0f) {
            UTIL_TraceLine(orig, target, DONT_IGNORE_MONSTERS, entH, tr);
            if (tr.flFraction >= 0.5f) {
                ++hits;
            }
        }
        ang.y = ang.y + 0.1f;
        p.angles = ang;
    }
    return hits;
}
)";

void RunBench(const std::string& genDir) {
    constexpr int kEntitiesPerIter = 1000;
    constexpr int kIters = 50;
    constexpr int kTotalTicks = kEntitiesPerIter * kIters;

    const auto tempDir = MakeTempGameDir("bench");
    WriteFile(tempDir / "scripts" / "plugins" / "bench_tick.as", kBenchTickScript);

    Stage7MockHost cppHost;
    cppHost.ents[3].raw.origin = {0.0f, 0.0f, 0.0f};
    cppHost.ents[3].raw.angles = {0.0f, 0.0f, 0.0f};
    cppHost.ents[3].raw.health = 80.0f;
    cppHost.traceHit = false;
    volatile int cppSink = 0;
    const auto cppStart = std::chrono::steady_clock::now();
    for (int iter = 0; iter < kIters; ++iter) {
        int hits = 0;
        const Vec3Value target{256.0f, 128.0f, 32.0f};
        for (int i = 0; i < kEntitiesPerIter; ++i) {
            const Vec3Value orig = cppHost.ents[3].raw.origin;
            Vec3Value ang = cppHost.ents[3].raw.angles;
            const float hp = cppHost.ents[3].raw.health;
            const float dx = target.x - orig.x;
            const float dy = target.y - orig.y;
            const float dz = target.z - orig.z;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 16.0f && hp > 0.0f) {
                const TraceResultValue tr = cppHost.TraceLine(orig, target, 0, 3);
                if (tr.flFraction >= 0.5f) {
                    ++hits;
                }
            }
            ang.y += 0.1f;
            cppHost.ents[3].raw.angles = ang;
        }
        cppSink += hits;
    }
    const auto cppEnd = std::chrono::steady_clock::now();
    const double cppNs = std::chrono::duration<double, std::nano>(cppEnd - cppStart).count();
    const double cppNsPerTick = cppNs / kTotalTicks;
    std::cout << "[bench] mode=cpp_native ns_per_tick=" << cppNsPerTick << " us_per_1000=" << cppNsPerTick
              << " ratio_vs_cpp=1.00 sink=" << cppSink << "\n";

    const char* labels[] = {"vm", "jit_safefast", "jit_maxperf"};
    for (int mode = 0; mode <= 2; ++mode) {
        const auto modeDir = MakeTempGameDir("bench_m" + std::to_string(mode));
        WriteFile(modeDir / "scripts" / "plugins" / "bench_tick.as", kBenchTickScript);

        Stage7MockHost host;
        host.gameDir = modeDir.string();
        host.genDir = genDir;
        host.jitMode = mode;
        host.budgetMs = 5000;
        host.budgetSteps = 100000000;
        host.useFastOps = true;
        host.traceHit = false;

        ScriptRuntime rt;
        rt.AttachHost(host);
        rt.OnWorldSpawnBegin();
        std::string err;
        Require(rt.EnsureInitialized(err), "bench init mode=" + std::to_string(mode) + ": " + err);
        Require(rt.LoadPlugin("plugins/bench_tick.as", err), "bench load: " + err);

        asIScriptModule* mod = nullptr;
        for (asUINT i = 0; i < rt.GetEngine().Ref().GetModuleCount(); ++i) {
            asIScriptModule* m = rt.GetEngine().Ref().GetModuleByIndex(i);
            if (m != nullptr && m->GetFunctionByName("RunEntityTicks") != nullptr) {
                mod = m;
                break;
            }
        }
        Require(mod != nullptr, "bench module found");
        asIScriptFunction* fn = mod->GetFunctionByDecl("int RunEntityTicks(const EHANDLE &in, int)");
        Require(fn != nullptr, "RunEntityTicks found");
        EntityHandle h = rt.MakeEntityHandle(3);

        int warm = 0;
        rt.GetContextPool().ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, &h);
                c.SetArgDWord(1, 100);
            },
            [&](asIScriptContext& c) { warm = static_cast<int>(c.GetReturnDWord()); });
        Require(warm == 100, "bench warmup parity");

        int totalHits = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int iter = 0; iter < kIters; ++iter) {
            int hits = 0;
            const auto r = rt.GetContextPool().ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, &h);
                    c.SetArgDWord(1, kEntitiesPerIter);
                },
                [&](asIScriptContext& c) { hits = static_cast<int>(c.GetReturnDWord()); });
            Require(r.status == ExecutionStatus::Ok && hits == kEntitiesPerIter, "bench tick ok");
            totalHits += hits;
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        const double nsPerTick = ns / kTotalTicks;
        const double ratio = cppNsPerTick > 0.0 ? (nsPerTick / cppNsPerTick) : 0.0;
        const JitStats jitStats = rt.GetJitManager().GetStats();
        std::cout << "[bench] mode=" << labels[mode] << " ns_per_tick=" << nsPerTick << " us_per_1000=" << nsPerTick
                  << " ratio_vs_cpp=" << ratio << " jit_funcs=" << jitStats.compiledFunctions << " hits=" << totalHits
                  << "\n";

        Require(rt.Shutdown() == 0, "bench shutdown refs=0");
        std::error_code rmEc;
        std::filesystem::remove_all(modeDir, rmEc);
    }

    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

} // namespace hl::scripting::tests::stage7_bench
using namespace hl::scripting::tests::stage7_bench;

int main(int argc, char** argv) {
    Require(argc >= 3, "usage: stage7_weapon_perf_tests <gen_scripts_dir> <mod_scripts_dir> [--bench] "
                       "[--dump-bench-script <path>]");
    const std::string genDir = argv[1];
    const std::string modScriptsDir = argv[2];
    bool bench = false;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--bench") == 0) {
            bench = true;
        } else if (std::strcmp(argv[i], "--dump-bench-script") == 0 && i + 1 < argc) {
            WriteFile(argv[++i], kBenchTickScript);
            return 0;
        }
    }

    TestCleanBaseNamesAndNoBaseSuffix(genDir);
    TestDuplicateScheduleRejected();
    TestFastEntVarsFailClosed(genDir);
    TestGruntBoolKeyValueAndNemesis(genDir, modScriptsDir);
    TestCrowbar1to1(genDir, modScriptsDir);
    TestJit007AllocRecursionAndStackElision(genDir);

    if (bench) {
        RunBench(genDir);
    }

    std::cout << "[stage7_weapon_perf_tests] PASS\n";
    return 0;
}

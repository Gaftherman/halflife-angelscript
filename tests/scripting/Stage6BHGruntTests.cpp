#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "as_hooks_gen.h"
#include "scripting/core/HookTable.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptAiBindings.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting::tests::stage6b_hgrunt {

using namespace hl::scripting;

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[stage6b_hgrunt_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

class MockGruntHost : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    float time = 10.0f;
    int budgetMs = 50;
    std::uint64_t budgetSteps = 250000;
    int jitMode = 1;
    int ricochetCount = 0;
    int emitSoundCount = 0;
    int fireBulletsCount = 0;
    int dropItemCount = 0;
    int monsterInitCount = 0;
    int taskCompleteCount = 0;
    int taskFailCount = 0;
    int squadCountVal = 3;
    bool inSquadVal = true;
    int conditions = 0;
    int memory = 0;
    float health = 50.0f;
    int weapons = 3;
    int spawnflags = 0;
    float yawSpeed = 0.0f;
    int body = 0;
    int effects = 0;
    Vec3Value origin{0.0f, 0.0f, 0.0f};
    Vec3Value enemyLkp{300.0f, 0.0f, 0.0f};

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
        return 64;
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
        return idx >= 1 && idx <= 4;
    }
    int GetEdictSerial(int) const noexcept override {
        return 1;
    }
    std::string GetEntityClassname(int idx) const override {
        return idx == 1 ? "monster_human_grunt" : "player";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return origin;
    }
    float GetEntityHealth(int) const noexcept override {
        return health;
    }
    bool SetEntityHealth(int, float h) noexcept override {
        health = h;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return 3;
    }
    bool RemoveEntity(int) noexcept override {
        return true;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return 1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}

    int GetEntVarsInt(int, EntVarsFieldId f) const noexcept override {
        if (f == EntVarsFieldId::Weapons)
            return weapons;
        if (f == EntVarsFieldId::SpawnFlags)
            return spawnflags;
        if (f == EntVarsFieldId::Body)
            return body;
        if (f == EntVarsFieldId::Effects)
            return effects;
        return 0;
    }
    bool SetEntVarsInt(int, EntVarsFieldId f, int v) noexcept override {
        if (f == EntVarsFieldId::Weapons)
            weapons = v;
        if (f == EntVarsFieldId::SpawnFlags)
            spawnflags = v;
        if (f == EntVarsFieldId::Body)
            body = v;
        if (f == EntVarsFieldId::Effects)
            effects = v;
        return true;
    }
    float GetEntVarsFloat(int, EntVarsFieldId f) const noexcept override {
        if (f == EntVarsFieldId::Health)
            return health;
        if (f == EntVarsFieldId::YawSpeed)
            return yawSpeed;
        return 0.0f;
    }
    bool SetEntVarsFloat(int, EntVarsFieldId f, float v) noexcept override {
        if (f == EntVarsFieldId::Health)
            health = v;
        if (f == EntVarsFieldId::YawSpeed)
            yawSpeed = v;
        return true;
    }
    Vec3Value GetEntVarsVec(int, EntVarsFieldId) const noexcept override {
        return origin;
    }
    bool SetEntVarsVec(int, EntVarsFieldId f, const Vec3Value& v) noexcept override {
        if (f == EntVarsFieldId::Origin)
            origin = v;
        return true;
    }

    void EmitSound(int, int, const std::string&, float, float, int, int) override {
        ++emitSoundCount;
    }
    void Ricochet(const Vec3Value&, float) noexcept override {
        ++ricochetCount;
    }
    int DropItem(int, const std::string&, const Vec3Value&, const Vec3Value&) override {
        ++dropItemCount;
        return 4;
    }
    void EntityFireBullets(int, std::uint32_t, const Vec3Value&, const Vec3Value&, const Vec3Value&, float, int, int,
                           int, int) override {
        ++fireBulletsCount;
    }
    TraceResultValue TraceLine(const Vec3Value&, const Vec3Value& end, int, int) const noexcept override {
        TraceResultValue tr;
        tr.flFraction = 1.0f;
        tr.vecEndPos = end;
        tr.hitEdictIndex = 2;
        return tr;
    }
    Vec3Value VecCheckToss(int, const Vec3Value&, const Vec3Value&, float) const noexcept override {
        return {200.0f, 0.0f, 150.0f};
    }
    void MonsterInit(int) override {
        ++monsterInitCount;
    }
    bool MonsterHasConditions(int, int c) const noexcept override {
        return (conditions & c) != 0;
    }
    void MonsterSetConditions(int, int c) noexcept override {
        conditions |= c;
    }
    void MonsterClearConditions(int, int c) noexcept override {
        conditions &= ~c;
    }
    bool MonsterHasMemory(int, int m) const noexcept override {
        return (memory & m) != 0;
    }
    void MonsterRemember(int, int m) noexcept override {
        memory |= m;
    }
    void MonsterForget(int, int m) noexcept override {
        memory &= ~m;
    }
    void MonsterTaskComplete(int) noexcept override {
        ++taskCompleteCount;
    }
    void MonsterTaskFail(int) noexcept override {
        ++taskFailCount;
    }
    bool MonsterHasEnemy(int) const noexcept override {
        return true;
    }
    int MonsterGetEnemy(int) const noexcept override {
        return 2;
    }
    Vec3Value MonsterGetEnemyLKP(int) const noexcept override {
        return enemyLkp;
    }
    bool SquadInSquad(int) const noexcept override {
        return inSquadVal;
    }
    int SquadCount(int) const noexcept override {
        return squadCountVal;
    }
    bool SquadNoFriendlyFire(int) noexcept override {
        return true;
    }
    bool SquadOccupySlot(int, int) noexcept override {
        return true;
    }
    ScriptSkillData skillData{};
    ScriptSkillData* GetSkillDataPtr() noexcept override {
        skillData.hgruntHealth = 50.0f;
        skillData.hgruntDmgKick = 10.0f;
        skillData.hgruntShotgunPellets = 5.0f;
        skillData.hgruntGrenadeSpeed = 800.0f;
        return &skillData;
    }
    float GetSkillFloat(const std::string& n) const noexcept override {
        if (n == "hgruntHealth")
            return 50.0f;
        if (n == "hgruntDmgKick")
            return 10.0f;
        if (n == "hgruntShotgunPellets")
            return 5.0f;
        if (n == "hgruntGrenadeSpeed")
            return 800.0f;
        return 0.0f;
    }
};

std::filesystem::path MakeTempGameDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage6b_" + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p / "scripts" / "plugins");
    std::filesystem::create_directories(p / "scripts" / "entities");
    return p;
}

void WriteFile(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
}

void TestScheduleRegistryAndUnload() {
    ScriptScheduleRegistry reg;
    std::uint64_t notifiedModule = 999;
    reg.SetUnloadCallback([&](std::uint64_t mid) { notifiedModule = mid; });

    std::string err;
    reg.BeginStaging(1, 0);
    std::vector<ScriptTask> tasks = {{1, 0.0f}, {2, 1.5f}};
    const int stagedId = reg.RegisterSchedule(1, true, "StagedRollBack", tasks, 7, 3, err);
    Require(stagedId >= ScriptScheduleRegistry::kFirstScriptScheduleId, "staged schedule id");
    Require(reg.ResolveSchedule(stagedId) == nullptr, "staged schedule hidden before commit");
    reg.AbortStaging(1);
    Require(reg.GetCount() == 0, "abort staging clears schedule");

    reg.BeginStaging(2, 0);
    const int liveId = reg.RegisterSchedule(2, true, "LiveSched", tasks, 5, 1, err);
    reg.CommitStaging(2, 0);
    const ScriptSchedule* resolved = reg.ResolveSchedule(liveId);
    Require(resolved != nullptr && resolved->cTasks == 2 && resolved->iInterruptMask == 5, "resolved schedule valid");
    Require(reg.OwnsSchedulePointer(resolved, 2), "owns schedule pointer for module 2");
    Require(!reg.OwnsSchedulePointer(resolved, 3), "does not own for module 3");
    Require(reg.OwnsAnySchedulePointer(resolved), "owns any schedule pointer");

    reg.RemoveModule(2);
    Require(notifiedModule == 2, "unload callback invoked before freeing");
    Require(reg.ResolveSchedule(liveId) == nullptr, "removed schedule resolved null");
}

void TestMultiHookDispatchSlots() {
    HookTable::ResetAll();
    ScriptDispatchRegistry disp;
    disp.SetTargetHookSlot("HookA::Foo", 10);
    disp.SetTargetHookSlot("HookB::Bar", 11);
    Require(!HookTable::IsActive(10) && !HookTable::IsActive(11), "slots initially inactive");
    disp.ClearAll();
}

void TestJit006MutualRecursionAndStepBudget(const std::string& genDir) {
    const auto tempDir = MakeTempGameDir("jit006");
    WriteFile(tempDir / "scripts" / "plugins" / "jit006.as", R"(
int Ping(int n) {
    return Pong(n + 1);
}
int Pong(int n) {
    return Ping(n + 1);
}
uint TightLoop(uint n) {
    uint s = 0;
    for (uint i = 0; i < n; ++i) {
        s = (s + (i & 255)) ^ (i >> 2);
    }
    return s;
}
void RunRecursion() {
    Ping(0);
}
void RunLongLoop() {
    TightLoop(200000);
}
)");

    MockGruntHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.jitMode = 1;
    host.budgetMs = 2000;
    host.budgetSteps = 50000;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), ("jit006 init: " + err).c_str());
    Require(rt.LoadPlugin("plugins/jit006.as", err), ("jit006 load: " + err).c_str());
    asIScriptModule* mod = nullptr;
    for (asUINT i = 0; i < rt.GetEngine().Ref().GetModuleCount(); ++i) {
        asIScriptModule* m = rt.GetEngine().Ref().GetModuleByIndex(i);
        if (m != nullptr && m->GetFunctionByName("RunLongLoop") != nullptr) {
            mod = m;
            break;
        }
    }
    Require(mod != nullptr, "jit006 module exists");

    asIScriptFunction* loopFn = mod->GetFunctionByDecl("void RunLongLoop()");
    Require(loopFn != nullptr, "RunLongLoop exists");
    ExecutionResult loopRes;
    for (int i = 0; i < 4; ++i) {
        loopRes = rt.GetContextPool().ExecuteFunction(*loopFn, 1, false);
    }
    if (ScriptJitManager::HasNativeJitBackend()) {
        Require(
            loopRes.status == ExecutionStatus::Timeout,
            ("JIT-006 exact budgetSteps aborts TightLoop (status=" + std::to_string(static_cast<int>(loopRes.status)) +
             " stepsUsed=" + std::to_string(loopRes.stepsUsed) + " diag=" + loopRes.diagnostic + ")")
                .c_str());
        Require(loopRes.stepsUsed >= 50000,
                ("JIT-006 stepsUsed weighted >= 50000, got " + std::to_string(loopRes.stepsUsed)).c_str());
    }

    host.budgetSteps = 4096;
    host.budgetMs = 200;
    rt.GetContextPool().UpdateBudget(host.budgetMs, host.budgetSteps);
    asIScriptFunction* recFn = mod->GetFunctionByDecl("void RunRecursion()");
    Require(recFn != nullptr, "RunRecursion exists");
    const auto recRes = rt.GetContextPool().ExecuteFunction(*recFn, 1, false);
    Require(recRes.status == ExecutionStatus::Timeout || recRes.status == ExecutionStatus::Exception,
            ("JIT-006 mutual recursion terminates cleanly without hanging (status=" +
             std::to_string(static_cast<int>(recRes.status)) + " stepsUsed=" + std::to_string(recRes.stepsUsed) + ")")
                .c_str());

    const int refs = rt.Shutdown();
    Require(refs == 0, "jit006 clean shutdown remaining_refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

void TestHumanGrunt1to1AndVTable(const std::string& genDir, const std::string& modScriptsDir) {
    const auto genBase = std::filesystem::path(genDir) / "hl_generated_base.as";
    std::ifstream bf(genBase);
    std::string baseText((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
    Require(baseText.find("ACT_IDLE") != std::string::npos, "AST enum ACT_IDLE emitted");
    Require(baseText.find("SCHED_TAKE_COVER_FROM_ENEMY") != std::string::npos, "AST enum SCHED_* emitted");
    Require(baseText.find("TASK_STOP_MOVING") != std::string::npos, "AST enum TASK_* emitted");
    Require(baseText.find("bits_SLOT_HGRUNT_ENGAGE1") != std::string::npos, "hl1_constants bits_SLOT_* emitted");

    const auto tempDir = MakeTempGameDir("hgrunt");
    const auto gruntSrc = std::filesystem::path(modScriptsDir) / "entities" / "monster_human_grunt.as";
    Require(std::filesystem::is_regular_file(gruntSrc), "monster_human_grunt.as exists");
    std::filesystem::copy_file(gruntSrc, tempDir / "scripts" / "entities" / "monster_human_grunt.as",
                               std::filesystem::copy_options::overwrite_existing);

    MockGruntHost host;
    host.gameDir = tempDir.string();
    host.genDir = genDir;
    host.jitMode = 1;

    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    std::string err;
    Require(rt.EnsureInitialized(err), ("hgrunt init: " + err).c_str());
    Require(rt.LoadPlugin("entities/monster_human_grunt.as", err), ("hgrunt load: " + err).c_str());
    Require(rt.GetScheduleRegistry().GetCount() == 21, "monster_human_grunt registers 21 custom schedules");

    const EntityReplacementEntry* entry = rt.GetEntityReplacements().Find("monster_human_grunt");
    Require(entry != nullptr, "monster_human_grunt [ReplaceEntity] registered");
    Require(entry->vtable.Get(EntityVirtualSlot::Spawn) != nullptr, "vtable Spawn cached");
    Require(entry->vtable.Get(EntityVirtualSlot::Classify) != nullptr, "vtable Classify cached");
    Require(entry->vtable.Get(EntityVirtualSlot::TraceAttack) != nullptr, "vtable TraceAttack cached");
    Require(entry->vtable.Get(EntityVirtualSlot::GetSchedule) != nullptr, "vtable GetSchedule cached");

    const EntityHandle h = rt.MakeEntityHandle(1);
    asIScriptObject* obj = rt.CreateReplacedEntityInstance("monster_human_grunt", h);
    Require(obj != nullptr, "ScriptedHGrunt instance created");

    auto execVoid = [&](EntityVirtualSlot slot) {
        asIScriptFunction* fn = entry->vtable.Get(slot);
        Require(fn != nullptr, "slot fn non-null");
        const auto res = rt.GetContextPool().ExecuteFunction(*fn, entry->moduleId, false,
                                                             [obj](asIScriptContext& c) { c.SetObject(obj); });
        Require(res.status == ExecutionStatus::Ok, "virtual call succeeded");
    };

    execVoid(EntityVirtualSlot::Spawn);
    Require(host.monsterInitCount == 1, "Spawn called MonsterInit()");
    Require(host.emitSoundCount == 0, "Spawn did not spam sounds");

    int classifyOut = 0;
    const auto clsRes = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::Classify), entry->moduleId, false,
        [obj](asIScriptContext& c) { c.SetObject(obj); },
        [&classifyOut](asIScriptContext& c) { classifyOut = static_cast<int>(c.GetReturnDWord()); });
    Require(clsRes.status == ExecutionStatus::Ok && classifyOut == 4, "Classify == CLASS_HUMAN_MILITARY(4)");

    auto* atkEv = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(2));
    Vec3Value dir{1.0f, 0.0f, 0.0f};
    ScriptTraceResult tr;
    tr.iHitgroup = 2; // HITGROUP_CHEST
    tr.vecEndPos = {10.0f, 0.0f, 40.0f};
    const auto taRes = rt.GetContextPool().ExecuteFunction(*entry->vtable.Get(EntityVirtualSlot::TraceAttack),
                                                           entry->moduleId, false, [&](asIScriptContext& c) {
                                                               c.SetObject(obj);
                                                               c.SetArgObject(0, atkEv);
                                                               c.SetArgFloat(1, 10.0f);
                                                               c.SetArgObject(2, &dir);
                                                               c.SetArgObject(3, &tr);
                                                               c.SetArgDWord(4, 2u); // DMG_BULLET
                                                           });
    rt.GetDispatchRegistry().RecycleEntVars(atkEv);
    Require(taRes.status == ExecutionStatus::Ok && host.ricochetCount == 1, "chest TraceAttack triggers Ricochet");

    host.time = 12.0f;
    bool canRange2 = false;
    const auto r2Res = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::CheckRangeAttack2), entry->moduleId, false,
        [obj](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgFloat(0, 0.9f);
            c.SetArgFloat(1, 400.0f);
        },
        [&canRange2](asIScriptContext& c) { canRange2 = c.GetReturnByte() != 0; });
    Require(r2Res.status == ExecutionStatus::Ok && canRange2, "CheckRangeAttack2 grenade toss feasible");

    host.conditions = (1 << 10); // bits_COND_CAN_RANGE_ATTACK1
    int schedId = -1;
    const auto schRes = rt.GetContextPool().ExecuteFunction(
        *entry->vtable.Get(EntityVirtualSlot::GetSchedule), entry->moduleId, false,
        [obj](asIScriptContext& c) { c.SetObject(obj); },
        [&schedId](asIScriptContext& c) { schedId = static_cast<int>(c.GetReturnDWord()); });
    Require(schRes.status == ExecutionStatus::Ok && schedId >= ScriptScheduleRegistry::kFirstScriptScheduleId,
            "GetSchedule returns custom registered schedule ID");

    obj->Release();
    const int refs = rt.Shutdown();
    Require(refs == 0, "hgrunt clean shutdown remaining_refs=0");
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

} // namespace hl::scripting::tests::stage6b_hgrunt
using namespace hl::scripting::tests::stage6b_hgrunt;

int main(int argc, char** argv) {
    Require(argc >= 3, "usage: stage6b_hgrunt_tests <gen_scripts_dir> <mod_scripts_dir>");
    const std::string genDir = argv[1];
    const std::string modScriptsDir = argv[2];

    TestScheduleRegistryAndUnload();
    TestMultiHookDispatchSlots();
    TestJit006MutualRecursionAndStepBudget(genDir);
    TestHumanGrunt1to1AndVTable(genDir, modScriptsDir);

    std::cout << "[stage6b_hgrunt_tests] PASS\n";
    return 0;
}

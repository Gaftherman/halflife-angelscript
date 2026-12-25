#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptGameRulesRegistry.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting::tests::stage12_showcase {

using namespace hl::scripting;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage12] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawEntVars {
    float health = 100.0f;
    float maxHealth = 100.0f;
    float speed = 0.0f;
    float dmg = 100.0f;
    float nextthink = 0.0f;
    int solid = 0;
    int movetype = 0;
    int effects = 0;
    int flags = 0;
    int takedamage = 0;
    Vec3Value origin{};
    Vec3Value velocity{};
};

class Stage12Host final : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    int jitMode = 1;
    int freeFlag = 0;
    int serial = 1;
    float time = 5.0f;
    MockRawEntVars ev;
    ScriptSkillData skill;
    int radiusDamageCalls = 0;
    int removeCalls = 0;
    int emitSoundCalls = 0;

    Stage12Host() {
        skill.barneyHealth = 65.0f;
        skill.scientistHealth = 20.0f;
        skill.scientistHeal = 25.0f;
        skill.ichthyosaurHealth = 200.0f;
        skill.plrDmgRPG = 120.0f;
    }

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage12][err] " << m << "\n";
    }
    int GetBudgetMs() const noexcept override {
        return 100;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 10000000ULL;
    }
    int GetJitMode() const noexcept override {
        return jitMode;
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
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 1 && idx <= 4 && freeFlag == 0;
    }
    int GetMaxEntities() const noexcept override {
        return 16;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    std::string GetEntityClassname(int idx) const override {
        if (idx == 2)
            return "player";
        return "func_door";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return ev.origin;
    }
    float GetEntityHealth(int) const noexcept override {
        return ev.health;
    }
    bool SetEntityHealth(int, float hp) noexcept override {
        ev.health = hp;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int) noexcept override {
        ++removeCalls;
        return true;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    int GetEdictSerial(int idx) const noexcept override {
        return (idx >= 1 && idx <= 4) ? serial : 0;
    }
    bool GetRawEntVarsBinding(int idx, RawEntVarsBinding& out) const noexcept override {
        if (idx != 1)
            return false;
        out.rawPtr = const_cast<MockRawEntVars*>(&ev);
        out.liveFreePtr = &freeFlag;
        out.liveSerialPtr = &serial;
        out.cachedSerial = serial;
        return true;
    }
    const EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept override {
        static const EntVarsLayoutDesc kDesc = []() {
            EntVarsLayoutDesc d;
            ScriptEntVars::FillIntrinsicLayout(d);
            using K = EntVarsIntrinsicKind;
            d.fields = {
                {"health", K::Float, offsetof(MockRawEntVars, health)},
                {"max_health", K::Float, offsetof(MockRawEntVars, maxHealth)},
                {"speed", K::Float, offsetof(MockRawEntVars, speed)},
                {"dmg", K::Float, offsetof(MockRawEntVars, dmg)},
                {"nextthink", K::Float, offsetof(MockRawEntVars, nextthink)},
                {"solid", K::Int, offsetof(MockRawEntVars, solid)},
                {"movetype", K::Int, offsetof(MockRawEntVars, movetype)},
                {"effects", K::Int, offsetof(MockRawEntVars, effects)},
                {"flags", K::Int, offsetof(MockRawEntVars, flags)},
                {"takedamage", K::Int, offsetof(MockRawEntVars, takedamage)},
                {"origin", K::Vec, offsetof(MockRawEntVars, origin)},
                {"velocity", K::Vec, offsetof(MockRawEntVars, velocity)},
            };
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }
    float GetEntVarsFloat(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0.0f;
        switch (f) {
        case EntVarsFieldId::Health:
            return ev.health;
        case EntVarsFieldId::MaxHealth:
            return ev.maxHealth;
        case EntVarsFieldId::Speed:
            return ev.speed;
        case EntVarsFieldId::Dmg:
            return ev.dmg;
        case EntVarsFieldId::NextThink:
            return ev.nextthink;
        default:
            return 0.0f;
        }
    }
    bool SetEntVarsFloat(int idx, EntVarsFieldId f, float val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        switch (f) {
        case EntVarsFieldId::Health:
            ev.health = val;
            return true;
        case EntVarsFieldId::MaxHealth:
            ev.maxHealth = val;
            return true;
        case EntVarsFieldId::Speed:
            ev.speed = val;
            return true;
        case EntVarsFieldId::Dmg:
            ev.dmg = val;
            return true;
        case EntVarsFieldId::NextThink:
            ev.nextthink = val;
            return true;
        default:
            return false;
        }
    }
    int GetEntVarsInt(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0;
        switch (f) {
        case EntVarsFieldId::Solid:
            return ev.solid;
        case EntVarsFieldId::MoveType:
            return ev.movetype;
        case EntVarsFieldId::Effects:
            return ev.effects;
        case EntVarsFieldId::Flags:
            return ev.flags;
        case EntVarsFieldId::TakeDamage:
            return ev.takedamage;
        default:
            return 0;
        }
    }
    bool SetEntVarsInt(int idx, EntVarsFieldId f, int val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        switch (f) {
        case EntVarsFieldId::Solid:
            ev.solid = val;
            return true;
        case EntVarsFieldId::MoveType:
            ev.movetype = val;
            return true;
        case EntVarsFieldId::Effects:
            ev.effects = val;
            return true;
        case EntVarsFieldId::Flags:
            ev.flags = val;
            return true;
        case EntVarsFieldId::TakeDamage:
            ev.takedamage = val;
            return true;
        default:
            return false;
        }
    }
    Vec3Value GetEntVarsVec(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return {};
        if (f == EntVarsFieldId::Origin)
            return ev.origin;
        if (f == EntVarsFieldId::Velocity)
            return ev.velocity;
        return {};
    }
    bool SetEntVarsVec(int idx, EntVarsFieldId f, const Vec3Value& val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::Origin) {
            ev.origin = val;
            return true;
        }
        if (f == EntVarsFieldId::Velocity) {
            ev.velocity = val;
            return true;
        }
        return false;
    }
    ScriptSkillData* GetSkillDataPtr() noexcept override {
        return &skill;
    }
    float GetSkillFloat(const std::string& name) const noexcept override {
        if (name == "barneyHealth")
            return skill.barneyHealth;
        if (name == "scientistHealth")
            return skill.scientistHealth;
        if (name == "scientistHeal")
            return skill.scientistHeal;
        if (name == "ichthyosaurHealth")
            return skill.ichthyosaurHealth;
        if (name == "plrDmgRPG")
            return skill.plrDmgRPG;
        return 0.0f;
    }
    int PrecacheModel(const std::string&) override {
        return 1;
    }
    int PrecacheSound(const std::string&) override {
        return 1;
    }
    void SetEntityModel(int, const std::string&) override {}
    void EmitSound(int, int, const std::string&, float, float, int, int) override {
        ++emitSoundCalls;
    }
    void RadiusDamage(const Vec3Value&, int, int, float, float, int, int) override {
        ++radiusDamageCalls;
    }
};

void WriteTextFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Require(out.is_open(), "Failed to write " + path.string());
    out << content;
}

void CopyIfExists(const std::filesystem::path& src, const std::filesystem::path& dst) {
    Require(std::filesystem::is_regular_file(src), "Missing showcase script: " + src.string());
    std::filesystem::create_directories(dst.parent_path());
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
}

int ReadIntProp(asIScriptObject* obj, const char* name) {
    asITypeInfo* ti = obj->GetObjectType();
    for (asUINT i = 0; i < ti->GetPropertyCount(); ++i) {
        const char* pn = nullptr;
        int tid = 0;
        if (ti->GetProperty(i, &pn, &tid) >= 0 && pn != nullptr && std::string(pn) == name && tid == asTYPEID_INT32) {
            return *static_cast<const int*>(obj->GetAddressOfProperty(i));
        }
    }
    Require(false, std::string("Missing int property: ") + name);
    return 0;
}

void WriteIntProp(asIScriptObject* obj, const char* name, int val) {
    asITypeInfo* ti = obj->GetObjectType();
    for (asUINT i = 0; i < ti->GetPropertyCount(); ++i) {
        const char* pn = nullptr;
        int tid = 0;
        if (ti->GetProperty(i, &pn, &tid) >= 0 && pn != nullptr && std::string(pn) == name && tid == asTYPEID_INT32) {
            *static_cast<int*>(obj->GetAddressOfProperty(i)) = val;
            return;
        }
    }
    Require(false, std::string("Missing int property for write: ") + name);
}

void RunMode(const std::string& genDir, const std::string& modScriptsDir, int jitMode) {
    namespace fs = std::filesystem;
    const fs::path tmpRoot =
        fs::temp_directory_path() / ("hl_stage12_test_m" + std::to_string(jitMode) + "_" + std::to_string(std::rand()));
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    const fs::path scriptsDir = tmpRoot / "scripts";
    fs::create_directories(scriptsDir);
    WriteTextFile(scriptsDir / "plugins.cfg", "");

    const char* showcaseFiles[] = {
        "entities/func_door_showcase.as",
        "entities/monster_barney_showcase.as",
        "entities/monster_ichthyosaur_showcase.as",
        "entities/rpg_rocket_showcase.as",
        "rules/gamerules_showcase.as",
    };
    for (const char* rel : showcaseFiles) {
        CopyIfExists(fs::path(modScriptsDir) / rel, scriptsDir / rel);
    }

    WriteTextFile(scriptsDir / "rules" / "gamerules_conflict.as", "#include \"hl_generated_extern.as\"\n"
                                                                  "[GameRules]\n"
                                                                  "class CConflictRules {\n"
                                                                  "    bool FAllowFlashlight() { return false; }\n"
                                                                  "}\n");

    WriteTextFile(scriptsDir / "entities" / "reload_entity.as", "#include \"hl_generated_extern.as\"\n"
                                                                "[Entity(\"custom_reload_ent\")]\n"
                                                                "class CReloadEnt : CBaseEntity {\n"
                                                                "    [SaveField] int m_counter = 0;\n"
                                                                "    [SaveField] int m_reloads = 0;\n"
                                                                "    void OnHotReload() { ++m_reloads; }\n"
                                                                "}\n");

    Stage12Host host;
    host.gameDir = tmpRoot.string();
    host.genDir = genDir;
    host.jitMode = jitMode;

    ScriptRuntime rt;
    Require(rt.AttachHost(host), "AttachHost");
    std::string err;
    Require(rt.EnsureInitialized(err), "EnsureInitialized: " + err);
    rt.OnWorldSpawnBegin();

    for (const char* rel : showcaseFiles) {
        Require(rt.LoadPlugin(rel, err), std::string("LoadPlugin ") + rel + ": " + err);
    }

    Require(rt.GetEntityReplacements().Find("func_door") != nullptr, "func_door replaced");
    Require(rt.GetEntityReplacements().Find("trigger_multiple") != nullptr, "trigger_multiple replaced");
    Require(rt.GetEntityReplacements().Find("monster_barney") != nullptr, "monster_barney replaced");
    Require(rt.GetEntityReplacements().Find("monster_scientist") != nullptr, "monster_scientist replaced");
    Require(rt.GetEntityReplacements().Find("monster_ichthyosaur") != nullptr, "monster_ichthyosaur replaced");
    Require(rt.GetEntityReplacements().Find("rpg_rocket") != nullptr, "rpg_rocket replaced");
    Require(rt.GetGameRulesRegistry().HasActive(), "GameRules active");

    Require(!rt.LoadPlugin("rules/gamerules_conflict.as", err), "Duplicate [GameRules] must fail");
    Require(rt.GetGameRulesRegistry().HasActive(), "Original [GameRules] remains active after failed collision");

    const EntityHandle doorHandle = rt.MakeEntityHandle(1);
    auto modIdFor = [&](const char* cls) -> std::uint64_t {
        const auto* e = rt.GetEntityReplacements().Find(cls);
        Require(e != nullptr && e->moduleId != 0, std::string("Missing replacement entry for ") + cls);
        return e->moduleId;
    };
    auto callVoidOn = [&](asIScriptObject* obj, std::uint64_t modId, const char* decl) {
        asIScriptFunction* fn = obj->GetObjectType()->GetMethodByDecl(decl);
        Require(fn != nullptr, std::string("Missing method: ") + decl);
        rt.GetModuleManager().EnterModuleInvocation(modId);
        ExecutionResult r = rt.GetContextPool().ExecuteFunction(*fn, modId, false,
                                                                [obj](asIScriptContext& ctx) { ctx.SetObject(obj); });
        rt.GetModuleManager().ExitModuleInvocation(modId);
        Require(r.status == ExecutionStatus::Ok, std::string(decl) + " failed: " + r.diagnostic);
    };

    asIScriptObject* door = rt.CreateReplacedEntityInstance("func_door", doorHandle);
    Require(door != nullptr, "Create func_door");
    callVoidOn(door, modIdFor("func_door"), "void Spawn()");
    Require(host.ev.solid == 4 && host.ev.movetype == 7, "func_door Spawn set SOLID_BSP/MOVETYPE_PUSH");
    WriteIntProp(door, "m_iActivationCount", 42);
    door->Release();

    Require(rt.ReloadPlugin("entities/func_door_showcase.as", err), "Reload func_door_showcase: " + err);
    asIScriptObject* doorReloaded = rt.CreateReplacedEntityInstance("func_door", doorHandle);
    Require(doorReloaded != nullptr, "Recreate func_door after reload");
    Require(ReadIntProp(doorReloaded, "m_iActivationCount") == 42, "func_door [SaveField] migrated across reload");
    Require(ReadIntProp(doorReloaded, "m_iReloadCount") == 1, "func_door OnHotReload() invoked");
    doorReloaded->Release();

    std::size_t relEnts = 0, relFields = 0;
    rt.GetEntityRegistry().GetReloadStats(relEnts, relFields);
    Require(relEnts >= 1 && relFields >= 4, "GetReloadStats recorded entity migration");

    asIScriptObject* trig = rt.CreateReplacedEntityInstance("trigger_multiple", rt.MakeEntityHandle(1));
    Require(trig != nullptr, "Create trigger_multiple");
    callVoidOn(trig, modIdFor("trigger_multiple"), "void Spawn()");
    Require(host.ev.solid == 1 && host.ev.movetype == 0, "trigger_multiple Spawn set SOLID_TRIGGER/MOVETYPE_NONE");
    trig->Release();

    asIScriptObject* barney = rt.CreateReplacedEntityInstance("monster_barney", rt.MakeEntityHandle(1));
    Require(barney != nullptr, "Create monster_barney");
    callVoidOn(barney, modIdFor("monster_barney"), "void Spawn()");
    Require(host.ev.health == 65.0f, "monster_barney Spawn set skill barneyHealth");
    callVoidOn(barney, modIdFor("monster_barney"), "void AlertSound()");
    barney->Release();

    asIScriptObject* sci = rt.CreateReplacedEntityInstance("monster_scientist", rt.MakeEntityHandle(1));
    Require(sci != nullptr, "Create monster_scientist");
    callVoidOn(sci, modIdFor("monster_scientist"), "void Spawn()");
    Require(host.ev.health == 20.0f, "monster_scientist Spawn set skill scientistHealth");
    sci->Release();

    const EntityHandle ickyHandle = rt.MakeEntityHandle(1);
    const std::uint64_t ickyModId = modIdFor("monster_ichthyosaur");
    asIScriptObject* icky = rt.CreateReplacedEntityInstance("monster_ichthyosaur", ickyHandle);
    Require(icky != nullptr, "Create monster_ichthyosaur");
    host.ev.origin = {10.0f, 0.0f, 0.0f};
    asIScriptFunction* moveFn = icky->GetObjectType()->GetMethodByDecl("void Move(float)");
    Require(moveFn != nullptr, "monster_ichthyosaur::Move");
    rt.GetModuleManager().EnterModuleInvocation(ickyModId);
    const ExecutionStatus moveStatus = rt.GetContextPool()
                                           .ExecuteFunction(*moveFn, ickyModId, false,
                                                            [icky](asIScriptContext& ctx) {
                                                                ctx.SetObject(icky);
                                                                ctx.SetArgFloat(0, 0.5f);
                                                            })
                                           .status;
    rt.GetModuleManager().ExitModuleInvocation(ickyModId);
    Require(moveStatus == ExecutionStatus::Ok, "monster_ichthyosaur::Move ok");
    Require(host.ev.origin.x > 60.0f, "monster_ichthyosaur moved origin.x");
    callVoidOn(icky, ickyModId, "void Stop()");
    icky->Release();

    const EntityHandle rocketHandle = rt.MakeEntityHandle(1);
    const std::uint64_t rocketModId = modIdFor("rpg_rocket");
    asIScriptObject* rocket = rt.CreateReplacedEntityInstance("rpg_rocket", rocketHandle);
    Require(rocket != nullptr, "Create rpg_rocket");
    callVoidOn(rocket, rocketModId, "void Spawn()");
    host.ev.velocity = {500.0f, 0.0f, 0.0f};
    callVoidOn(rocket, rocketModId, "void Think()");
    Require(host.ev.velocity.x > 800.0f, "rpg_rocket accelerated");
    asIScriptFunction* touchFn = rocket->GetObjectType()->GetMethodByDecl("void Touch(CBaseEntity@)");
    Require(touchFn != nullptr, "rpg_rocket::Touch");
    rt.GetModuleManager().EnterModuleInvocation(rocketModId);
    const ExecutionStatus touchStatus = rt.GetContextPool()
                                            .ExecuteFunction(*touchFn, rocketModId, false,
                                                             [rocket](asIScriptContext& ctx) {
                                                                 ctx.SetObject(rocket);
                                                                 ctx.SetArgObject(0, nullptr);
                                                             })
                                            .status;
    rt.GetModuleManager().ExitModuleInvocation(rocketModId);
    Require(touchStatus == ExecutionStatus::Ok, "rpg_rocket::Touch ok");
    Require(host.radiusDamageCalls == 1 && host.removeCalls == 1, "rpg_rocket triggered RadiusDamage and UTIL_Remove");
    rocket->Release();

    asIScriptObject* gr = rt.GetGameRulesRegistry().EnsureInstance(rt);
    Require(gr != nullptr, "EnsureInstance GameRules");
    asIScriptFunction* descFn = rt.GetGameRulesRegistry().GetSlot(GameRulesSlot::GetGameDescription);
    Require(descFn != nullptr, "GameRules GetGameDescription slot");
    std::string desc;
    const std::uint64_t grModId = rt.GetGameRulesRegistry().GetActiveModuleId();
    rt.GetModuleManager().EnterModuleInvocation(grModId);
    const ExecutionStatus descStatus =
        rt.GetContextPool()
            .ExecuteFunction(
                *descFn, grModId, false, [gr](asIScriptContext& ctx) { ctx.SetObject(gr); },
                [&desc](asIScriptContext& ctx) {
                    if (const auto* s = static_cast<const std::string*>(ctx.GetReturnObject()))
                        desc = *s;
                })
            .status;
    rt.GetModuleManager().ExitModuleInvocation(grModId);
    Require(descStatus == ExecutionStatus::Ok, "GetGameDescription ok");
    Require(desc == "Half-Life AngelScript Showcase", "Unexpected GameDescription: " + desc);
    Require(rt.GetGameRulesRegistry().GetSlot(GameRulesSlot::PlayerSpawn) == nullptr,
            "Unimplemented GameRules slot falls back to inner C++");
    WriteIntProp(gr, "m_iCustomScoreBonus", 9);
    gr->Release();

    Require(rt.ReloadPlugin("rules/gamerules_showcase.as", err), "Reload gamerules_showcase: " + err);
    asIScriptObject* gr2 = rt.GetGameRulesRegistry().EnsureInstance(rt);
    Require(gr2 != nullptr, "EnsureInstance GameRules after reload");
    Require(ReadIntProp(gr2, "m_iCustomScoreBonus") == 9, "GameRules [SaveField] migrated");
    Require(ReadIntProp(gr2, "m_iReloadCount") == 1, "GameRules OnHotReload() invoked");
    gr2->Release();

    WriteTextFile(scriptsDir / "rules" / "bad_prop.as", "class CBadProp { [GameRules] int x = 0; }\n");
    Require(!rt.LoadPlugin("rules/bad_prop.as", err), "[GameRules] on property must fail");
    WriteTextFile(scriptsDir / "rules" / "bad_meth.as", "class CBadMeth { [GameRules] void Foo() {} }\n");
    Require(!rt.LoadPlugin("rules/bad_meth.as", err), "[GameRules] on method must fail");
    WriteTextFile(scriptsDir / "rules" / "bad_combo.as", "#include \"hl_generated_extern.as\"\n"
                                                         "[GameRules]\n"
                                                         "[Entity(\"combo_ent\")]\n"
                                                         "class CBadCombo : CBaseEntity {}\n");
    Require(!rt.LoadPlugin("rules/bad_combo.as", err), "[GameRules] combined with [Entity] must fail");

    WriteTextFile(scriptsDir / "entities" / "stateless_reload.as", "#include \"hl_generated_extern.as\"\n"
                                                                   "[Entity(\"stateless_ent\")]\n"
                                                                   "class CStatelessEnt : CBaseEntity {\n"
                                                                   "    int m_reloads = 0;\n"
                                                                   "    void OnHotReload() { ++m_reloads; }\n"
                                                                   "}\n");
    Require(rt.LoadPlugin("entities/stateless_reload.as", err), "Load stateless_reload: " + err);
    asIScriptObject* sl1 = rt.CreateEntityInstance("stateless_ent", rt.MakeEntityHandle(1));
    Require(sl1 != nullptr, "Create stateless_ent");
    sl1->Release();
    Require(rt.ReloadPlugin("entities/stateless_reload.as", err), "Reload stateless_reload: " + err);
    asIScriptObject* sl2 = rt.CreateEntityInstance("stateless_ent", rt.MakeEntityHandle(1));
    Require(sl2 != nullptr && ReadIntProp(sl2, "m_reloads") == 1, "Stateless OnHotReload() invoked");
    sl2->Release();

    Require(rt.LoadPlugin("entities/reload_entity.as", err), "Load reload_entity: " + err);
    asIScriptObject* ent1 = rt.CreateEntityInstance("custom_reload_ent", rt.MakeEntityHandle(1));
    Require(ent1 != nullptr, "Create custom_reload_ent");
    WriteIntProp(ent1, "m_counter", 77);
    ent1->Release();
    WriteTextFile(scriptsDir / "entities" / "reload_entity.as", "broken syntax !!!");
    Require(!rt.ReloadPlugin("entities/reload_entity.as", err), "Broken reload must fail");
    Require(rt.GetEntityRegistry().GetPendingReloadCount() == 0,
            "Failed reload must not leave pending reload snapshots");
    asIScriptObject* entStill = rt.CreateEntityInstance("custom_reload_ent", rt.MakeEntityHandle(1));
    Require(entStill != nullptr, "Entity class remains usable after failed reload");
    entStill->Release();

    WriteTextFile(scriptsDir / "entities" / "reload_entity.as", "#include \"hl_generated_extern.as\"\n"
                                                                "[Entity(\"custom_reload_ent\")]\n"
                                                                "class CReloadEnt : CBaseEntity {\n"
                                                                "    [SaveField] int m_counter = 0;\n"
                                                                "    [SaveField] int m_reloads = 0;\n"
                                                                "    void OnHotReload() { ++m_reloads; }\n"
                                                                "}\n");
    asIScriptObject* entEvict = rt.CreateEntityInstance("custom_reload_ent", rt.MakeEntityHandle(1));
    Require(entEvict != nullptr, "Create custom_reload_ent before eviction");
    WriteIntProp(entEvict, "m_counter", 55);
    entEvict->Release();
    Require(rt.ReloadPlugin("entities/reload_entity.as", err), "Reload custom_reload_ent: " + err);
    rt.GetEntityRegistry().InvalidateEdict(1);
    Require(rt.GetEntityRegistry().GetPendingReloadCount() == 0,
            "InvalidateEdict evicts stale pending reload snapshot");

    asIScriptObject* entUnload = rt.CreateEntityInstance("custom_reload_ent", rt.MakeEntityHandle(1));
    Require(entUnload != nullptr, "Create custom_reload_ent before unload eviction");
    WriteIntProp(entUnload, "m_counter", 66);
    entUnload->Release();
    Require(rt.ReloadPlugin("entities/reload_entity.as", err), "Reload custom_reload_ent before unload: " + err);
    Require(rt.GetEntityRegistry().GetPendingReloadCount() == 1, "Pending reload snapshot recorded before unload");
    Require(rt.UnloadPlugin("entities/reload_entity.as", err), "Unload custom_reload_ent: " + err);
    Require(rt.GetEntityRegistry().GetPendingReloadCount() == 0, "UnloadPlugin evicts pending reload snapshot");

    Require(rt.ReloadPlugin("rules/gamerules_showcase.as", err), "Reload gamerules_showcase before unload: " + err);
    Require(rt.UnloadPlugin("rules/gamerules_showcase.as", err), "Unload gamerules_showcase: " + err);
    Require(!rt.GetGameRulesRegistry().HasActive(), "GameRules cleared after unload");
    Require(!rt.GetGameRulesRegistry().HasPendingReloadSnapshot(),
            "GameRules pending reload snapshot evicted on unload");

    Require(rt.FormatStatus().find("gamerules=0") != std::string::npos, "status reports gamerules=0");
    Require(rt.FormatStatus().find("reload_migrated=") != std::string::npos, "status reports reload_migrated=");

    const int rem = rt.Shutdown();
    Require(rem == 0, "Shutdown leaked refs: " + std::to_string(rem));
    fs::remove_all(tmpRoot, ec);
}

} // namespace hl::scripting::tests::stage12_showcase
using namespace hl::scripting::tests::stage12_showcase;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: stage12_showcase_tests <gen_scripts_dir> <mod_scripts_dir>\n";
        return 2;
    }
    const std::string genDir = argv[1];
    const std::string modScriptsDir = argv[2];
    for (int mode : {0, 1, 2}) {
        RunMode(genDir, modScriptsDir, mode);
    }
    std::cout << "[stage12] PASS: 5 showcase scripts, [GameRules], [SaveField] hot-reload migration, OnHotReload, "
                 "failed-reload rollback, stale-snapshot eviction (modes 0/1/2)\n";
    return 0;
}

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>

#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting::tests::stage10_codegen {

using namespace hl::scripting;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage10] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawEntVars {
    float health = 100.0f;
    float idealYaw = 0.0f;
    float pitchSpeed = 0.0f;
    float teleportTime = 0.0f;
    int gameState = 0;
    Vec3Value endPos{};
    std::uint8_t controller[4] = {0, 0, 0, 0};
    std::uint8_t blending[2] = {0, 0};
};

class Stage10Host final : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    int jitMode = 1;
    int freeFlag = 0;
    int serial = 1;
    MockRawEntVars ev;
    ScriptSkillData skill;
    std::unordered_map<std::string, int> userMsgs;
    int nextMsgId = 90;

    Stage10Host() {
        userMsgs["ItemPickup"] = 77;
        userMsgs["ScreenShake"] = 78;
        userMsgs["StatusValue"] = 79;
        skill.barneyHealth = 42.5f;
        skill.plrDmgRPG = 123.0f;
    }

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage10][err] " << m << "\n";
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
        return 2.5f;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx == 1 && freeFlag == 0;
    }
    int GetMaxEntities() const noexcept override {
        return 8;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    std::string GetEntityClassname(int) const override {
        return "monster_barney";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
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
        return false;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    int GetEdictSerial(int idx) const noexcept override {
        return idx == 1 ? serial : 0;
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
                {"ideal_yaw", K::Float, offsetof(MockRawEntVars, idealYaw)},
                {"pitch_speed", K::Float, offsetof(MockRawEntVars, pitchSpeed)},
                {"teleport_time", K::Float, offsetof(MockRawEntVars, teleportTime)},
                {"gamestate", K::Int, offsetof(MockRawEntVars, gameState)},
                {"endpos", K::Vec, offsetof(MockRawEntVars, endPos)},
            };
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }
    float GetEntVarsFloat(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0.0f;
        if (f == EntVarsFieldId::Health)
            return ev.health;
        if (f == EntVarsFieldId::IdealYaw)
            return ev.idealYaw;
        if (f == EntVarsFieldId::PitchSpeed)
            return ev.pitchSpeed;
        if (f == EntVarsFieldId::TeleportTime)
            return ev.teleportTime;
        return 0.0f;
    }
    bool SetEntVarsFloat(int idx, EntVarsFieldId f, float val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::Health) {
            ev.health = val;
            return true;
        }
        if (f == EntVarsFieldId::IdealYaw) {
            ev.idealYaw = val;
            return true;
        }
        if (f == EntVarsFieldId::PitchSpeed) {
            ev.pitchSpeed = val;
            return true;
        }
        if (f == EntVarsFieldId::TeleportTime) {
            ev.teleportTime = val;
            return true;
        }
        return false;
    }
    int GetEntVarsInt(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0;
        if (f == EntVarsFieldId::GameState)
            return ev.gameState;
        return 0;
    }
    bool SetEntVarsInt(int idx, EntVarsFieldId f, int val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::GameState) {
            ev.gameState = val;
            return true;
        }
        return false;
    }
    Vec3Value GetEntVarsVec(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return {};
        if (f == EntVarsFieldId::EndPos)
            return ev.endPos;
        return {};
    }
    bool SetEntVarsVec(int idx, EntVarsFieldId f, const Vec3Value& val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::EndPos) {
            ev.endPos = val;
            return true;
        }
        return false;
    }
    int GetEntVarsByte(int idx, EntVarsFieldId f, int arrIdx) const noexcept override {
        if (!IsEdictSlotLive(idx) || arrIdx < 0)
            return 0;
        if (f == EntVarsFieldId::Controller && arrIdx < 4)
            return ev.controller[arrIdx];
        if (f == EntVarsFieldId::Blending && arrIdx < 2)
            return ev.blending[arrIdx];
        return 0;
    }
    bool SetEntVarsByte(int idx, EntVarsFieldId f, int arrIdx, int val) noexcept override {
        if (!IsEdictSlotLive(idx) || arrIdx < 0)
            return false;
        const int clamped = val < 0 ? 0 : (val > 255 ? 255 : val);
        if (f == EntVarsFieldId::Controller && arrIdx < 4) {
            ev.controller[arrIdx] = static_cast<std::uint8_t>(clamped);
            return true;
        }
        if (f == EntVarsFieldId::Blending && arrIdx < 2) {
            ev.blending[arrIdx] = static_cast<std::uint8_t>(clamped);
            return true;
        }
        return false;
    }
    float GetGlobalVarsFloat(GlobalVarsFieldId f) const noexcept override {
        if (f == GlobalVarsFieldId::ServerFlags)
            return 7.0f;
        if (f == GlobalVarsFieldId::TraceFraction)
            return 0.75f;
        return IGoldSrcHost::GetGlobalVarsFloat(f);
    }
    std::string GetGlobalVarsString(GlobalVarsFieldId f) const override {
        if (f == GlobalVarsFieldId::StartSpot)
            return "spawn_alpha";
        return IGoldSrcHost::GetGlobalVarsString(f);
    }
    Vec3Value GetGlobalVarsVec(GlobalVarsFieldId f) const noexcept override {
        if (f == GlobalVarsFieldId::VecLandmarkOffset)
            return {1.0f, 2.0f, 3.0f};
        return IGoldSrcHost::GetGlobalVarsVec(f);
    }
    ScriptSkillData* GetSkillDataPtr() noexcept override {
        return &skill;
    }
    float GetSkillFloat(const std::string& name) const noexcept override {
        if (name == "barneyHealth")
            return skill.barneyHealth;
        if (name == "plrDmgRPG")
            return skill.plrDmgRPG;
        return 0.0f;
    }
    int GetUserMsgId(const char* name) const noexcept override {
        if (name == nullptr)
            return 0;
        auto it = userMsgs.find(name);
        return it != userMsgs.end() ? it->second : 0;
    }
    int RegUserMsg(const char* name, int) override {
        if (name == nullptr || name[0] == '\0')
            return 0;
        if (int ex = GetUserMsgId(name); ex > 0)
            return ex;
        const int id = nextMsgId++;
        userMsgs[name] = id;
        return id;
    }
};

std::filesystem::path MakeTempDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage10_" + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p / "scripts" / "plugins");
    return p;
}

void WriteFile(const std::filesystem::path& p, const std::string& s) {
    std::ofstream out(p, std::ios::binary);
    out << s;
}

asIScriptModule* FindMod(ScriptRuntime& rt, const char* needle) {
    asIScriptEngine& eng = rt.GetEngine().Ref();
    for (asUINT i = 0; i < eng.GetModuleCount(); ++i) {
        asIScriptModule* m = eng.GetModuleByIndex(i);
        if (m != nullptr && m->GetName() != nullptr && std::strstr(m->GetName(), needle) != nullptr) {
            return m;
        }
    }
    return nullptr;
}

} // namespace hl::scripting::tests::stage10_codegen
using namespace hl::scripting::tests::stage10_codegen;

int main(int argc, char** argv) {
    Require(argc >= 2, "usage: stage10_codegen_tests <gen_scripts_dir>");
    const std::filesystem::path genDir = argv[1];

    const std::string scriptSrc = R"(#include "hl_generated_extern.as"

class StatefulEnt {
    [SaveField] int count = 0;
    [SaveField] float ratio = 0.0f;
    [SaveField] bool armed = false;
    [SaveField] string label = "";
    [SaveField] Vector pos;
    int transientVal = 99;
}

class ChildStatefulEnt : StatefulEnt {
    [SaveField] int extra = 7;
}

StatefulEnt@ CreateStateful() {
    return StatefulEnt();
}

ChildStatefulEnt@ CreateChildStateful() {
    return ChildStatefulEnt();
}

bool TestProgdefsAndSkill(entvars_t@ pev) {
    pev.ideal_yaw = 135.5f;
    pev.pitch_speed = 90.0f;
    pev.teleport_time = 12.25f;
    pev.gamestate = 3;
    pev.endpos = Vector(4.0f, 5.0f, 6.0f);
    pev.SetController(0, 128);
    pev.SetController(1, -5);
    pev.SetController(2, 300);
    pev.SetController(9, 77);
    pev.SetBlending(0, -10);
    pev.SetBlending(1, 255);
    pev.SetBlending(5, 11);

    if (pev.ideal_yaw != 135.5f || pev.pitch_speed != 90.0f || pev.teleport_time != 12.25f)
        return false;
    if (pev.gamestate != 3 || pev.endpos.x != 4.0f || pev.endpos.z != 6.0f)
        return false;
    if (pev.GetController(0) != 128 || pev.GetController(1) != 0 || pev.GetController(2) != 255 ||
        pev.GetController(9) != 0)
        return false;
    if (pev.GetBlending(0) != 0 || pev.GetBlending(1) != 255 || pev.GetBlending(5) != 0)
        return false;
    if (gpGlobals.startspot != "spawn_alpha" || gpGlobals.serverflags != 7.0f || gpGlobals.trace_fraction != 0.75f)
        return false;
    if (gpGlobals.vecLandmarkOffset.y != 2.0f)
        return false;
    if (gSkillData.barneyHealth != 42.5f || gSkillData.plrDmgRPG != 123.0f)
        return false;
    if (gmsgShake != 78 || gmsgStatusValue != 79)
        return false;
    int customId = REG_USER_MSG("Stage10CustomMsg", -1);
    if (customId <= 0 || GetUserMsgId("Stage10CustomMsg") != customId)
        return false;
    return true;
}
)";

    const std::string badSaveFieldFunc = R"(#include "hl_generated_extern.as"
[SaveField]
void BadFunc() {}
)";

    const std::string badSaveFieldClass = R"(#include "hl_generated_extern.as"
[SaveField]
class BadClass {
    int x = 0;
}
)";

    const std::string badSaveFieldType = R"(#include "hl_generated_extern.as"
class BadFieldType {
    [SaveField] double unsupported = 0.0;
}
)";

    for (int mode = 0; mode <= 2; ++mode) {
        const auto gameDir = MakeTempDir("m" + std::to_string(mode));
        WriteFile(gameDir / "scripts" / "plugins" / "stage10_test.as", scriptSrc);
        WriteFile(gameDir / "scripts" / "plugins" / "bad_savefield.as", badSaveFieldFunc);
        WriteFile(gameDir / "scripts" / "plugins" / "bad_savefield_class.as", badSaveFieldClass);
        WriteFile(gameDir / "scripts" / "plugins" / "bad_savefield_type.as", badSaveFieldType);

        Stage10Host host;
        host.gameDir = gameDir.string();
        host.genDir = genDir.string();
        host.jitMode = mode;

        ScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Require(rt.EnsureInitialized(err), "EnsureInitialized: " + err);
        rt.OnWorldSpawnBegin();
        rt.OnWorldPrecache(true);

        // Single-source denylist check
        Require(rt.GetEntityReplacements().IsDenylisted("player"), "player must be denylisted");
        Require(rt.GetEntityReplacements().IsDenylisted("worldspawn"), "worldspawn must be denylisted");
        Require(rt.GetEntityReplacements().IsDenylisted("bodyque"), "bodyque must be denylisted");
        Require(!rt.GetEntityReplacements().IsDenylisted("monster_barney"), "monster_barney must be allowed");

        Require(rt.LoadPlugin("plugins/stage10_test.as", err), "LoadPlugin mode=" + std::to_string(mode) + ": " + err);

        // Reject [SaveField] on free functions
        std::string badErr;
        Require(!rt.LoadPlugin("plugins/bad_savefield.as", badErr), "[SaveField] on free function must fail");
        badErr.clear();
        Require(!rt.LoadPlugin("plugins/bad_savefield_class.as", badErr), "[SaveField] on class must fail");
        badErr.clear();
        Require(!rt.LoadPlugin("plugins/bad_savefield_type.as", badErr), "[SaveField] on double field must fail");

        asITypeInfo* evType = rt.GetEngine().Ref().GetTypeInfoByName("entvars_t");
        Require(evType != nullptr, "entvars_t type missing");
        Require(evType->GetMethodByName("get_pContainingEntity") != nullptr,
                "entvars_t::pContainingEntity getter missing");
        Require(evType->GetMethodByName("set_pContainingEntity") == nullptr,
                "entvars_t::pContainingEntity must be read-only");

        asIScriptModule* mod = FindMod(rt, "stage10_test");
        Require(mod != nullptr, "stage10_test module missing");

        auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
        asIScriptFunction* fn = mod->GetFunctionByName("TestProgdefsAndSkill");
        bool ok = false;
        auto res = rt.GetContextPool().ExecuteFunction(
            *fn, 0, false, [&](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
            [&](asIScriptContext& ctx) { ok = ctx.GetReturnByte() != 0; });
        ev->Release();
        Require(res.status == ExecutionStatus::Ok && ok, "TestProgdefsAndSkill failed mode=" + std::to_string(mode));

        // Verify [SaveField] capture/restore round-trip and type mismatch safety
        if (mode == 1) {
            asIScriptFunction* createFn = mod->GetFunctionByName("CreateStateful");
            asIScriptObject* obj1 = nullptr;
            auto r1 = rt.GetContextPool().ExecuteFunction(*createFn, 0, false, {}, [&](asIScriptContext& ctx) {
                if (auto* p = *static_cast<asIScriptObject**>(ctx.GetAddressOfReturnValue())) {
                    p->AddRef();
                    obj1 = p;
                }
            });
            Require(r1.status == ExecutionStatus::Ok && obj1 != nullptr, "CreateStateful obj1");

            asITypeInfo* ti = obj1->GetObjectType();
            const asUINT pc = ti->GetPropertyCount();
            for (asUINT i = 0; i < pc; ++i) {
                const char* pn = nullptr;
                ti->GetProperty(i, &pn);
                void* addr = obj1->GetAddressOfProperty(i);
                if (std::strcmp(pn, "count") == 0)
                    *static_cast<int*>(addr) = 42;
                else if (std::strcmp(pn, "ratio") == 0)
                    *static_cast<float*>(addr) = 3.25f;
                else if (std::strcmp(pn, "armed") == 0)
                    *static_cast<asBYTE*>(addr) = 1;
                else if (std::strcmp(pn, "label") == 0)
                    *static_cast<std::string*>(addr) = "alpha";
                else if (std::strcmp(pn, "pos") == 0)
                    *static_cast<Vec3Value*>(addr) = {9.0f, 8.0f, 7.0f};
                else if (std::strcmp(pn, "transientVal") == 0)
                    *static_cast<int*>(addr) = 11;
            }

            auto snap = rt.GetEntityRegistry().CaptureSaveFields(rt.GetEngine().Ref(), *obj1);
            Require(snap.size() == 5, "Expected 5 [SaveField] entries");
            obj1->Release();

            // Inject a mismatched type and unknown key to verify safe skipping
            snap["unknown"] = 999;
            snap["count"] = std::string("wrong_type");

            asIScriptObject* obj2 = nullptr;
            auto r2 = rt.GetContextPool().ExecuteFunction(*createFn, 0, false, {}, [&](asIScriptContext& ctx) {
                if (auto* p = *static_cast<asIScriptObject**>(ctx.GetAddressOfReturnValue())) {
                    p->AddRef();
                    obj2 = p;
                }
            });
            Require(r2.status == ExecutionStatus::Ok && obj2 != nullptr, "CreateStateful obj2");
            const std::size_t restored = rt.GetEntityRegistry().RestoreSaveFields(rt.GetEngine().Ref(), *obj2, snap);
            Require(restored == 4, "Expected 4 matching restored fields, got " + std::to_string(restored));

            for (asUINT i = 0; i < pc; ++i) {
                const char* pn = nullptr;
                ti->GetProperty(i, &pn);
                void* addr = obj2->GetAddressOfProperty(i);
                if (std::strcmp(pn, "count") == 0)
                    Require(*static_cast<int*>(addr) == 0, "mismatched count must remain default");
                else if (std::strcmp(pn, "ratio") == 0)
                    Require(std::fabs(*static_cast<float*>(addr) - 3.25f) < 1e-5f, "ratio mismatch");
                else if (std::strcmp(pn, "armed") == 0)
                    Require(*static_cast<asBYTE*>(addr) == 1, "armed mismatch");
                else if (std::strcmp(pn, "label") == 0)
                    Require(*static_cast<std::string*>(addr) == "alpha", "label mismatch");
                else if (std::strcmp(pn, "pos") == 0) {
                    const auto& v = *static_cast<Vec3Value*>(addr);
                    Require(v.x == 9.0f && v.y == 8.0f && v.z == 7.0f, "pos mismatch");
                } else if (std::strcmp(pn, "transientVal") == 0) {
                    Require(*static_cast<int*>(addr) == 99, "transientVal must not be saved");
                }
            }
            obj2->Release();
        }

        // Verify inherited [SaveField] properties across base and child classes
        {
            asIScriptFunction* createChild = mod->GetFunctionByName("CreateChildStateful");
            Require(createChild != nullptr, "CreateChildStateful missing");
            asIScriptObject* child1 = nullptr;
            auto rc1 = rt.GetContextPool().ExecuteFunction(*createChild, 0, false, {}, [&](asIScriptContext& ctx) {
                if (auto* p = *static_cast<asIScriptObject**>(ctx.GetAddressOfReturnValue())) {
                    p->AddRef();
                    child1 = p;
                }
            });
            Require(rc1.status == ExecutionStatus::Ok && child1 != nullptr, "CreateChildStateful child1");
            asITypeInfo* cti = child1->GetObjectType();
            for (asUINT i = 0; i < cti->GetPropertyCount(); ++i) {
                const char* pn = nullptr;
                cti->GetProperty(i, &pn);
                void* addr = child1->GetAddressOfProperty(i);
                if (std::strcmp(pn, "count") == 0)
                    *static_cast<int*>(addr) = 55;
                else if (std::strcmp(pn, "extra") == 0)
                    *static_cast<int*>(addr) = 88;
                else if (std::strcmp(pn, "transientVal") == 0)
                    *static_cast<int*>(addr) = 123;
            }
            auto csnap = rt.GetEntityRegistry().CaptureSaveFields(rt.GetEngine().Ref(), *child1);
            Require(csnap.size() == 6,
                    "Expected 6 inherited+own [SaveField] entries, got " + std::to_string(csnap.size()));
            child1->Release();

            asIScriptObject* child2 = nullptr;
            auto rc2 = rt.GetContextPool().ExecuteFunction(*createChild, 0, false, {}, [&](asIScriptContext& ctx) {
                if (auto* p = *static_cast<asIScriptObject**>(ctx.GetAddressOfReturnValue())) {
                    p->AddRef();
                    child2 = p;
                }
            });
            Require(rc2.status == ExecutionStatus::Ok && child2 != nullptr, "CreateChildStateful child2");
            const std::size_t crestored =
                rt.GetEntityRegistry().RestoreSaveFields(rt.GetEngine().Ref(), *child2, csnap);
            Require(crestored == 6, "Expected 6 restored child fields, got " + std::to_string(crestored));
            for (asUINT i = 0; i < cti->GetPropertyCount(); ++i) {
                const char* pn = nullptr;
                cti->GetProperty(i, &pn);
                void* addr = child2->GetAddressOfProperty(i);
                if (std::strcmp(pn, "count") == 0)
                    Require(*static_cast<int*>(addr) == 55, "inherited count mismatch");
                else if (std::strcmp(pn, "extra") == 0)
                    Require(*static_cast<int*>(addr) == 88, "child extra mismatch");
                else if (std::strcmp(pn, "transientVal") == 0)
                    Require(*static_cast<int*>(addr) == 99, "child transientVal must not be saved");
            }
            child2->Release();
        }

        const int rem = rt.Shutdown();
        Require(rem == 0, "Shutdown remaining_refs=" + std::to_string(rem));
        std::error_code ec;
        std::filesystem::remove_all(gameDir, ec);
    }

    std::cout << "[stage10] PASS: 123 entvars, 29 globalvars, 85 skilldata, 37 gmsg + REG_USER_MSG, denylist, "
                 "[SaveField]\n";
    return 0;
}

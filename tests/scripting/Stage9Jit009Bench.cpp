#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptRuntime.h"

#ifdef _MSC_VER
#define HL_NOINLINE __declspec(noinline)
#else
#define HL_NOINLINE __attribute__((noinline))
#endif

namespace hl::scripting::tests::stage9_bench {

using namespace hl::scripting;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage9] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawEntVars {
    float health = 100.0f;
    float maxHealth = 100.0f;
    float yawSpeed = 0.0f;
    float nextThink = 0.0f;
    int deadFlag = 0;
    int flags = 0;
    int body = 0;
    int effects = 0;
    int weapons = 0;
    int spawnFlags = 0;
    Vec3Value origin{1.0f, 2.0f, 3.0f};
    Vec3Value angles{10.0f, -25.0f, 5.0f};
    Vec3Value vAngle{};
    Vec3Value velocity{30.0f, 40.0f, 0.0f};
    Vec3Value punchAngle{};
};

struct MockEnt {
    bool live = false;
    int freeFlag = 1;
    int serial = 0;
    MockRawEntVars v;
};

class Stage9Host final : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    int jitMode = 1;
    int msgAbortCount = 0;
    bool msgOpen = false;
    int traceCallCount = 0;
    MockEnt ents[8];

    Stage9Host() {
        ents[1].live = true;
        ents[1].freeFlag = 0;
        ents[1].serial = 1;
    }

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage9][err] " << m << "\n";
    }
    int GetBudgetMs() const noexcept override {
        return 100;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 50000000ULL;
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
        return 1.0f;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && idx < 8 && ents[idx].live && ents[idx].freeFlag == 0;
    }
    int GetMaxEntities() const noexcept override {
        return 8;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    std::string GetEntityClassname(int) const override {
        return "mock";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].v.origin : Vec3Value{};
    }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].v.health : 0.0f;
    }
    bool SetEntityHealth(int idx, float hp) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        ents[idx].v.health = hp;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    int GetEdictSerial(int idx) const noexcept override {
        return (idx >= 0 && idx < 8) ? ents[idx].serial : 0;
    }
    bool RemoveEntity(int idx) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        ents[idx].live = false;
        ents[idx].freeFlag = 1;
        ++ents[idx].serial;
        return true;
    }
    TraceResultValue TraceLine(const Vec3Value&, const Vec3Value& end, int, int) const noexcept override {
        TraceResultValue out{};
        out.flFraction = 1.0f;
        out.vecEndPos = end;
        return out;
    }
    bool GetRawEntVarsBinding(int idx, RawEntVarsBinding& out) const noexcept override {
        if (idx < 0 || idx >= 8 || !ents[idx].live)
            return false;
        out.rawPtr = const_cast<MockRawEntVars*>(&ents[idx].v);
        out.liveFreePtr = &ents[idx].freeFlag;
        out.liveSerialPtr = &ents[idx].serial;
        out.cachedSerial = ents[idx].serial;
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
                {"yaw_speed", K::Float, offsetof(MockRawEntVars, yawSpeed)},
                {"nextthink", K::Float, offsetof(MockRawEntVars, nextThink)},
                {"deadflag", K::Int, offsetof(MockRawEntVars, deadFlag)},
                {"flags", K::Int, offsetof(MockRawEntVars, flags)},
                {"body", K::Int, offsetof(MockRawEntVars, body)},
                {"effects", K::Int, offsetof(MockRawEntVars, effects)},
                {"weapons", K::Int, offsetof(MockRawEntVars, weapons)},
                {"spawnflags", K::Int, offsetof(MockRawEntVars, spawnFlags)},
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
    float GetEntVarsFloat(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0.0f;
        const auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Health)
            return v.health;
        if (f == EntVarsFieldId::YawSpeed)
            return v.yawSpeed;
        return 0.0f;
    }
    bool SetEntVarsFloat(int idx, EntVarsFieldId f, float val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::Health) {
            ents[idx].v.health = val;
            return true;
        }
        if (f == EntVarsFieldId::YawSpeed) {
            ents[idx].v.yawSpeed = val;
            return true;
        }
        return false;
    }
    Vec3Value GetEntVarsVec(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return {};
        const auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Origin)
            return v.origin;
        if (f == EntVarsFieldId::Angles)
            return v.angles;
        if (f == EntVarsFieldId::Velocity)
            return v.velocity;
        return {};
    }
    bool SetEntVarsVec(int idx, EntVarsFieldId f, const Vec3Value& val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::Origin) {
            ents[idx].v.origin = val;
            return true;
        }
        if (f == EntVarsFieldId::Velocity) {
            ents[idx].v.velocity = val;
            return true;
        }
        if (f == EntVarsFieldId::Angles) {
            ents[idx].v.angles = val;
            return true;
        }
        return false;
    }
    int GetUserMsgId(const char* name) const noexcept override {
        return (name != nullptr && std::strcmp(name, "ItemPickup") == 0) ? 77 : 0;
    }
    bool MessageBegin(int, int msgType, const Vec3Value*, int) noexcept override {
        if (msgOpen || msgType <= 0)
            return false;
        msgOpen = true;
        return true;
    }
    void WriteString(const std::string&) noexcept override {}
    void MessageEnd() noexcept override {
        msgOpen = false;
    }
    void MessageAbort() noexcept override {
        msgOpen = false;
        ++msgAbortCount;
    }
};

struct VirtualBase {
    virtual ~VirtualBase() = default;
    virtual float Compute(MockRawEntVars& v, float dt) = 0;
    virtual void Think() = 0;
};

struct VirtualEntity final : VirtualBase {
    volatile int counter = 0;
    HL_NOINLINE float Compute(MockRawEntVars& v, float dt) override {
        float nx = v.origin.x + v.velocity.x * dt;
        float ny = v.origin.y + v.velocity.y * dt;
        float nz = v.origin.z + v.velocity.z * dt;
        float len = std::sqrt(v.velocity.x * v.velocity.x + v.velocity.y * v.velocity.y + v.velocity.z * v.velocity.z);
        v.origin = {nx, ny, nz};
        v.yawSpeed = len + std::fabs(v.angles.y);
        return v.yawSpeed;
    }
    HL_NOINLINE void Think() override {
        ++counter;
    }
};

HL_NOINLINE float BenchCppInlined(MockRawEntVars& v, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        v.origin.x += v.velocity.x * 0.01f;
        v.origin.y += v.velocity.y * 0.01f;
        v.origin.z += v.velocity.z * 0.01f;
        float len = std::sqrt(v.velocity.x * v.velocity.x + v.velocity.y * v.velocity.y + v.velocity.z * v.velocity.z);
        v.yawSpeed = len + std::fabs(v.angles.y);
        acc += v.yawSpeed;
    }
    return acc;
}

HL_NOINLINE float BenchCppVirtual(VirtualBase* ent, MockRawEntVars& v, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        acc += ent->Compute(v, 0.01f);
    }
    return acc;
}

std::filesystem::path MakeTempDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage9_" + tag);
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

} // namespace hl::scripting::tests::stage9_bench
using namespace hl::scripting::tests::stage9_bench;

int main(int argc, char** argv) {
    Require(argc >= 2, "usage: stage9_jit009_bench <gen_scripts_dir>");
    const std::filesystem::path genDir = argv[1];
    const char* exportDirEnv = std::getenv("HL_STAGE9_EXPORT_AOT_DIR");
    const char* aotDirEnv = std::getenv("HL_STAGE9_AOT_DIR");

    const std::string scriptSrc = R"(#include "hl_generated_extern.as"

int g_thinkCount = 0;

void FastThink() {
    ++g_thinkCount;
}

void TestUnclosedMsg() {
    MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, EHANDLE());
    WRITE_STRING("unclosed");
}

bool TestPodCtors() {
    Vector z;
    Vector v(1.5f, -2.5f, 3.0f);
    EHANDLE h;
    Task t0;
    Task t1(42, 3.5f);
    return z.x == 0.0f && z.y == 0.0f && z.z == 0.0f &&
           v.x == 1.5f && v.y == -2.5f && v.z == 3.0f &&
           h.IsEmpty() &&
           t0.iTask == 0 && t0.flData == 0.0f &&
           t1.iTask == 42 && t1.flData == 3.5f;
}

float TestVecEscape(entvars_t@ pev) {
    Vector start(1.0f, 2.0f, 3.0f);
    Vector end(10.0f, 2.0f, 3.0f);
    TraceResult tr;
    UTIL_TraceLine(start, end, 1, EHANDLE(), tr);
    return tr.vecEndPos.x + tr.flFraction;
}

float TestImpureLoop(entvars_t@ pev, const EHANDLE&in target) {
    float acc = 0.0f;
    for (int i = 0; i < 4; ++i) {
        acc += pev.health;
        if (i == 1) {
            UTIL_Remove(target);
        }
    }
    return acc;
}

int TestRefcountChurn(entvars_t@ pev, int iters) {
    int ok = 0;
    for (int i = 0; i < iters; ++i) {
        entvars_t@ copy = pev;
        if (copy !is null) {
            ++ok;
        }
    }
    return ok;
}

float TestAliasedEntVars(entvars_t@ a, entvars_t@ b) {
    float acc = 0.0f;
    for (int i = 0; i < 4; ++i) {
        a.health = float(i + 1) * 10.0f;
        acc += b.health;
    }
    return acc;
}

float TestArrayWithVsp(entvars_t@ pev) {
    array<float> vals(4);
    vals[0] = 1.0f;
    vals[1] = 2.0f;
    vals[2] = 3.0f;
    vals[3] = 4.0f;
    float acc = 0.0f;
    Vector off(1.0f, 0.0f, 0.0f);
    for (int i = 0; i < 4; ++i) {
        Vector p = pev.origin + off * vals[i];
        acc += p.x + vals[i];
    }
    return acc;
}

float BenchTick(entvars_t@ pev, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        Vector orig = pev.origin;
        Vector vel = pev.velocity;
        Vector ang = pev.angles;
        Vector next = orig + vel * 0.01f;
        float len = vel.Length();
        float ys = len + fabsf(ang.y);
        pev.origin = next;
        pev.yaw_speed = ys;
        acc += ys;
    }
    return acc;
}
)";

    const std::string pluginRel = "plugins/stage9_bench.as";
    const int kIters = 10000;
    const int kThinkIters = 50000;
    double nsMode[3] = {0.0, 0.0, 0.0};
    double thinkNs = 0.0;
    float refAcc = 0.0f;

    MockRawEntVars vIn, vVi;
    VirtualEntity ve;
    auto t0 = std::chrono::steady_clock::now();
    const float cppInAcc = BenchCppInlined(vIn, kIters);
    auto t1 = std::chrono::steady_clock::now();
    const float cppViAcc = BenchCppVirtual(&ve, vVi, kIters);
    auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < kThinkIters; ++i) {
        ve.Think();
    }
    auto t3 = std::chrono::steady_clock::now();
    const double cppInNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;
    const double cppViNs = std::chrono::duration<double, std::nano>(t2 - t1).count() / kIters;
    const double cppThinkNs = std::chrono::duration<double, std::nano>(t3 - t2).count() / kThinkIters;
    Require(std::fabs(cppInAcc - cppViAcc) < 1e-2f, "cpp baseline mismatch");

    for (int mode = 0; mode <= 2; ++mode) {
        const auto gameDir = MakeTempDir("m" + std::to_string(mode));
        WriteFile(gameDir / "scripts" / pluginRel, scriptSrc);
        Stage9Host host;
        host.gameDir = gameDir.string();
        host.genDir = genDir.string();
        host.jitMode = mode;

        ScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Require(rt.EnsureInitialized(err), "EnsureInitialized: " + err);
        rt.OnWorldSpawnBegin();
        rt.OnWorldPrecache(true);
        Require(rt.LoadPlugin(pluginRel, err), "LoadPlugin mode=" + std::to_string(mode) + ": " + err);

        asIScriptModule* mod = FindMod(rt, "stage9_bench");
        Require(mod != nullptr, "stage9_bench module");

        if (mode >= 1 && exportDirEnv != nullptr && exportDirEnv[0] != '\0') {
            std::filesystem::create_directories(exportDirEnv);
            const std::string outBase =
                (std::filesystem::path(exportDirEnv) / ("stage9_bench_m" + std::to_string(mode))).string();
            std::string diag;
            Require(rt.GetJitManager().ExportModuleC(*mod, outBase, diag), "ExportModuleC: " + diag);
            std::cout << "[stage9][aot] exported " << outBase << ".c\n";
        }
        if (mode >= 1 && aotDirEnv != nullptr && aotDirEnv[0] != '\0') {
            const std::string base =
                (std::filesystem::path(aotDirEnv) / ("stage9_bench_m" + std::to_string(mode))).string();
            std::string diag;
            const std::size_t loaded = rt.GetJitManager().TryLoadAot(*mod, base, diag);
            Require(loaded > 0, "TryLoadAot failed: " + diag);
            std::cout << "[stage9][aot] mode=" << mode << " loaded=" << loaded << " diag=" << diag << "\n";
        }

        // Verify JIT-009a POD constructors
        {
            asIScriptFunction* fn = mod->GetFunctionByName("TestPodCtors");
            bool ok = false;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false, {}, [&](asIScriptContext& ctx) { ok = ctx.GetReturnByte() != 0; });
            Require(res.status == ExecutionStatus::Ok && ok, "TestPodCtors failed mode=" + std::to_string(mode));
        }

        // Verify JIT-009b escaping Vector write-back
        {
            host.ents[1].live = true;
            host.ents[1].freeFlag = 0;
            host.ents[1].serial = 1;
            host.ents[1].v = MockRawEntVars{};
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
            asIScriptFunction* fn = mod->GetFunctionByName("TestVecEscape");
            float out = 0.0f;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false, [&](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
                [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
            ev->Release();
            Require(res.status == ExecutionStatus::Ok && std::fabs(out - 11.0f) < 1e-4f,
                    "TestVecEscape failed mode=" + std::to_string(mode) + " out=" + std::to_string(out));
        }

        // Verify JIT-009c pure-loop hoisted guard fail-closed on stale serial
        if (mode == 1) {
            host.ents[1].live = true;
            host.ents[1].freeFlag = 0;
            host.ents[1].serial = 1;
            host.ents[1].v = MockRawEntVars{};
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
            host.ents[1].serial = 2;
            asIScriptFunction* fn = mod->GetFunctionByName("BenchTick");
            float out = -1.0f;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false,
                [&](asIScriptContext& ctx) {
                    ctx.SetArgObject(0, ev);
                    ctx.SetArgDWord(1, 5);
                },
                [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
            ev->Release();
            Require(res.status == ExecutionStatus::Ok && out == 0.0f,
                    "hoisted guard failed to reject stale serial out=" + std::to_string(out));
            host.ents[1].serial = 1;
        }

        // Verify JIT-009c impure-loop does not hoist across UTIL_Remove
        if (mode == 1) {
            host.ents[1].live = true;
            host.ents[1].freeFlag = 0;
            host.ents[1].serial = 1;
            host.ents[1].v = MockRawEntVars{};
            host.ents[1].v.health = 25.0f;
            EntityHandle h = rt.MakeEntityHandle(1);
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, h);
            asIScriptFunction* fn = mod->GetFunctionByName("TestImpureLoop");
            float out = 0.0f;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false,
                [&](asIScriptContext& ctx) {
                    ctx.SetArgObject(0, ev);
                    ctx.SetArgObject(1, &h);
                },
                [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
            ev->Release();
            // Iterations 0 and 1 see health=25; iterations 2 and 3 see freed entity -> 0
            Require(res.status == ExecutionStatus::Ok && std::fabs(out - 50.0f) < 1e-4f,
                    "impure loop reused stale entvars out=" + std::to_string(out));
            host.ents[1].live = true;
            host.ents[1].freeFlag = 0;
            host.ents[1].serial = 1;
        }

        // Verify JIT-009d inline entvars_t fast refcount (zero leaks under LSan)
        {
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
            asIScriptFunction* fn = mod->GetFunctionByName("TestRefcountChurn");
            int cnt = 0;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false,
                [&](asIScriptContext& ctx) {
                    ctx.SetArgObject(0, ev);
                    ctx.SetArgDWord(1, 200);
                },
                [&](asIScriptContext& ctx) { cnt = static_cast<int>(ctx.GetReturnDWord()); });
            ev->Release();
            Require(res.status == ExecutionStatus::Ok && cnt == 200, "TestRefcountChurn failed");
        }

        // Verify aliased entvars_t handles observe writes inside hoisted loops (no UB restrict)
        {
            host.ents[1].live = true;
            host.ents[1].freeFlag = 0;
            host.ents[1].serial = 1;
            host.ents[1].v = MockRawEntVars{};
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
            asIScriptFunction* fn = mod->GetFunctionByName("TestAliasedEntVars");
            float out = 0.0f;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false,
                [&](asIScriptContext& ctx) {
                    ctx.SetArgObject(0, ev);
                    ctx.SetArgObject(1, ev);
                },
                [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
            ev->Release();
            Require(res.status == ExecutionStatus::Ok && std::fabs(out - 100.0f) < 1e-4f,
                    "TestAliasedEntVars failed mode=" + std::to_string(mode) + " out=" + std::to_string(out));
        }

        // Verify array<T>::opIndex flushes buffered VirtualSp entries cleanly
        {
            host.ents[1].v = MockRawEntVars{};
            auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
            asIScriptFunction* fn = mod->GetFunctionByName("TestArrayWithVsp");
            float out = 0.0f;
            auto res = rt.GetContextPool().ExecuteFunction(
                *fn, 0, false, [&](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
                [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
            ev->Release();
            Require(res.status == ExecutionStatus::Ok && std::fabs(out - 24.0f) < 1e-4f,
                    "TestArrayWithVsp failed mode=" + std::to_string(mode) + " out=" + std::to_string(out));
        }

        // Verify ExecuteVoidNoArgFast auto-closes unclosed MESSAGE_BEGIN
        {
            asIScriptFunction* fn = mod->GetFunctionByName("TestUnclosedMsg");
            const int before = host.msgAbortCount;
            auto st = rt.GetContextPool().ExecuteVoidNoArgFast(*fn, nullptr, 0);
            Require(st == ExecutionStatus::Ok && host.msgAbortCount == before + 1 &&
                        !rt.GetContextPool().IsScriptMessageOpen(),
                    "ExecuteVoidNoArgFast unclosed MESSAGE_BEGIN");
        }

        // Benchmark 1: tight loop BenchTick
        host.ents[1].v = MockRawEntVars{};
        auto* ev = rt.GetDispatchRegistry().AcquireEntVars(&rt, rt.MakeEntityHandle(1));
        asIScriptFunction* benchFn = mod->GetFunctionByName("BenchTick");
        float out = 0.0f;
        // Warmup
        rt.GetContextPool().ExecuteFunction(
            *benchFn, 0, false,
            [&](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgDWord(1, 300);
            },
            [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
        host.ents[1].v = MockRawEntVars{};
        auto b0 = std::chrono::steady_clock::now();
        auto bres = rt.GetContextPool().ExecuteFunction(
            *benchFn, 0, false,
            [&](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgDWord(1, kIters);
            },
            [&](asIScriptContext& ctx) { out = ctx.GetReturnFloat(); });
        auto b1 = std::chrono::steady_clock::now();
        ev->Release();
        Require(bres.status == ExecutionStatus::Ok, "BenchTick failed mode=" + std::to_string(mode));
        if (mode == 0) {
            refAcc = out;
        } else {
            Require(std::fabs(out - refAcc) < 1e-1f, "BenchTick parity mismatch mode=" + std::to_string(mode));
        }
        nsMode[mode] = std::chrono::duration<double, std::nano>(b1 - b0).count() / kIters;

        // Benchmark 2: individual ExecuteVoidNoArgFast Think() callbacks (Mode 1)
        if (mode == 1) {
            asIScriptFunction* thinkFn = mod->GetFunctionByName("FastThink");
            for (int i = 0; i < 300; ++i) {
                Require(rt.GetContextPool().ExecuteVoidNoArgFast(*thinkFn, nullptr, 0) == ExecutionStatus::Ok,
                        "FastThink warmup");
            }
            auto k0 = std::chrono::steady_clock::now();
            for (int i = 0; i < kThinkIters; ++i) {
                rt.GetContextPool().ExecuteVoidNoArgFast(*thinkFn, nullptr, 0);
            }
            auto k1 = std::chrono::steady_clock::now();
            thinkNs = std::chrono::duration<double, std::nano>(k1 - k0).count() / kThinkIters;
        }

        const int rem = rt.Shutdown();
        Require(rem == 0, "Shutdown remaining_refs=" + std::to_string(rem));
        std::error_code ec;
        std::filesystem::remove_all(gameDir, ec);
    }

    std::cout << "[stage9] PASS: POD ctors, Vector SRA/escape, hoisted UAF/impure guards, fast refcount, "
                 "ExecuteVoidNoArgFast\n";
    std::cout << "[stage9][bench] backend=" << ScriptJitManager::BackendName() << " cpp_inlined=" << cppInNs
              << "ns cpp_virtual_hl1=" << cppViNs << "ns as_vm=" << nsMode[0] << "ns as_jit_safefast=" << nsMode[1]
              << "ns as_jit_maxperf=" << nsMode[2] << "ns m1_vs_vm=" << (nsMode[0] / nsMode[1])
              << "x m2_vs_vm=" << (nsMode[0] / nsMode[2]) << "x m2_vs_cpp_virt=" << (nsMode[2] / cppViNs)
              << "x cpp_think=" << cppThinkNs << "ns as_think_fast=" << thinkNs << "ns\n";
    return 0;
}

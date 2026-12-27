#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/FastCallBridge.h"

#if defined(_MSC_VER)
#define HL_S19_NOINLINE __declspec(noinline)
#else
#define HL_S19_NOINLINE __attribute__((noinline))
#endif

namespace hl::scripting::tests::stage19_gameplay {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage19_gameplay_bench] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

bool ApproxEq(double a, double b, double tol) noexcept {
    return std::fabs(a - b) <= tol * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
}

struct MockVars {
    float health = 100.0f;
    float nextthink = 0.0f;
    int flags = 0;
    Vec3Value origin{};
    Vec3Value velocity{};
    Vec3Value angles{};
};

struct MockVarsWrap {
    int refCount = 1;
    MockVars* rawPtr = nullptr;
    const std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 1;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 1;
    const std::uint8_t* isLoadingPtr = nullptr;

    void AddRef() noexcept {
        ++refCount;
    }
    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
    float GetHealth() const noexcept {
        return rawPtr ? rawPtr->health : 0.0f;
    }
    void SetHealth(float v) noexcept {
        if (rawPtr) {
            rawPtr->health = v;
        }
    }
    float GetNextThink() const noexcept {
        return rawPtr ? rawPtr->nextthink : 0.0f;
    }
    void SetNextThink(float v) noexcept {
        if (rawPtr) {
            rawPtr->nextthink = v;
        }
    }
    int GetFlags() const noexcept {
        return rawPtr ? rawPtr->flags : 0;
    }
    void SetFlags(int v) noexcept {
        if (rawPtr) {
            rawPtr->flags = v;
        }
    }
    Vec3Value GetOrigin() const noexcept {
        return rawPtr ? rawPtr->origin : Vec3Value{};
    }
    void SetOrigin(const Vec3Value& v) noexcept {
        if (rawPtr) {
            rawPtr->origin = v;
        }
    }
    Vec3Value GetVelocity() const noexcept {
        return rawPtr ? rawPtr->velocity : Vec3Value{};
    }
    void SetVelocity(const Vec3Value& v) noexcept {
        if (rawPtr) {
            rawPtr->velocity = v;
        }
    }
    Vec3Value GetAngles() const noexcept {
        return rawPtr ? rawPtr->angles : Vec3Value{};
    }
    void SetAngles(const Vec3Value& v) noexcept {
        if (rawPtr) {
            rawPtr->angles = v;
        }
    }
};

struct TraceOut {
    float fraction = 1.0f;
    int hit = 0;
    Vec3Value endPos{};
};

void ConstructTraceOut(void* mem) noexcept {
    new (mem) TraceOut{};
}

HL_S19_NOINLINE void MockTraceLine(const Vec3Value& start, const Vec3Value& end, TraceOut& out) noexcept {
    const float dx = end.x - start.x;
    const float dy = end.y - start.y;
    const float dz = end.z - start.z;
    const float distSq = dx * dx + dy * dy + dz * dz;
    if (distSq > 6400.0f) {
        out.fraction = 80.0f / std::sqrt(distSq);
        out.hit = 1;
    } else {
        out.fraction = 1.0f;
        out.hit = 0;
    }
    out.endPos.x = start.x + dx * out.fraction;
    out.endPos.y = start.y + dy * out.fraction;
    out.endPos.z = start.z + dz * out.fraction;
}

HL_S19_NOINLINE void MockAngleVectors(const Vec3Value& ang, Vec3Value& fwd, Vec3Value& right) noexcept {
    const float sy = std::sin(ang.y * 0.0174532925f);
    const float cy = std::cos(ang.y * 0.0174532925f);
    const float sp = std::sin(ang.x * 0.0174532925f);
    const float cp = std::cos(ang.x * 0.0174532925f);
    fwd.x = cp * cy;
    fwd.y = cp * sy;
    fwd.z = -sp;
    right.x = -sy;
    right.y = cy;
    right.z = 0.0f;
}

double g_sink = 0.0;
std::int32_t g_eventCount = 0;
std::int32_t g_hudCalls = 0;
float g_simTime = 10.0f;

HL_S19_NOINLINE float MockGetTime() noexcept {
    return g_simTime;
}

HL_S19_NOINLINE void MockEmitEvent(int id, float a, float b) noexcept {
    g_eventCount += (id & 7) + 1;
    g_sink += static_cast<double>(a + b);
}

HL_S19_NOINLINE void MockDrawNumber(int x, int y, int val, int r, int g, int b) noexcept {
    g_hudCalls += 1;
    g_sink += static_cast<double>((x ^ y ^ val) + (r + g + b));
}

class NullHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage19_gameplay][err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "c1a3a";
    }
    float GetTime() const noexcept override {
        return 10.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 512;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 50;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 5000000ULL;
    }
    bool IsEdictSlotLive(int) const noexcept override {
        return true;
    }
    int GetEdictSerial(int) const noexcept override {
        return 1;
    }
    std::string GetEntityClassname(int) const override {
        return "mock";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
    }
    float GetEntityHealth(int) const noexcept override {
        return 0.0f;
    }
    bool SetEntityHealth(int, float) noexcept override {
        return false;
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
};

struct BenchEnv {
    NullHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    std::uint64_t epoch = 1;
    int freeFlag = 0;
    int serial = 1;
    std::uint8_t isLoading = 0;

    bool Init(JitMode mode) {
        engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        if (engine == nullptr) {
            return false;
        }
        engine->SetMessageCallback(asFUNCTION(+[](const asSMessageInfo* msg, void*) {
                                       if (msg != nullptr) {
                                           std::cerr << "[as] " << (msg->section ? msg->section : "") << ":" << msg->row
                                                     << ":" << msg->col << ": " << (msg->message ? msg->message : "")
                                                     << "\n";
                                       }
                                   }),
                                   nullptr, asCALL_CDECL);
        RegisterStdString(engine);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath: " + err);

        Require(engine->RegisterObjectType("TraceOut", sizeof(TraceOut), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS) >=
                    0,
                "reg TraceOut");
        Require(engine->RegisterObjectBehaviour("TraceOut", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructTraceOut), asCALL_CDECL_OBJFIRST) >= 0,
                "reg TraceOut ctor");
        Require(engine->RegisterObjectProperty("TraceOut", "float fraction", asOFFSET(TraceOut, fraction)) >= 0,
                "reg fraction");
        Require(engine->RegisterObjectProperty("TraceOut", "int hit", asOFFSET(TraceOut, hit)) >= 0, "reg hit");
        Require(engine->RegisterObjectProperty("TraceOut", "Vector endPos", asOFFSET(TraceOut, endPos)) >= 0,
                "reg endPos");

        Require(engine->RegisterObjectType("MockVars", 0, asOBJ_REF) >= 0, "reg MockVars");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_ADDREF, "void f()", asMETHOD(MockVarsWrap, AddRef),
                                                asCALL_THISCALL) >= 0,
                "reg addref");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(MockVarsWrap, Release), asCALL_THISCALL) >= 0,
                "reg release");
        Require(engine->RegisterObjectMethod("MockVars", "float get_health() const property",
                                             asMETHOD(MockVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "reg get_health");
        Require(engine->RegisterObjectMethod("MockVars", "void set_health(float) property",
                                             asMETHOD(MockVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "reg set_health");
        Require(engine->RegisterObjectMethod("MockVars", "float get_nextthink() const property",
                                             asMETHOD(MockVarsWrap, GetNextThink), asCALL_THISCALL) >= 0,
                "reg get_nextthink");
        Require(engine->RegisterObjectMethod("MockVars", "void set_nextthink(float) property",
                                             asMETHOD(MockVarsWrap, SetNextThink), asCALL_THISCALL) >= 0,
                "reg set_nextthink");
        Require(engine->RegisterObjectMethod("MockVars", "int get_flags() const property",
                                             asMETHOD(MockVarsWrap, GetFlags), asCALL_THISCALL) >= 0,
                "reg get_flags");
        Require(engine->RegisterObjectMethod("MockVars", "void set_flags(int) property",
                                             asMETHOD(MockVarsWrap, SetFlags), asCALL_THISCALL) >= 0,
                "reg set_flags");
        Require(engine->RegisterObjectMethod("MockVars", "Vector get_origin() const property",
                                             asMETHOD(MockVarsWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "reg get_origin");
        Require(engine->RegisterObjectMethod("MockVars", "void set_origin(const Vector &in) property",
                                             asMETHOD(MockVarsWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "reg set_origin");
        Require(engine->RegisterObjectMethod("MockVars", "Vector get_velocity() const property",
                                             asMETHOD(MockVarsWrap, GetVelocity), asCALL_THISCALL) >= 0,
                "reg get_velocity");
        Require(engine->RegisterObjectMethod("MockVars", "void set_velocity(const Vector &in) property",
                                             asMETHOD(MockVarsWrap, SetVelocity), asCALL_THISCALL) >= 0,
                "reg set_velocity");
        Require(engine->RegisterObjectMethod("MockVars", "Vector get_angles() const property",
                                             asMETHOD(MockVarsWrap, GetAngles), asCALL_THISCALL) >= 0,
                "reg get_angles");
        Require(engine->RegisterObjectMethod("MockVars", "void set_angles(const Vector &in) property",
                                             asMETHOD(MockVarsWrap, SetAngles), asCALL_THISCALL) >= 0,
                "reg set_angles");

        Require(engine->RegisterGlobalFunction("void TraceLine(const Vector &in, const Vector &in, TraceOut &out)",
                                               asFUNCTION(MockTraceLine), asCALL_CDECL) >= 0,
                "reg TraceLine");
        Require(engine->RegisterGlobalFunction("void AngleVectors(const Vector &in, Vector &out, Vector &out)",
                                               asFUNCTION(MockAngleVectors), asCALL_CDECL) >= 0,
                "reg AngleVectors");
        Require(engine->RegisterGlobalFunction("float GetTime()", asFUNCTION(MockGetTime), asCALL_CDECL) >= 0,
                "reg GetTime");
        Require(engine->RegisterGlobalFunction("void EmitEvent(int, float, float)", asFUNCTION(MockEmitEvent),
                                               asCALL_CDECL) >= 0,
                "reg EmitEvent");
        Require(engine->RegisterGlobalFunction("void DrawNumber(int, int, int, int, int, int)",
                                               asFUNCTION(MockDrawNumber), asCALL_CDECL) >= 0,
                "reg DrawNumber");

        BudgetConfig cfg;
        cfg.budgetMs = 50;
        cfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, cfg, err), "pool.Attach: " + err);

        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        desc.entVars.typeName = "MockVars";
        desc.entVars.unchecked = (mode == JitMode::MaxPerf);
        desc.entVars.inlineRefcount = true;
        desc.entVars.rawPtrOffset = offsetof(MockVarsWrap, rawPtr);
        desc.entVars.liveEpochPtrOffset = offsetof(MockVarsWrap, liveEpochPtr);
        desc.entVars.cachedEpochOffset = offsetof(MockVarsWrap, cachedEpoch);
        desc.entVars.liveFreePtrOffset = offsetof(MockVarsWrap, liveFreePtr);
        desc.entVars.liveSerialPtrOffset = offsetof(MockVarsWrap, liveSerialPtr);
        desc.entVars.cachedSerialOffset = offsetof(MockVarsWrap, cachedSerial);
        desc.entVars.isLoadingPtrOffset = offsetof(MockVarsWrap, isLoadingPtr);
        desc.entVars.refCountOffset = offsetof(MockVarsWrap, refCount);
        desc.entVars.fields = {
            {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(MockVars, health)},
            {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(MockVars, health)},
            {"get_nextthink", jit::EntVarsFieldKind::FloatGet, offsetof(MockVars, nextthink)},
            {"set_nextthink", jit::EntVarsFieldKind::FloatSet, offsetof(MockVars, nextthink)},
            {"get_flags", jit::EntVarsFieldKind::IntGet, offsetof(MockVars, flags)},
            {"set_flags", jit::EntVarsFieldKind::IntSet, offsetof(MockVars, flags)},
            {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(MockVars, origin)},
            {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(MockVars, origin)},
            {"get_velocity", jit::EntVarsFieldKind::VecGet, offsetof(MockVars, velocity)},
            {"set_velocity", jit::EntVarsFieldKind::VecSet, offsetof(MockVars, velocity)},
            {"get_angles", jit::EntVarsFieldKind::VecGet, offsetof(MockVars, angles)},
            {"set_angles", jit::EntVarsFieldKind::VecSet, offsetof(MockVars, angles)},
        };
        const std::uint32_t safeFlags = jit::NativeEffectFlags::kNoThrow | jit::NativeEffectFlags::kNoContextObserve |
                                        jit::NativeEffectFlags::kNoReentry | jit::NativeEffectFlags::kNoLifetimeChanges;
        desc.nativeEffectDecls.push_back({"float GetTime()", safeFlags});
        desc.nativeEffectDecls.push_back({"void EmitEvent(int, float, float)", safeFlags});
        desc.nativeEffectDecls.push_back({"void DrawNumber(int, int, int, int, int, int)", safeFlags});
        desc.nativeEffectDecls.push_back({"void TraceLine(const Vector &in, const Vector &in, TraceOut &out)",
                                          safeFlags | jit::NativeEffectFlags::kNoEntityDestroy});
        desc.nativeEffectDecls.push_back({"void AngleVectors(const Vector &in, Vector &out, Vector &out)",
                                          safeFlags | jit::NativeEffectFlags::kNoEntityDestroy});
        desc.pureNoEntityDestroyDecls.push_back("void TraceLine(const Vector &in, const Vector &in, TraceOut &out)");
        desc.pureNoEntityDestroyDecls.push_back("void AngleVectors(const Vector &in, Vector &out, Vector &out)");

        JitOptions opts = ScriptJitManager::MakePreset(mode);
        Require(jit.Attach(*engine, opts, err, &desc), "jit.Attach: " + err);
        pool.SetFastJitPolicy(mode != JitMode::Off, mode != JitMode::MaxPerf);
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
        return true;
    }

    void Shutdown() {
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        if (engine != nullptr) {
            engine->ShutDownAndRelease();
            engine = nullptr;
        }
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }

    MockVarsWrap* Wrap(MockVars* raw) noexcept {
        auto* w = new MockVarsWrap();
        w->rawPtr = raw;
        w->liveEpochPtr = &epoch;
        w->cachedEpoch = epoch;
        w->liveFreePtr = &freeFlag;
        w->liveSerialPtr = &serial;
        w->cachedSerial = serial;
        w->isLoadingPtr = &isLoading;
        return w;
    }
};

const char* kGameplayScript = R"as(
class EntityBase {
    MockVars@ pev;
    float accum;
    int state;
    EntityBase(MockVars@ p) {
        @pev = p;
        accum = 0.0f;
        state = 1;
    }
    void Think() {}
    int Classify() { return 0; }
    bool CheckAttack(float dot, float dist) { return false; }
}

class GruntEntity : EntityBase {
    int ammo;
    GruntEntity(MockVars@ p) { super(p); ammo = 30; }
    void Think() override {
        if (pev is null) return;
        Vector o = pev.origin;
        Vector v = pev.velocity;
        o = o + v * 0.01f;
        pev.origin = o;
        pev.nextthink = GetTime() + 0.1f;
        if (ammo > 0) {
            accum += v.Length() * 0.001f;
        }
    }
    int Classify() override { return 3; }
    bool CheckAttack(float dot, float dist) override {
        if (dist > 1024.0f || dot < 0.5f) return false;
        return ammo > 0 && pev.health > 0.0f;
    }
}

class WeaponEntity : EntityBase {
    int clip;
    WeaponEntity(MockVars@ p) { super(p); clip = 17; }
    void Think() override {
        if (pev is null) return;
        if (clip <= 0) {
            state = 2;
        } else {
            accum += float(clip) * 0.25f;
        }
        pev.nextthink = GetTime() + 0.05f;
    }
    int Classify() override { return 5; }
    bool CheckAttack(float dot, float dist) override {
        return clip > 0 && dist < 512.0f;
    }
}

class RocketEntity : EntityBase {
    RocketEntity(MockVars@ p) { super(p); }
    void Think() override {
        if (pev is null) return;
        Vector v = pev.velocity;
        float spd = v.Length();
        if (spd > 1.0f) {
            v = v * (1.0f + 0.001f);
            pev.velocity = v;
        }
        pev.nextthink = GetTime() + 0.1f;
        accum += spd * 0.0001f;
    }
    int Classify() override { return 7; }
    bool CheckAttack(float dot, float dist) override {
        return dist < 256.0f;
    }
}

class HudElement {
    int value;
    HudElement(int v) { value = v; }
    void Draw(float time) {
        if (value < 0) return;
        int x = 16 + (value & 31);
        int y = 440;
        int r = value < 25 ? 255 : 255;
        int g = value < 25 ? 16 : 160;
        DrawNumber(x, y, value + int(time), r, g, 0);
    }
}

float RunAiTraceKernel(MockVars@ pev, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        Vector start = pev.origin;
        Vector ang = pev.angles;
        Vector fwd, right;
        AngleVectors(ang, fwd, right);
        Vector end = start + fwd * 256.0f + right * float((i % 13) - 6);
        TraceOut tr;
        TraceLine(start, end, tr);
        if (tr.hit != 0) {
            acc += tr.fraction;
        } else {
            acc += (tr.endPos - start).Length() * 0.001f;
        }
    }
    return acc;
}

float RunWeaponEventKernel(MockVars@ pev, int shots) {
    float acc = 0.0f;
    for (int i = 0; i < shots; ++i) {
        Vector ang = pev.angles;
        Vector fwd, right;
        AngleVectors(ang, fwd, right);
        int spreadIdx = (i * 7 + 3) % 13;
        float sx = float(spreadIdx - 6) * 0.01f;
        Vector dir = fwd + right * sx;
        float len = dir.Length();
        if (len > 0.0001f) {
            dir = dir * (1.0f / len);
        }
        EmitEvent(i, dir.x, dir.y);
        acc += fabs(dir.z) + len;
    }
    return acc;
}
)as";

struct CppEnt {
    MockVars vars;
    float accum = 0.0f;
    int state = 1;
    int extra = 0;
    virtual ~CppEnt() = default;
    virtual void Think() = 0;
    virtual int Classify() = 0;
    virtual bool CheckAttack(float dot, float dist) = 0;
};

struct CppGrunt final : CppEnt {
    CppGrunt() {
        extra = 30;
    }
    HL_S19_NOINLINE void Think() override {
        vars.origin.x += vars.velocity.x * 0.01f;
        vars.origin.y += vars.velocity.y * 0.01f;
        vars.origin.z += vars.velocity.z * 0.01f;
        vars.nextthink = MockGetTime() + 0.1f;
        if (extra > 0) {
            const float l = std::sqrt(vars.velocity.x * vars.velocity.x + vars.velocity.y * vars.velocity.y +
                                      vars.velocity.z * vars.velocity.z);
            accum += l * 0.001f;
        }
    }
    HL_S19_NOINLINE int Classify() override {
        return 3;
    }
    HL_S19_NOINLINE bool CheckAttack(float dot, float dist) override {
        if (dist > 1024.0f || dot < 0.5f) {
            return false;
        }
        return extra > 0 && vars.health > 0.0f;
    }
};

struct CppWeapon final : CppEnt {
    CppWeapon() {
        extra = 17;
    }
    HL_S19_NOINLINE void Think() override {
        if (extra <= 0) {
            state = 2;
        } else {
            accum += static_cast<float>(extra) * 0.25f;
        }
        vars.nextthink = MockGetTime() + 0.05f;
    }
    HL_S19_NOINLINE int Classify() override {
        return 5;
    }
    HL_S19_NOINLINE bool CheckAttack(float, float dist) override {
        return extra > 0 && dist < 512.0f;
    }
};

struct CppRocket final : CppEnt {
    HL_S19_NOINLINE void Think() override {
        const float l = std::sqrt(vars.velocity.x * vars.velocity.x + vars.velocity.y * vars.velocity.y +
                                  vars.velocity.z * vars.velocity.z);
        if (l > 1.0f) {
            vars.velocity.x *= 1.001f;
            vars.velocity.y *= 1.001f;
            vars.velocity.z *= 1.001f;
        }
        vars.nextthink = MockGetTime() + 0.1f;
        accum += l * 0.0001f;
    }
    HL_S19_NOINLINE int Classify() override {
        return 7;
    }
    HL_S19_NOINLINE bool CheckAttack(float, float dist) override {
        return dist < 256.0f;
    }
};

struct CaseResult {
    std::string name;
    std::string mode;
    double medianNs = 0.0;
    double p95Ns = 0.0;
    double p99Ns = 0.0;
    double checksum = 0.0;
    std::uint64_t compileUs = 0;
    std::size_t codeBytes = 0;
    std::size_t retiredBytes = 0;
};

double Median(std::vector<double>& v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

double Percentile(std::vector<double>& v, double pct) {
    std::sort(v.begin(), v.end());
    const std::size_t idx = static_cast<std::size_t>(((v.size() - 1) * pct) / 100.0);
    return v[idx];
}

void RunModeBench(JitMode mode, int rounds, std::vector<CaseResult>& results) {
    const char* mname = (mode == JitMode::Off)        ? "m0"
                        : (mode == JitMode::SafeFast) ? "m1"
                        : (mode == JitMode::MaxPerf)  ? "m2"
                                                      : "m3";
    BenchEnv env;
    Require(env.Init(mode), "init");
    asIScriptModule* mod = env.engine->GetModule("gp", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("gp.as", kGameplayScript) >= 0, "add section");
    const auto tComp0 = std::chrono::steady_clock::now();
    Require(mod->Build() >= 0, "build");
    const auto tComp1 = std::chrono::steady_clock::now();
    const std::uint64_t buildUs =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tComp1 - tComp0).count());

    asITypeInfo* gruntTi = mod->GetTypeInfoByName("GruntEntity");
    asITypeInfo* weapTi = mod->GetTypeInfoByName("WeaponEntity");
    asITypeInfo* rocketTi = mod->GetTypeInfoByName("RocketEntity");
    asITypeInfo* hudTi = mod->GetTypeInfoByName("HudElement");
    asIScriptFunction* fnAi = mod->GetFunctionByDecl("float RunAiTraceKernel(MockVars@, int)");
    asIScriptFunction* fnEv = mod->GetFunctionByDecl("float RunWeaponEventKernel(MockVars@, int)");
    Require(gruntTi && weapTi && rocketTi && hudTi && fnAi && fnEv, "lookup decls");

    std::vector<MockVars> rawVars(48);
    std::vector<asIScriptObject*> ents;
    std::vector<asIScriptFunction*> thinkFns;
    std::vector<asIScriptFunction*> classFns;
    std::vector<asIScriptFunction*> atkFns;
    for (std::size_t i = 0; i < rawVars.size(); ++i) {
        rawVars[i].health = 100.0f;
        rawVars[i].origin = {float(i) * 4.0f, float(i) * 2.0f, 16.0f};
        rawVars[i].velocity = {10.0f, 20.0f, 5.0f};
        rawVars[i].angles = {10.0f, float(i * 7), 0.0f};
        MockVarsWrap* w = env.Wrap(&rawVars[i]);
        asITypeInfo* ti = (i % 3 == 0) ? gruntTi : ((i % 3 == 1) ? weapTi : rocketTi);
        std::string facDecl = std::string(ti->GetName()) + "@ " + ti->GetName() + "(MockVars@)";
        asIScriptFunction* fac = ti->GetFactoryByDecl(facDecl.c_str());
        Require(fac != nullptr, "factory");
        asIScriptObject* obj = nullptr;
        auto res = env.pool.ExecuteFunction(
            *fac, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, w); },
            [&](asIScriptContext& c) {
                auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (o != nullptr) {
                    o->AddRef();
                }
                obj = o;
            });
        w->Release();
        Require(res.status == ExecutionStatus::Ok && obj != nullptr, "spawn entity");
        ents.push_back(obj);
        thinkFns.push_back(ti->GetMethodByDecl("void Think()"));
        classFns.push_back(ti->GetMethodByDecl("int Classify()"));
        atkFns.push_back(ti->GetMethodByDecl("bool CheckAttack(float, float)"));
    }

    std::vector<asIScriptObject*> huds;
    asIScriptFunction* hudDraw = hudTi->GetMethodByDecl("void Draw(float)");
    for (int i = 0; i < 3; ++i) {
        asIScriptFunction* fac = hudTi->GetFactoryByDecl("HudElement@ HudElement(int)");
        asIScriptObject* obj = nullptr;
        auto res = env.pool.ExecuteFunction(
            *fac, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(20 + i * 35)); },
            [&](asIScriptContext& c) {
                auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (o != nullptr) {
                    o->AddRef();
                }
                obj = o;
            });
        Require(res.status == ExecutionStatus::Ok && obj != nullptr, "spawn hud");
        huds.push_back(obj);
    }

    MockVars aiRaw{};
    aiRaw.origin = {10.0f, 20.0f, 30.0f};
    aiRaw.angles = {5.0f, 45.0f, 0.0f};
    MockVarsWrap* aiWrap = env.Wrap(&aiRaw);

    auto runHetOnce = [&]() -> double {
        double chk = 0.0;
        for (std::size_t i = 0; i < ents.size(); ++i) {
            Require(env.pool.ExecuteVoidNoArgFast(*thinkFns[i], ents[i], 1) == ExecutionStatus::Ok, "Think");
            jit::FastJitReturn rCls;
            rCls.kind = jit::FastJitRetKind::I32;
            auto stCls =
                env.pool.ExecuteFastCall(*classFns[i], ents[i], 1, nullptr, 0, &rCls, {}, [&](asIScriptContext& c) {
                    rCls.raw = static_cast<std::uint32_t>(c.GetReturnDWord());
                });
            Require(stCls == ExecutionStatus::Ok, "Classify");
            chk += static_cast<double>(rCls.AsI32());
            jit::FastJitArg atkArgs[2] = {jit::FastJitArg::MakeF32(0.75f), jit::FastJitArg::MakeF32(300.0f)};
            jit::FastJitReturn rAtk;
            rAtk.kind = jit::FastJitRetKind::Bool;
            auto stAtk = env.pool.ExecuteFastCall(
                *atkFns[i], ents[i], 1, atkArgs, 2, &rAtk,
                [&](asIScriptContext& c) {
                    c.SetArgFloat(0, 0.75f);
                    c.SetArgFloat(1, 300.0f);
                },
                [&](asIScriptContext& c) { rAtk.raw = c.GetReturnByte(); });
            Require(stAtk == ExecutionStatus::Ok, "CheckAttack");
            chk += rAtk.AsBool() ? 1.0 : 0.0;
        }
        return chk;
    };

    for (int w = 0; w < 24; ++w) {
        env.jit.NotifyFrameBoundary();
        (void)runHetOnce();
    }
    std::vector<double> hetSamples;
    double hetChk = 0.0;
    const int hetIters = (mode == JitMode::Off) ? 40 : 200;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int it = 0; it < hetIters; ++it) {
            hetChk = runHetOnce();
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double nsPerEnt =
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
            static_cast<double>(hetIters * ents.size());
        hetSamples.push_back(nsPerEnt);
    }

    auto runAiOnce = [&](int iters) -> float {
        float ret = 0.0f;
        auto res = env.pool.ExecuteFunction(
            *fnAi, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, aiWrap);
                c.SetArgDWord(1, static_cast<asDWORD>(iters));
            },
            [&](asIScriptContext& c) { ret = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok, "RunAiTraceKernel");
        return ret;
    };
    for (int w = 0; w < 8; ++w) {
        env.jit.NotifyFrameBoundary();
        (void)runAiOnce(16);
    }
    std::vector<double> aiSamples;
    double aiChk = 0.0;
    const int aiInner = 1000;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        aiChk = runAiOnce(aiInner);
        const auto t1 = std::chrono::steady_clock::now();
        aiSamples.push_back(static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
                            aiInner);
    }

    auto runHudOnce = [&]() {
        for (asIScriptObject* h : huds) {
            jit::FastJitArg a = jit::FastJitArg::MakeF32(g_simTime);
            auto st = env.pool.ExecuteFastCall(*hudDraw, h, 1, &a, 1, nullptr,
                                               [&](asIScriptContext& c) { c.SetArgFloat(0, g_simTime); });
            Require(st == ExecutionStatus::Ok, "HudDraw");
        }
    };
    for (int w = 0; w < 24; ++w) {
        env.jit.NotifyFrameBoundary();
        runHudOnce();
    }
    std::vector<double> hudSamples;
    const int hudIters = (mode == JitMode::Off) ? 200 : 2000;
    g_hudCalls = 0;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int it = 0; it < hudIters; ++it) {
            runHudOnce();
        }
        const auto t1 = std::chrono::steady_clock::now();
        hudSamples.push_back(
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
            static_cast<double>(hudIters * huds.size()));
    }

    auto runEvOnce = [&](int shots) -> float {
        float ret = 0.0f;
        auto res = env.pool.ExecuteFunction(
            *fnEv, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, aiWrap);
                c.SetArgDWord(1, static_cast<asDWORD>(shots));
            },
            [&](asIScriptContext& c) { ret = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok, "RunWeaponEventKernel");
        return ret;
    };
    for (int w = 0; w < 8; ++w) {
        env.jit.NotifyFrameBoundary();
        (void)runEvOnce(16);
    }
    std::vector<double> evSamples;
    double evChk = 0.0;
    const int evInner = 1000;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        evChk = runEvOnce(evInner);
        const auto t1 = std::chrono::steady_clock::now();
        evSamples.push_back(static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
                            evInner);
    }

    const JitStats st = env.jit.GetStats();
    const std::uint64_t totCompileUs = buildUs + st.compileUs;
    results.push_back({"gp_het_virtual", mname, Median(hetSamples), Percentile(hetSamples, 95),
                       Percentile(hetSamples, 99), hetChk, totCompileUs, st.activeCodeBytes, st.retiredCodeBytes});
    results.push_back({"gp_ai_trace", mname, Median(aiSamples), Percentile(aiSamples, 95), Percentile(aiSamples, 99),
                       aiChk, totCompileUs, st.activeCodeBytes, st.retiredCodeBytes});
    results.push_back({"gp_client_hud", mname, Median(hudSamples), Percentile(hudSamples, 95),
                       Percentile(hudSamples, 99), static_cast<double>(g_hudCalls), totCompileUs, st.activeCodeBytes,
                       st.retiredCodeBytes});
    results.push_back({"gp_weapon_event", mname, Median(evSamples), Percentile(evSamples, 95),
                       Percentile(evSamples, 99), evChk, totCompileUs, st.activeCodeBytes, st.retiredCodeBytes});

    for (asIScriptObject* o : ents) {
        o->Release();
    }
    for (asIScriptObject* o : huds) {
        o->Release();
    }
    aiWrap->Release();
    env.Shutdown();
}

void RunCppBaseline(int rounds, std::vector<CaseResult>& results) {
    std::vector<CppGrunt> grunts(16);
    std::vector<CppWeapon> weaps(16);
    std::vector<CppRocket> rockets(16);
    std::vector<CppEnt*> ents;
    for (std::size_t i = 0; i < 48; ++i) {
        CppEnt* e = (i % 3 == 0)   ? static_cast<CppEnt*>(&grunts[i / 3])
                    : (i % 3 == 1) ? static_cast<CppEnt*>(&weaps[i / 3])
                                   : static_cast<CppEnt*>(&rockets[i / 3]);
        e->vars.health = 100.0f;
        e->vars.origin = {float(i) * 4.0f, float(i) * 2.0f, 16.0f};
        e->vars.velocity = {10.0f, 20.0f, 5.0f};
        e->vars.angles = {10.0f, float(i * 7), 0.0f};
        ents.push_back(e);
    }

    std::vector<double> hetSamples;
    double hetChk = 0.0;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int it = 0; it < 200; ++it) {
            double chk = 0.0;
            for (CppEnt* e : ents) {
                e->Think();
                chk += static_cast<double>(e->Classify());
                chk += e->CheckAttack(0.75f, 300.0f) ? 1.0 : 0.0;
            }
            hetChk = chk;
        }
        const auto t1 = std::chrono::steady_clock::now();
        hetSamples.push_back(
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
            static_cast<double>(200 * ents.size()));
    }

    MockVars aiRaw{};
    aiRaw.origin = {10.0f, 20.0f, 30.0f};
    aiRaw.angles = {5.0f, 45.0f, 0.0f};
    std::vector<double> aiSamples;
    float aiChk = 0.0f;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        float acc = 0.0f;
        for (int i = 0; i < 1000; ++i) {
            Vec3Value fwd, right;
            MockAngleVectors(aiRaw.angles, fwd, right);
            const float off = static_cast<float>((i % 13) - 6);
            Vec3Value end{aiRaw.origin.x + fwd.x * 256.0f + right.x * off,
                          aiRaw.origin.y + fwd.y * 256.0f + right.y * off,
                          aiRaw.origin.z + fwd.z * 256.0f + right.z * off};
            TraceOut tr;
            MockTraceLine(aiRaw.origin, end, tr);
            if (tr.hit != 0) {
                acc += tr.fraction;
            } else {
                const float dx = tr.endPos.x - aiRaw.origin.x;
                const float dy = tr.endPos.y - aiRaw.origin.y;
                const float dz = tr.endPos.z - aiRaw.origin.z;
                acc += std::sqrt(dx * dx + dy * dy + dz * dz) * 0.001f;
            }
        }
        aiChk = acc;
        const auto t1 = std::chrono::steady_clock::now();
        aiSamples.push_back(static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
                            1000.0);
    }

    std::vector<double> hudSamples;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int it = 0; it < 2000; ++it) {
            for (int i = 0; i < 3; ++i) {
                const int val = 20 + i * 35;
                MockDrawNumber(16 + (val & 31), 440, val + static_cast<int>(g_simTime), 255, val < 25 ? 16 : 160, 0);
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        hudSamples.push_back(
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / 6000.0);
    }

    std::vector<double> evSamples;
    float evChk = 0.0f;
    for (int r = 0; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        float acc = 0.0f;
        for (int i = 0; i < 1000; ++i) {
            Vec3Value fwd, right;
            MockAngleVectors(aiRaw.angles, fwd, right);
            const float sx = static_cast<float>(((i * 7 + 3) % 13) - 6) * 0.01f;
            Vec3Value dir{fwd.x + right.x * sx, fwd.y + right.y * sx, fwd.z + right.z * sx};
            const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
            if (len > 0.0001f) {
                const float inv = 1.0f / len;
                dir.x *= inv;
                dir.y *= inv;
                dir.z *= inv;
            }
            MockEmitEvent(i, dir.x, dir.y);
            acc += std::fabs(dir.z) + len;
        }
        evChk = acc;
        const auto t1 = std::chrono::steady_clock::now();
        evSamples.push_back(static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) /
                            1000.0);
    }

    results.push_back({"gp_het_virtual", "cpp_equiv", Median(hetSamples), Percentile(hetSamples, 95),
                       Percentile(hetSamples, 99), hetChk, 0, 0, 0});
    results.push_back({"gp_ai_trace", "cpp_equiv", Median(aiSamples), Percentile(aiSamples, 95),
                       Percentile(aiSamples, 99), aiChk, 0, 0, 0});
    results.push_back({"gp_client_hud", "cpp_equiv", Median(hudSamples), Percentile(hudSamples, 95),
                       Percentile(hudSamples, 99), static_cast<double>(g_hudCalls), 0, 0, 0});
    results.push_back({"gp_weapon_event", "cpp_equiv", Median(evSamples), Percentile(evSamples, 95),
                       Percentile(evSamples, 99), evChk, 0, 0, 0});
}

} // namespace hl::scripting::tests::stage19_gameplay

int main(int argc, char** argv) {
    using namespace hl::scripting::tests::stage19_gameplay;
    int rounds = 3;
    std::string jsonPath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--rounds") == 0 && i + 1 < argc) {
            rounds = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--json") == 0 && i + 1 < argc) {
            jsonPath = argv[++i];
        }
    }

    std::vector<CaseResult> results;
    RunCppBaseline(rounds, results);
    RunModeBench(hl::scripting::JitMode::Off, rounds, results);
    RunModeBench(hl::scripting::JitMode::SafeFast, rounds, results);
    RunModeBench(hl::scripting::JitMode::MaxPerf, rounds, results);
    RunModeBench(hl::scripting::JitMode::AdaptiveAuto, rounds, results);

    auto findRes = [&](const std::string& name, const std::string& mode) -> const CaseResult* {
        for (const auto& r : results) {
            if (r.name == name && r.mode == mode) {
                return &r;
            }
        }
        return nullptr;
    };
    for (const char* cname : {"gp_het_virtual", "gp_ai_trace", "gp_weapon_event"}) {
        const CaseResult* ref = findRes(cname, "m0");
        const CaseResult* cpp = findRes(cname, "cpp_equiv");
        Require(ref != nullptr && cpp != nullptr, "missing ref");
        Require(ApproxEq(ref->checksum, cpp->checksum, 1e-3), std::string(cname) + " cpp vs m0 mismatch");
        for (const char* m : {"m1", "m2", "m3"}) {
            const CaseResult* cr = findRes(cname, m);
            Require(cr != nullptr, "missing mode");
            Require(ApproxEq(ref->checksum, cr->checksum, 1e-3), std::string(cname) + " " + m + " vs m0 mismatch");
        }
    }

    for (const auto& r : results) {
        std::cout << "[stage19_gameplay_bench] case=" << r.name << " mode=" << r.mode << " median_ns=" << r.medianNs
                  << " p95_ns=" << r.p95Ns << " p99_ns=" << r.p99Ns << " compile_us=" << r.compileUs
                  << " code_bytes=" << r.codeBytes << " retired_bytes=" << r.retiredBytes << "\n";
    }

    if (!jsonPath.empty()) {
        std::ofstream ofs(jsonPath);
        Require(ofs.is_open(), "failed to open json output");
        ofs << "{\n  \"cases\": [\n";
        for (std::size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            ofs << "    {\"case\": \"" << r.name << "\", \"mode\": \"" << r.mode << "\", \"median_ns\": " << r.medianNs
                << ", \"p95_ns\": " << r.p95Ns << ", \"p99_ns\": " << r.p99Ns << ", \"compile_us\": " << r.compileUs
                << ", \"code_bytes\": " << r.codeBytes << ", \"retired_bytes\": " << r.retiredBytes << "}"
                << (i + 1 < results.size() ? "," : "") << "\n";
        }
        ofs << "  ]\n}\n";
    }
    std::cout << "[stage19_gameplay_bench] PASS\n";
    return 0;
}

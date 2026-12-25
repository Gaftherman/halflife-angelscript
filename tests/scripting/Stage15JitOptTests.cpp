#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptEntVars.h"

namespace hl::scripting::tests::stage15_opt {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage15_jit_opt_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

int g_dcCalls = 0;

int DcAdd(int a, int b) {
    ++g_dcCalls;
    return a + b;
}

float DcScale(float x, float s) {
    ++g_dcCalls;
    return x * s;
}

double DcMixD(double a, double b) {
    ++g_dcCalls;
    return a - b;
}

bool DcIsPos(int x) {
    ++g_dcCalls;
    return x > 0;
}

void DcThrowScriptExc() {
    ++g_dcCalls;
    asIScriptContext* ctx = asGetActiveContext();
    if (ctx != nullptr) {
        ctx->SetException("direct_native_test_exception");
    }
}

struct DcObj {
    int base = 7;
    int AddMember(int v) {
        ++g_dcCalls;
        return base + v;
    }
    int& RefBase() {
        ++g_dcCalls;
        return base;
    }
};

int DcObjFirst(const DcObj* self, int v) {
    ++g_dcCalls;
    return self->base * 2 + v;
}

int DcObjLast(int v, const DcObj* self) {
    ++g_dcCalls;
    return self->base * 3 + v;
}

#if defined(_WIN32) && !defined(_WIN64)
int __stdcall DcStdCall(int a, int b) {
    ++g_dcCalls;
    return a * 10 + b;
}
#endif

class MinimalHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage15][err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "test";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 4;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 200;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 5000000ULL;
    }
    bool IsEdictSlotLive(int) const noexcept override {
        return false;
    }
    int GetEdictSerial(int) const noexcept override {
        return 0;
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

void TestVectorAndMathAndDirectCalls(JitMode mode) {
    asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(eng != nullptr, "create engine");
    eng->SetMessageCallback(asFUNCTION(+[](const asSMessageInfo* msg, void*) {
                                if (msg != nullptr) {
                                    std::cerr << "[as] " << (msg->section ? msg->section : "") << ":" << msg->row << ":"
                                              << msg->col << ": " << (msg->message ? msg->message : "") << "\n";
                                }
                            }),
                            nullptr, asCALL_CDECL);
    RegisterStdString(eng);
    RegisterScriptArray(eng, true);

    std::string err;
    Require(RegisterVectorAndMath(*eng, err) >= 0, "RegisterVectorAndMath: " + err);
    static float s_qnan = std::numeric_limits<float>::quiet_NaN();
    Require(eng->RegisterGlobalProperty("const float TEST_NAN", &s_qnan) >= 0, "TEST_NAN");
    Require(eng->RegisterObjectType("DcObj", sizeof(DcObj), asOBJ_REF | asOBJ_NOCOUNT) >= 0, "DcObj");
    Require(eng->RegisterObjectMethod("DcObj", "int AddMember(int)", asMETHOD(DcObj, AddMember), asCALL_THISCALL) >= 0,
            "DcObj::AddMember");
    Require(eng->RegisterObjectMethod("DcObj", "int& RefBase()", asMETHOD(DcObj, RefBase), asCALL_THISCALL) >= 0,
            "DcObj::RefBase");
    Require(eng->RegisterObjectMethod("DcObj", "int ObjFirst(int)", asFUNCTION(DcObjFirst), asCALL_CDECL_OBJFIRST) >= 0,
            "DcObj::ObjFirst");
    Require(eng->RegisterObjectMethod("DcObj", "int ObjLast(int)", asFUNCTION(DcObjLast), asCALL_CDECL_OBJLAST) >= 0,
            "DcObj::ObjLast");
    Require(eng->RegisterGlobalFunction("int DcAdd(int, int)", asFUNCTION(DcAdd), asCALL_CDECL) >= 0, "DcAdd");
    Require(eng->RegisterGlobalFunction("float DcScale(float, float)", asFUNCTION(DcScale), asCALL_CDECL) >= 0,
            "DcScale");
    Require(eng->RegisterGlobalFunction("double DcMixD(double, double)", asFUNCTION(DcMixD), asCALL_CDECL) >= 0,
            "DcMixD");
    Require(eng->RegisterGlobalFunction("bool DcIsPos(int)", asFUNCTION(DcIsPos), asCALL_CDECL) >= 0, "DcIsPos");
    Require(eng->RegisterGlobalFunction("void DcThrowScriptExc()", asFUNCTION(DcThrowScriptExc), asCALL_CDECL) >= 0,
            "DcThrowScriptExc");
#if defined(_WIN32) && !defined(_WIN64)
    Require(eng->RegisterGlobalFunction("int DcStdCall(int, int)", asFUNCTION(DcStdCall), asCALL_STDCALL) >= 0,
            "DcStdCall");
#endif

    ScriptJitManager jit;
    JitIntrinsicDescriptors descs;
    FillVec3JitDescriptors(descs.vec3, descs.podCtors);
    FillMathJitDescriptors(descs.mathIntrinsics);
    descs.directNativeNoThrow = true;
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    opts.tier2BackedgeThreshold = 16;
    opts.tier2EntryThreshold = 4;
    Require(jit.Attach(*eng, opts, err, &descs), "attach jit: " + err);

    MinimalHost host;
    ScriptContextPool pool;
    BudgetConfig bcfg;
    bcfg.budgetMs = 200;
    bcfg.budgetSteps = 100000;
    Require(pool.Attach(*eng, host, bcfg, err), "attach pool: " + err);

    const char* src = R"(
bool TestVecOps() {
    Vector a(3.0f, 4.0f, 0.0f);
    Vector b(1.0f, 2.0f, 3.0f);
    Vector c = a + b;
    Vector d = c - b;
    Vector m = d * 2.0f;
    Vector mr = 2.0f * d;
    Vector ng = -b;
    Vector z(0.0f, 0.0f, 0.0f);
    Vector nz = z.Normalize();
    Vector na = a.Normalize();
    Vector alias = a;
    alias = alias + alias;
    Vector vnan(TEST_NAN, 0.0f, 0.0f);
    if (vnan == vnan) return false;
    if (!(d == a)) return false;
    if (!(m == mr)) return false;
    if (ng.x != -1.0f || ng.y != -2.0f || ng.z != -3.0f) return false;
    if (nz.x != 0.0f || nz.y != 0.0f || nz.z != 0.0f) return false;
    if (fabs(na.Length() - 1.0f) > 0.001f) return false;
    if (fabs(a.Length() - 5.0f) > 0.001f) return false;
    if (fabs(b.Length2D() - sqrt(5.0f)) > 0.001f) return false;
    if (fabs(a.DotProduct(b) - 11.0f) > 0.001f) return false;
    if (alias.x != 6.0f || alias.y != 8.0f || alias.z != 0.0f) return false;
    if (fabs(sin(0.0f)) > 0.001f || fabs(cos(0.0f) - 1.0f) > 0.001f) return false;
    if (fabs(floor(2.9f) - 2.0f) > 0.001f || fabs(ceil(2.1f) - 3.0f) > 0.001f) return false;
    if (fabs(atan2(0.0f, 1.0f)) > 0.001f) return false;
    return true;
}

int TestDirectCalls(DcObj@ obj) {
    int s = DcAdd(3, 4);
    float f = DcScale(2.5f, 4.0f);
    double d = DcMixD(9.5, 4.5);
    bool pos = DcIsPos(s);
    if (!pos || f != 10.0f || d != 5.0) return -1;
    int m = obj.AddMember(5);
    int of = obj.ObjFirst(1);
    int ol = obj.ObjLast(2);
    obj.RefBase() = 11;
    if (obj.RefBase() != 11) return -2;
    return s + m + of + ol;
}

void TestDirectExc() {
    DcThrowScriptExc();
}

int TestOsrLoop(int n) {
    int acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += (i & 7);
    }
    return acc;
}

void TestInfiniteLoop() {
    int x = 0;
    while (true) {
        ++x;
    }
}

void TestVoidFast() {
    g_fastCount += 1;
}
int g_fastCount = 0;
)";

    asIScriptModule* mod = eng->GetModule("s15_test", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("s15", src) >= 0, "add section");
    Require(mod->Build() >= 0, "build module");
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "reset globals");

    auto runBool = [&](const char* name) -> bool {
        asIScriptFunction* fn = mod->GetFunctionByName(name);
        Require(fn != nullptr, std::string("find ") + name);
        bool ret = false;
        for (int w = 0; w < 8; ++w) {
            auto res =
                pool.ExecuteFunction(*fn, 1, false, {}, [&](asIScriptContext& c) { ret = c.GetReturnByte() != 0; });
            Require(res.status == ExecutionStatus::Ok, std::string("exec ") + name + ": " + res.diagnostic);
            if (!ret) {
                return false;
            }
        }
        return ret;
    };

    Require(runBool("TestVecOps"), "TestVecOps failed in mode " + std::to_string(static_cast<int>(mode)));

    DcObj obj;
    g_dcCalls = 0;
    asIScriptFunction* dcFn = mod->GetFunctionByName("TestDirectCalls");
    Require(dcFn != nullptr, "find TestDirectCalls");
    int dcRet = 0;
    for (int w = 0; w < 8; ++w) {
        obj.base = 7;
        auto dcRes = pool.ExecuteFunction(
            *dcFn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, &obj); },
            [&](asIScriptContext& c) { dcRet = static_cast<int>(c.GetReturnDWord()); });
        Require(dcRes.status == ExecutionStatus::Ok && dcRet == (7 + 12 + 15 + 23),
                "TestDirectCalls failed dcRet=" + std::to_string(dcRet) + " calls=" + std::to_string(g_dcCalls));
    }
    Require(g_dcCalls >= 8 * 8, "TestDirectCalls missing native calls: " + std::to_string(g_dcCalls));

    asIScriptFunction* excFn = mod->GetFunctionByName("TestDirectExc");
    auto excRes = pool.ExecuteFunction(*excFn, 1, false);
    Require(excRes.status == ExecutionStatus::Exception &&
                excRes.diagnostic.find("direct_native_test_exception") != std::string::npos,
            "TestDirectExc did not propagate exception: " + excRes.diagnostic);

    asIScriptFunction* osrFn = mod->GetFunctionByName("TestOsrLoop");
    int osrRet = 0;
    auto osrRes = pool.ExecuteFunction(
        *osrFn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 1000); },
        [&](asIScriptContext& c) { osrRet = static_cast<int>(c.GetReturnDWord()); });
    Require(osrRes.status == ExecutionStatus::Ok && osrRet == 3500, "TestOsrLoop failed ret=" + std::to_string(osrRet));

    if (mode == JitMode::SafeFast) {
        pool.UpdateBudget(50, 2000);
        asIScriptFunction* infFn = mod->GetFunctionByName("TestInfiniteLoop");
        auto infRes = pool.ExecuteFunction(*infFn, 1, false);
        Require(infRes.status == ExecutionStatus::Timeout,
                "TestInfiniteLoop expected Timeout, got " + infRes.diagnostic);
        pool.UpdateBudget(200, 100000);

        const JitStats st = jit.GetStats();
        std::cout << "[stage15_jit_opt_tests] SafeFast stats: " << jit.FormatStatus() << "\n";
        Require(st.osrUpgrades > 0, "expected osr_upgrades > 0 in SafeFast");
        Require(st.directNativeCalls > 0, "expected direct_native > 0 in SafeFast");
        Require(st.intrinsicHits > 0, "expected intrinsics > 0 in SafeFast");
    }

    pool.SetFastJitPolicy(true, mode == JitMode::SafeFast);
    asIScriptFunction* fastFn = mod->GetFunctionByName("TestVoidFast");
    Require(fastFn != nullptr, "find TestVoidFast");
    for (int i = 0; i < 1000; ++i) {
        Require(pool.ExecuteVoidNoArgFast(*fastFn, nullptr, 1) == ExecutionStatus::Ok, "ExecuteVoidNoArgFast");
    }
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kFastIters = 10000;
    for (int i = 0; i < kFastIters; ++i) {
        pool.ExecuteVoidNoArgFast(*fastFn, nullptr, 1);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double nsPerCall =
        std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(kFastIters);
    std::cout << "[stage15_jit_opt_tests] mode=" << static_cast<int>(mode) << " fast_void_ns=" << nsPerCall
              << " fast_entries=" << jit.GetStats().fastEntries << "\n";

    eng->DiscardModule("s15_test");
    pool.RunBoundedGC();
    pool.DetachCallbacks();
    pool.DrainAndRelease();
    const int rem = eng->ShutDownAndRelease();
    Require(rem == 0, "remaining refs after shutdown: " + std::to_string(rem));
    jit.ResetAfterEngineShutdown();
    const JitStats endSt = jit.GetStats();
    Require(endSt.compiledFunctions == endSt.releasedFunctions,
            "compiled != released: " + std::to_string(endSt.compiledFunctions) + " vs " +
                std::to_string(endSt.releasedFunctions));
}

struct MockRawEv {
    float health = 100.0f;
    Vec3Value origin{1.0f, 2.0f, 3.0f};
    Vec3Value velocity{10.0f, 20.0f, 30.0f};
};

struct MockEvState {
    std::uint64_t liveEpoch = 1;
    int freeFlag = 0;
    int serial = 1;
    std::uint8_t isLoading = 0;
    MockRawEv raw;
};

struct MockEvWrap {
    int refCount = 1;
    MockRawEv* rawPtr = nullptr;
    const std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 1;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 1;
    const std::uint8_t* isLoadingPtr = nullptr;

    void AddRef() {
        ++refCount;
    }
    void Release() {
        if (--refCount == 0) {
            delete this;
        }
    }
    bool IsValidRead() const noexcept {
        return rawPtr != nullptr && liveEpochPtr != nullptr && *liveEpochPtr == cachedEpoch && liveFreePtr != nullptr &&
               *liveFreePtr == 0 && liveSerialPtr != nullptr && *liveSerialPtr == cachedSerial;
    }
    bool IsValidWrite() const noexcept {
        return IsValidRead() && (isLoadingPtr == nullptr || *isLoadingPtr == 0);
    }
    float GetHealth() const noexcept {
        return IsValidRead() ? rawPtr->health : 0.0f;
    }
    void SetHealth(float v) noexcept {
        if (IsValidWrite()) {
            rawPtr->health = v;
        }
    }
    Vec3Value GetOrigin() const noexcept {
        return IsValidRead() ? rawPtr->origin : Vec3Value{};
    }
    void SetOrigin(const Vec3Value& v) noexcept {
        if (IsValidWrite()) {
            rawPtr->origin = v;
        }
    }
    Vec3Value GetVelocity() const noexcept {
        return IsValidRead() ? rawPtr->velocity : Vec3Value{};
    }
};

void TestEntVarsHoistedLoop(JitMode mode) {
    asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(eng != nullptr, "ev create engine");
    eng->SetMessageCallback(asFUNCTION(+[](const asSMessageInfo* msg, void*) {
                                if (msg != nullptr) {
                                    std::cerr << "[as][ev] " << (msg->section ? msg->section : "") << ":" << msg->row
                                              << ":" << msg->col << ": " << (msg->message ? msg->message : "") << "\n";
                                }
                            }),
                            nullptr, asCALL_CDECL);
    RegisterStdString(eng);
    RegisterScriptArray(eng, true);

    std::string err;
    Require(RegisterVectorAndMath(*eng, err) >= 0, "ev RegisterVectorAndMath: " + err);
    Require(eng->RegisterObjectType("entvars_t", 0, asOBJ_REF) >= 0, "ev type");
    Require(eng->RegisterObjectBehaviour("entvars_t", asBEHAVE_ADDREF, "void f()", asMETHOD(MockEvWrap, AddRef),
                                         asCALL_THISCALL) >= 0,
            "ev addref");
    Require(eng->RegisterObjectBehaviour("entvars_t", asBEHAVE_RELEASE, "void f()", asMETHOD(MockEvWrap, Release),
                                         asCALL_THISCALL) >= 0,
            "ev release");
    Require(eng->RegisterObjectMethod("entvars_t", "float get_health() const property", asMETHOD(MockEvWrap, GetHealth),
                                      asCALL_THISCALL) >= 0,
            "ev get_health");
    Require(eng->RegisterObjectMethod("entvars_t", "void set_health(float) property", asMETHOD(MockEvWrap, SetHealth),
                                      asCALL_THISCALL) >= 0,
            "ev set_health");
    Require(eng->RegisterObjectMethod("entvars_t", "Vector get_origin() const property",
                                      asMETHOD(MockEvWrap, GetOrigin), asCALL_THISCALL) >= 0,
            "ev get_origin");
    Require(eng->RegisterObjectMethod("entvars_t", "void set_origin(const Vector &in) property",
                                      asMETHOD(MockEvWrap, SetOrigin), asCALL_THISCALL) >= 0,
            "ev set_origin");
    Require(eng->RegisterObjectMethod("entvars_t", "Vector get_velocity() const property",
                                      asMETHOD(MockEvWrap, GetVelocity), asCALL_THISCALL) >= 0,
            "ev get_velocity");

    ScriptJitManager jit;
    JitIntrinsicDescriptors descs;
    FillVec3JitDescriptors(descs.vec3, descs.podCtors);
    FillMathJitDescriptors(descs.mathIntrinsics);
    descs.directNativeNoThrow = true;
    auto& ev = descs.entVars;
    ev.typeName = "entvars_t";
    ev.rawPtrOffset = offsetof(MockEvWrap, rawPtr);
    ev.liveEpochPtrOffset = offsetof(MockEvWrap, liveEpochPtr);
    ev.cachedEpochOffset = offsetof(MockEvWrap, cachedEpoch);
    ev.liveFreePtrOffset = offsetof(MockEvWrap, liveFreePtr);
    ev.liveSerialPtrOffset = offsetof(MockEvWrap, liveSerialPtr);
    ev.cachedSerialOffset = offsetof(MockEvWrap, cachedSerial);
    ev.isLoadingPtrOffset = offsetof(MockEvWrap, isLoadingPtr);
    ev.refCountOffset = offsetof(MockEvWrap, refCount);
    ev.inlineRefcount = true;
    ev.fields = {
        {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(MockRawEv, health)},
        {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(MockRawEv, health)},
        {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(MockRawEv, origin)},
        {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(MockRawEv, origin)},
        {"get_velocity", jit::EntVarsFieldKind::VecGet, offsetof(MockRawEv, velocity)},
    };
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    opts.eager = true;
    opts.eagerTier2 = true;
    opts.enableTieredOsr = false;
    opts.hitsBeforeCompile = 0;
    Require(jit.Attach(*eng, opts, err, &descs), "ev attach jit: " + err);

    MinimalHost host;
    ScriptContextPool pool;
    BudgetConfig bcfg;
    bcfg.budgetMs = 200;
    bcfg.budgetSteps = 200000;
    Require(pool.Attach(*eng, host, bcfg, err), "ev attach pool: " + err);

    const char* src = R"(
float TestForHoist(entvars_t@ pev, int n) {
    float acc = 0.0f;
    for (int i = 0; i < n; ++i) {
        Vector orig = pev.origin;
        Vector vel = pev.velocity;
        Vector next = orig + vel * 0.1f;
        pev.origin = next;
        pev.health = pev.health + 1.0f;
        acc += pev.health + next.x;
    }
    return acc;
}

float TestWhileHoist(entvars_t@ pev, int n) {
    float acc = 0.0f;
    int i = 0;
    while (i < n) {
        pev.health = pev.health + 2.0f;
        acc += pev.health;
        ++i;
    }
    return acc;
}

float TestAliasedHoist(entvars_t@ a, entvars_t@ b, int n) {
    float acc = 0.0f;
    for (int i = 0; i < n; ++i) {
        a.health = float(i + 1) * 5.0f;
        acc += b.health;
    }
    return acc;
}
)";

    asIScriptModule* mod = eng->GetModule("s15_ev", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("s15_ev", src) >= 0, "ev add section");
    Require(mod->Build() >= 0, "ev build");
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ev reset globals");

    auto makeWrap = [](MockEvState& s) {
        auto* w = new MockEvWrap();
        w->rawPtr = &s.raw;
        w->liveEpochPtr = &s.liveEpoch;
        w->cachedEpoch = s.liveEpoch;
        w->liveFreePtr = &s.freeFlag;
        w->liveSerialPtr = &s.serial;
        w->cachedSerial = s.serial;
        w->isLoadingPtr = &s.isLoading;
        return w;
    };

    {
        MockEvState s;
        MockEvWrap* w = makeWrap(s);
        asIScriptFunction* fn = mod->GetFunctionByName("TestForHoist");
        float out = 0.0f;
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgDWord(1, 5);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok && std::fabs(out - 535.0f) < 1e-3f &&
                    std::fabs(s.raw.health - 105.0f) < 1e-3f && std::fabs(s.raw.origin.x - 6.0f) < 1e-3f,
                "TestForHoist failed out=" + std::to_string(out) + " hp=" + std::to_string(s.raw.health) +
                    " ox=" + std::to_string(s.raw.origin.x));
        w->Release();
    }

    {
        MockEvState s;
        MockEvWrap* w = makeWrap(s);
        asIScriptFunction* fn = mod->GetFunctionByName("TestWhileHoist");
        float out = 0.0f;
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgDWord(1, 4);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok && std::fabs(out - 420.0f) < 1e-3f &&
                    std::fabs(s.raw.health - 108.0f) < 1e-3f,
                "TestWhileHoist failed out=" + std::to_string(out));
        w->Release();
    }

    if (mode == JitMode::SafeFast) {
        MockEvState s;
        MockEvWrap* w = makeWrap(s);
        s.serial = 2;
        asIScriptFunction* fn = mod->GetFunctionByName("TestForHoist");
        float out = -1.0f;
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgDWord(1, 5);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok && std::fabs(out - 0.0f) < 1e-4f &&
                    std::fabs(s.raw.health - 100.0f) < 1e-4f && std::fabs(s.raw.origin.x - 1.0f) < 1e-4f,
                "TestForHoist stale serial failed out=" + std::to_string(out));
        w->Release();
    }

    if (mode == JitMode::SafeFast) {
        MockEvState s;
        MockEvWrap* w = makeWrap(s);
        s.isLoading = 1;
        asIScriptFunction* fn = mod->GetFunctionByName("TestForHoist");
        float out = 0.0f;
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgDWord(1, 4);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        // Reads succeed (health=100, origin.x+vel.x*0.1=2.0), writes blocked during load.
        Require(res.status == ExecutionStatus::Ok && std::fabs(out - 408.0f) < 1e-3f &&
                    std::fabs(s.raw.health - 100.0f) < 1e-4f && std::fabs(s.raw.origin.x - 1.0f) < 1e-4f,
                "TestForHoist isLoading guard failed out=" + std::to_string(out) +
                    " hp=" + std::to_string(s.raw.health) + " ox=" + std::to_string(s.raw.origin.x));
        w->Release();
    }

    {
        MockEvState s;
        MockEvWrap* w = makeWrap(s);
        asIScriptFunction* fn = mod->GetFunctionByName("TestAliasedHoist");
        float out = 0.0f;
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgObject(1, w);
                c.SetArgDWord(2, 4);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok && std::fabs(out - 50.0f) < 1e-3f,
                "TestAliasedHoist failed out=" + std::to_string(out));
        w->Release();
    }

    const JitStats st = jit.GetStats();
    std::cout << "[stage15_jit_opt_tests] ev_hoist mode=" << static_cast<int>(mode)
              << " hoisted_guards=" << st.hoistedGuards << " tier2=" << st.tier2Functions << "\n";
    Require(st.hoistedGuards >= 2, "expected hoisted_guards >= 2, got " + std::to_string(st.hoistedGuards));

    eng->DiscardModule("s15_ev");
    pool.RunBoundedGC();
    pool.DetachCallbacks();
    pool.DrainAndRelease();
    const int rem = eng->ShutDownAndRelease();
    Require(rem == 0, "ev remaining refs after shutdown: " + std::to_string(rem));
    jit.ResetAfterEngineShutdown();
    const JitStats endSt = jit.GetStats();
    Require(endSt.compiledFunctions == endSt.releasedFunctions,
            "ev compiled != released: " + std::to_string(endSt.compiledFunctions) + " vs " +
                std::to_string(endSt.releasedFunctions));
}

} // namespace hl::scripting::tests::stage15_opt

int main() {
    using namespace hl::scripting;
    using namespace hl::scripting::tests::stage15_opt;
    std::cout << "[stage15_jit_opt_tests] backend=" << ScriptJitManager::BackendName() << "\n";
    TestVectorAndMathAndDirectCalls(JitMode::SafeFast);
    TestVectorAndMathAndDirectCalls(JitMode::MaxPerf);
    TestEntVarsHoistedLoop(JitMode::SafeFast);
    TestEntVarsHoistedLoop(JitMode::MaxPerf);
    std::cout << "[stage15_jit_opt_tests] ALL PASS\n";
    return 0;
}

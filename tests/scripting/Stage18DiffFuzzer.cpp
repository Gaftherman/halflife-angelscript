#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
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

namespace hl::scripting::tests::stage18_fuzz {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage18_diff_fuzzer] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct TraceRecord {
    int tag = 0;
    int val = 0;
    std::uint32_t fbits = 0;

    bool operator==(const TraceRecord& o) const noexcept {
        return tag == o.tag && val == o.val && fbits == o.fbits;
    }
};

struct RunOutcome {
    ExecutionStatus status = ExecutionStatus::Ok;
    std::int32_t retI32 = 0;
    std::uint32_t retF32Bits = 0;
    int remainingRefs = 0;
    std::vector<TraceRecord> trace;
    std::size_t compiledFuncs = 0;
    std::size_t tier2Funcs = 0;
    std::uint64_t thinEntries = 0;
    std::size_t picSites = 0;
    std::size_t inlinedCallees = 0;
    std::uint64_t autoPromotions = 0;
};

std::vector<TraceRecord> g_activeTrace;
int g_callbackCounter = 0;

std::uint32_t FloatBits(float v) noexcept {
    std::uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    return b;
}

bool FloatClassEq(std::uint32_t a, std::uint32_t b, bool strictSignZero) noexcept {
    float fa = 0.0f;
    float fb = 0.0f;
    std::memcpy(&fa, &a, sizeof(fa));
    std::memcpy(&fb, &b, sizeof(fb));
    if (std::isnan(fa) && std::isnan(fb)) {
        return true;
    }
    if (strictSignZero) {
        return a == b;
    }
    if (fa == fb) {
        return true;
    }
    const float diff = std::fabs(fa - fb);
    return diff <= 1e-4f * std::max(1.0f, std::max(std::fabs(fa), std::fabs(fb)));
}

void FuzzTrace(int tag, int val, float fv) noexcept {
    ++g_callbackCounter;
    if (g_activeTrace.size() < 256) {
        g_activeTrace.push_back(TraceRecord{tag, val, FloatBits(fv)});
    }
}

void FuzzMutateArray(CScriptArray* arr, int mode) {
    if (arr == nullptr) {
        return;
    }
    if (mode == 1 && arr->GetSize() > 0) {
        arr->RemoveLast();
    } else if (mode == 2) {
        int extra = 17;
        arr->InsertLast(&extra);
    }
    arr->Release();
}

class FuzzHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string&) noexcept override {}
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "fuzz";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 8;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 500;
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
        return "fuzz";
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

struct FuzzCase {
    std::uint32_t seed = 0;
    std::string name;
    std::string source;
    std::string entryName = "Entry";
    int argN = 0;
    float argF = 0.0f;
    int warmupCalls = 8;
    bool strictSignZero = false;
    bool expectException = false;
    bool exerciseReload = false;
    bool isFloatRet = false;
};

FuzzCase MakeGeneratedCase(std::uint32_t seed, int idx, bool renamedVariant) {
    std::mt19937 rng(seed ^ (static_cast<std::uint32_t>(idx) * 2654435761u));
    FuzzCase fc;
    fc.seed = seed;
    const int family = idx % 8;
    const std::string pfx = renamedVariant ? "rm_" : "";
    fc.entryName = pfx + "Entry";
    const int edgeSizes[] = {0, 1, 2, 7, 16, 63, 64, 65, 499, 500, 501, 999, 1000, 1001};
    const int pickSize = edgeSizes[rng() % (sizeof(edgeSizes) / sizeof(edgeSizes[0]))];
    const int cA = static_cast<int>((rng() % 13) + 1);
    const int cB = static_cast<int>((rng() % 11) - 5);
    const float fA = static_cast<float>((static_cast<int>(rng() % 17) - 8)) * 0.25f;
    fc.argN = (family == 3) ? std::min(pickSize, 256) : std::min(pickSize, 128);
    fc.argF = fA;
    fc.warmupCalls = 18;
    fc.exerciseReload = ((idx % 16) == 7);

    std::ostringstream os;
    if (renamedVariant) {
        os << "int unused_decl_" << idx << " = " << cA << ";\n";
    }
    if (family == 0) {
        fc.name = "loop_arith_" + std::to_string(idx);
        os << "int " << pfx << "Entry(int n, float f) {\n"
           << "  int acc = " << cB << ";\n"
           << "  for (int i = 0; i < n; ++i) {\n"
           << "    int t = (i * " << cA << ") ^ (acc & 31);\n"
           << "    if ((i & 3) == 0) acc += t;\n"
           << "    else acc -= (t >> 1);\n"
           << "  }\n"
           << "  if (n > 0) FuzzTrace(1, acc, f);\n"
           << "  return acc;\n"
           << "}\n";
    } else if (family == 1) {
        fc.name = "poly_dispatch_" + std::to_string(idx);
        const int numClasses = 1 + static_cast<int>(rng() % 5);
        os << "class " << pfx << "Base { int v; int " << pfx << "Step(int x) { return v + x; } }\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "class " << pfx << "Sub" << k << " : " << pfx << "Base { int " << pfx << "Step(int x) override { "
               << "v += (x & 7) + " << (k + 1) << "; return v * " << (k + 2) << "; } }\n";
        }
        os << "int " << pfx << "Entry(int n, float f) {\n"
           << "  array<" << pfx << "Base@> arr;\n"
           << "  arr.resize(" << numClasses << ");\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "  @" << "arr[" << k << "] = " << pfx << "Sub" << k << "();\n";
        }
        os << "  int s = 0;\n"
           << "  for (int i = 0; i < n; ++i) {\n"
           << "    " << pfx << "Base@ b = arr[i % " << numClasses << "];\n"
           << "    s += b." << pfx << "Step(i);\n"
           << "  }\n"
           << "  FuzzTrace(2, s, f);\n"
           << "  return s;\n"
           << "}\n";
    } else if (family == 2) {
        fc.name = "array_mut_" + std::to_string(idx);
        const int mutMode = static_cast<int>(rng() % 3);
        os << "int " << pfx << "Entry(int n, float f) {\n"
           << "  array<int> a;\n"
           << "  for (int i = 0; i < (n < 16 ? n : 16); ++i) a.insertLast(i * " << cA << ");\n"
           << "  int s = 0;\n"
           << "  for (int i = 0; i < int(a.length()); ++i) {\n"
           << "    s += a[i];\n"
           << "    if (i == 2) FuzzMutateArray(a, " << mutMode << ");\n"
           << "  }\n"
           << "  FuzzTrace(3, s, float(a.length()));\n"
           << "  return s + int(a.length()) * 13;\n"
           << "}\n";
    } else if (family == 3) {
        fc.name = "vec_float_edges_" + std::to_string(idx);
        fc.isFloatRet = true;
        os << "float " << pfx << "Entry(int n, float f) {\n"
           << "  Vector p(f, float(" << cB << ") * 0.5f, 1.0f);\n"
           << "  Vector v(0.25f, -0.125f, 0.5f);\n"
           << "  float acc = 0.0f;\n"
           << "  for (int i = 0; i < n; ++i) {\n"
           << "    p = p + v * 0.5f;\n"
           << "    acc += p.DotProduct(v);\n"
           << "  }\n"
           << "  FuzzTrace(4, n, acc);\n"
           << "  return acc;\n"
           << "}\n";
    } else if (family == 4) {
        fc.name = "ref_alias_swap_" + std::to_string(idx);
        os << "class " << pfx << "Node { int id; " << pfx << "Node@ next; " << pfx << "Node(int x) { id = x; } }\n"
           << "int " << pfx << "Entry(int n, float f) {\n"
           << "  " << pfx << "Node@ a = " << pfx << "Node(" << cA << ");\n"
           << "  " << pfx << "Node@ b = " << pfx << "Node(" << (cA + 7) << ");\n"
           << "  @a.next = b;\n"
           << "  @a = a.next;\n"
           << "  int s = a.id;\n"
           << "  for (int i = 0; i < (n < 8 ? n : 8); ++i) s += a.id + i;\n"
           << "  @a = null;\n"
           << "  @b = null;\n"
           << "  FuzzTrace(5, s, f);\n"
           << "  return s;\n"
           << "}\n";
    } else if (family == 5) {
        fc.name = "thin_method_" + std::to_string(idx);
        os << "class " << pfx << "Counter { int v; void " << pfx << "Tick() { v += " << cA << "; } }\n"
           << "int " << pfx << "Entry(int n, float f) {\n"
           << "  " << pfx << "Counter c;\n"
           << "  for (int i = 0; i < (n < 32 ? n : 32); ++i) c." << pfx << "Tick();\n"
           << "  FuzzTrace(6, c.v, f);\n"
           << "  return c.v;\n"
           << "}\n";
    } else if (family == 6) {
        fc.name = "float_minmax_zero_" + std::to_string(idx);
        fc.isFloatRet = true;
        fc.strictSignZero = false;
        const int lo = (rng() & 1) ? 2 : -2;
        const int hi = (rng() & 1) ? 1 : 3;
        os << "float " << pfx << "Entry(int n, float f) {\n"
           << "  float x = (n == 0) ? -0.0f : f;\n"
           << "  float y = sqrt(x);\n"
           << "  float z = clamp(x, " << lo << ".0f, " << hi << ".0f);\n"
           << "  FuzzTrace(7, n, z);\n"
           << "  return y + z;\n"
           << "}\n";
    } else {
        fc.name = "oob_or_div_guard_" + std::to_string(idx);
        const bool doOob = (idx & 1) == 0;
        fc.expectException = true;
        fc.argN = 0;
        fc.warmupCalls = 0;
        if (doOob) {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  array<int> a;\n"
               << "  FuzzTrace(8, 1, f);\n"
               << "  return a[n];\n"
               << "}\n";
        } else {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  FuzzTrace(8, 2, f);\n"
               << "  return 100 / n;\n"
               << "}\n";
        }
    }
    fc.source = os.str();
    return fc;
}

RunOutcome ExecuteCase(const FuzzCase& fc, JitMode mode) {
    RunOutcome out;
    FuzzHost host;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(engine != nullptr, "asCreateScriptEngine failed");
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    std::string err;
    Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath failed");
    Require(engine->RegisterGlobalFunction("void FuzzTrace(int, int, float)", asFUNCTION(FuzzTrace), asCALL_CDECL) >= 0,
            "FuzzTrace");
    Require(engine->RegisterGlobalFunction("void FuzzMutateArray(array<int>@, int)", asFUNCTION(FuzzMutateArray),
                                           asCALL_CDECL) >= 0,
            "FuzzMutateArray");

    ScriptContextPool pool;
    Require(pool.Attach(*engine, host, BudgetConfig{500, 5000000ULL, 16, 16}, err), "pool.Attach");
    ScriptJitManager jit;
    JitIntrinsicDescriptors desc;
    FillVec3JitDescriptors(desc.vec3, desc.podCtors);
    FillMathJitDescriptors(desc.mathIntrinsics);
    desc.directNativeNoThrow = true;
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    Require(jit.Attach(*engine, opts, err, &desc), "jit.Attach");
    pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off,
                          mode == JitMode::SafeFast || mode == JitMode::AdaptiveAuto);

    auto runOnce = [&](asIScriptModule* mod, bool captureTrace) -> ExecutionStatus {
        asIScriptFunction* fn = mod->GetFunctionByName(fc.entryName.c_str());
        Require(fn != nullptr, "Missing entry " + fc.entryName + " in " + fc.name);
        if (captureTrace) {
            g_activeTrace.clear();
            g_callbackCounter = 0;
        }
        auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgDWord(0, static_cast<asDWORD>(fc.argN));
                c.SetArgFloat(1, fc.argF);
            },
            [&](asIScriptContext& c) {
                if (captureTrace) {
                    if (fc.isFloatRet) {
                        out.retF32Bits = FloatBits(c.GetReturnFloat());
                    } else {
                        out.retI32 = static_cast<std::int32_t>(c.GetReturnDWord());
                    }
                }
            });
        return res.status;
    };

    asIScriptModule* mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
            "Build failed for " + fc.name + ":\n" + fc.source);
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ResetGlobalVars failed");

    for (int w = 0; w < fc.warmupCalls; ++w) {
        (void)runOnce(mod, false);
    }
    if (fc.exerciseReload) {
        engine->DiscardModule("fuzz_mod");
        mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
        Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
                "Reload build failed for " + fc.name);
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "Reload ResetGlobalVars failed");
        for (int w = 0; w < 4; ++w) {
            (void)runOnce(mod, false);
        }
    }

    out.status = runOnce(mod, true);
    out.trace = g_activeTrace;
    const JitStats st = jit.GetStats();
    out.compiledFuncs = st.compiledFunctions;
    out.tier2Funcs = st.tier2Functions;
    out.thinEntries = st.thinEntries;
    out.picSites = st.picSites;
    out.inlinedCallees = st.inlinedCallees;
    out.autoPromotions = st.autoPromotions;

    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    out.remainingRefs = 0;
    return out;
}

void DumpFailure(const std::string& dumpDir, const FuzzCase& fc, JitMode mode, const RunOutcome& ref,
                 const RunOutcome& got, const std::string& reason) {
    if (dumpDir.empty()) {
        return;
    }
    std::filesystem::create_directories(dumpDir);
    std::ofstream out(std::filesystem::path(dumpDir) /
                      (fc.name + "_m" + std::to_string(static_cast<int>(mode)) + ".txt"));
    out << "case=" << fc.name << "\nseed=" << fc.seed << "\nmode=" << static_cast<int>(mode) << "\nreason=" << reason
        << "\nargN=" << fc.argN << "\nargF=" << fc.argF << "\nref_status=" << static_cast<int>(ref.status)
        << "\ngot_status=" << static_cast<int>(got.status) << "\n---SOURCE---\n"
        << fc.source;
}

void VerifyParity(const FuzzCase& fc, JitMode mode, const RunOutcome& ref, const RunOutcome& got,
                  const std::string& dumpDir) {
    auto fail = [&](const std::string& msg) {
        DumpFailure(dumpDir, fc, mode, ref, got, msg);
        Require(false, fc.name + " mode=" + std::to_string(static_cast<int>(mode)) + ": " + msg);
    };
    if (ref.status != got.status) {
        fail("status mismatch ref=" + std::to_string(static_cast<int>(ref.status)) +
             " got=" + std::to_string(static_cast<int>(got.status)));
    }
    if (ref.trace.size() != got.trace.size()) {
        fail("trace len mismatch ref=" + std::to_string(ref.trace.size()) + " got=" + std::to_string(got.trace.size()));
    }
    for (std::size_t i = 0; i < ref.trace.size(); ++i) {
        if (ref.trace[i].tag != got.trace[i].tag || ref.trace[i].val != got.trace[i].val ||
            !FloatClassEq(ref.trace[i].fbits, got.trace[i].fbits, fc.strictSignZero)) {
            fail("trace divergence at step " + std::to_string(i));
        }
    }
    if (ref.status == ExecutionStatus::Ok) {
        if (fc.isFloatRet) {
            if (!FloatClassEq(ref.retF32Bits, got.retF32Bits, fc.strictSignZero)) {
                fail("float return mismatch");
            }
        } else if (ref.retI32 != got.retI32) {
            fail("int return mismatch ref=" + std::to_string(ref.retI32) + " got=" + std::to_string(got.retI32));
        }
    }
}

} // namespace hl::scripting::tests::stage18_fuzz

int main(int argc, char** argv) {
    using namespace hl::scripting;
    using namespace hl::scripting::tests::stage18_fuzz;
    int count = 64;
    std::uint32_t seed = 0x518F0021u;
    std::string dumpDir;
    bool checkFastPath = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--count" && i + 1 < argc) {
            count = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--seed" && i + 1 < argc) {
            seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "--dump-failure" && i + 1 < argc) {
            dumpDir = argv[++i];
        } else if (arg == "--no-fast-path-check") {
            checkFastPath = false;
        }
    }

    std::size_t totalCompiledM1 = 0;
    std::size_t totalCompiledM2 = 0;
    std::size_t totalCompiledM3 = 0;
    int metamorphicChecks = 0;

    for (int i = 0; i < count; ++i) {
        const FuzzCase fc = MakeGeneratedCase(seed, i, false);
        const RunOutcome ref = ExecuteCase(fc, JitMode::Off);
        const RunOutcome r1 = ExecuteCase(fc, JitMode::SafeFast);
        const RunOutcome r2 = ExecuteCase(fc, JitMode::MaxPerf);
        const RunOutcome r3 = ExecuteCase(fc, JitMode::AdaptiveAuto);
        VerifyParity(fc, JitMode::SafeFast, ref, r1, dumpDir);
        VerifyParity(fc, JitMode::MaxPerf, ref, r2, dumpDir);
        VerifyParity(fc, JitMode::AdaptiveAuto, ref, r3, dumpDir);
        totalCompiledM1 += r1.compiledFuncs;
        totalCompiledM2 += r2.compiledFuncs;
        totalCompiledM3 += r3.compiledFuncs;

        // Metamorphic renaming + dead-declaration check on every 8th case.
        if ((i % 8) == 0) {
            const FuzzCase meta = MakeGeneratedCase(seed, i, true);
            const RunOutcome mr2 = ExecuteCase(meta, JitMode::MaxPerf);
            VerifyParity(meta, JitMode::MaxPerf, ref, mr2, dumpDir);
            ++metamorphicChecks;
        }
    }

    if (checkFastPath) {
        Require(totalCompiledM1 > 0 && totalCompiledM2 > 0 && totalCompiledM3 > 0,
                "Silent interpreter-only pass detected in stage18_diff_fuzzer");
    }

    std::cout << "[stage18_diff_fuzzer] PASS cases=" << count << " seed=" << seed
              << " metamorphic=" << metamorphicChecks << " compiled_m1=" << totalCompiledM1
              << " compiled_m2=" << totalCompiledM2 << " compiled_m3=" << totalCompiledM3 << "\n";
    return 0;
}

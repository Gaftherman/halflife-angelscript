#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>
#include <weakref/weakref.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting::tests::stage18_fuzz {

constexpr const char* kGeneratorRevision = "s18.8-v2";
constexpr int kNumFamilies = 8;
constexpr int kSubcasesPerFamily = 2;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage18_diff_fuzzer] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

enum class FloatRule : int {
    ExactBits = 0,
    SignedZeroExact = 1,
    NanCanonical = 2,
    UlpTolerance = 3,
};

enum class ExcCategory : int {
    None = 0,
    DivideByZero = 1,
    IndexOutOfBounds = 2,
    NullPointerAccess = 3,
    ScriptException = 4,
    Other = 5,
};

const char* ExcCategoryName(ExcCategory c) noexcept {
    switch (c) {
    case ExcCategory::None:
        return "None";
    case ExcCategory::DivideByZero:
        return "DivideByZero";
    case ExcCategory::IndexOutOfBounds:
        return "IndexOutOfBounds";
    case ExcCategory::NullPointerAccess:
        return "NullPointerAccess";
    case ExcCategory::ScriptException:
        return "ScriptException";
    default:
        return "Other";
    }
}

ExcCategory ClassifyDiagnostic(const std::string& diag) {
    if (diag.empty()) {
        return ExcCategory::None;
    }
    if (diag.find("Divide by zero") != std::string::npos) {
        return ExcCategory::DivideByZero;
    }
    if (diag.find("Index out of bounds") != std::string::npos) {
        return ExcCategory::IndexOutOfBounds;
    }
    if (diag.find("Null pointer access") != std::string::npos) {
        return ExcCategory::NullPointerAccess;
    }
    if (diag.find("Exception") != std::string::npos) {
        return ExcCategory::ScriptException;
    }
    return ExcCategory::Other;
}

int ExtractDiagnosticLine(const std::string& diag) {
    const std::size_t pos = diag.find("fuzz:");
    if (pos == std::string::npos) {
        return -1;
    }
    const std::size_t lineStart = pos + 5;
    std::size_t end = lineStart;
    while (end < diag.size() && diag[end] >= '0' && diag[end] <= '9') {
        ++end;
    }
    if (end == lineStart) {
        return -1;
    }
    return std::atoi(diag.substr(lineStart, end - lineStart).c_str());
}

struct TraceRecord {
    int step = 0;
    int objId = 0;
    int tag = 0;
    int val = 0;
    std::uint32_t fbits = 0;

    bool operator==(const TraceRecord& o) const noexcept {
        return step == o.step && objId == o.objId && tag == o.tag && val == o.val && fbits == o.fbits;
    }
};

struct OwnershipSnapshot {
    int liveTrackedObjs = 0;
    int createdTrackedObjs = 0;
    int destroyedTrackedObjs = 0;
    int shutdownRemainingRefs = -1;
    asUINT gcCurrentSizeBefore = 0;
    asUINT gcCurrentSizeAfter = 0;
    asUINT gcTotalDestroyed = 0;
    asUINT gcTotalDetected = 0;
    std::size_t poolActiveContexts = 0;
    std::uint64_t poolCreated = 0;
    std::uint64_t poolDestroyed = 0;
    bool gcInstrumented = false;
};

struct RunOutcome {
    ExecutionStatus status = ExecutionStatus::Ok;
    ExcCategory excCategory = ExcCategory::None;
    int excLine = -1;
    std::string excDiagnostic;
    std::int32_t retI32 = 0;
    std::uint32_t retF32Bits = 0;
    std::int32_t globalState = 0;
    std::vector<std::int32_t> arraySnapshot;
    std::vector<int> dtorOrder;
    std::vector<TraceRecord> trace;
    OwnershipSnapshot ownership;
    std::size_t compiledFuncs = 0;
    std::size_t tier2Funcs = 0;
    std::size_t fallbackFuncs = 0;
    std::uint64_t thinEntriesDelta = 0;
    std::size_t fastEntriesDelta = 0;
    std::size_t inlinedDelta = 0;
    std::size_t picSitesDelta = 0;
    std::size_t hoistedDelta = 0;
    std::uint64_t guardExitsDelta = 0;
    std::size_t autoPromotionsDelta = 0;
    std::size_t autoDemotionsDelta = 0;
    std::size_t compiledDelta = 0;
};

std::vector<TraceRecord> g_activeTrace;
int g_callbackCounter = 0;
int g_nextLogicalObjId = 1;
int g_liveTrackedObjs = 0;
int g_createdTrackedObjs = 0;
int g_destroyedTrackedObjs = 0;
std::vector<int> g_dtorOrder;

void ResetTraceOnly() {
    g_activeTrace.clear();
    g_callbackCounter = 0;
    g_nextLogicalObjId = 1;
    g_dtorOrder.clear();
}

void ResetHostTracking() {
    ResetTraceOnly();
    g_liveTrackedObjs = 0;
    g_createdTrackedObjs = 0;
    g_destroyedTrackedObjs = 0;
}

struct TrackedObj {
    int refCount = 1;
    int logicalId = 0;
    int value = 0;

    explicit TrackedObj(int v) noexcept : logicalId(g_nextLogicalObjId++), value(v) {
        ++g_liveTrackedObjs;
        ++g_createdTrackedObjs;
    }

    ~TrackedObj() noexcept {
        --g_liveTrackedObjs;
        ++g_destroyedTrackedObjs;
        g_dtorOrder.push_back(logicalId);
    }

    void AddRef() noexcept {
        ++refCount;
    }

    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
};

TrackedObj* TrackedObjFactory(int v) {
    return new TrackedObj(v);
}

std::uint32_t FloatBits(float v) noexcept {
    std::uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    return b;
}

bool FloatClassEq(std::uint32_t a, std::uint32_t b, FloatRule rule) noexcept {
    float fa = 0.0f;
    float fb = 0.0f;
    std::memcpy(&fa, &a, sizeof(fa));
    std::memcpy(&fb, &b, sizeof(fb));
    if (std::isnan(fa) || std::isnan(fb)) {
        return std::isnan(fa) && std::isnan(fb);
    }
    if (rule == FloatRule::ExactBits) {
        return a == b;
    }
    if (rule == FloatRule::SignedZeroExact) {
        if (fa == 0.0f && fb == 0.0f) {
            return (a >> 31) == (b >> 31);
        }
        return fa == fb;
    }
    if (rule == FloatRule::NanCanonical) {
        return fa == fb;
    }
    if (fa == fb) {
        return true;
    }
    const float diff = std::fabs(fa - fb);
    return diff <= 1e-4f * std::max(1.0f, std::max(std::fabs(fa), std::fabs(fb)));
}

void FuzzTrace(int tag, int val, float fv) noexcept {
    ++g_callbackCounter;
    if (g_activeTrace.size() < 512) {
        g_activeTrace.push_back(TraceRecord{g_callbackCounter, 0, tag, val, FloatBits(fv)});
    }
}

void FuzzTraceWrite(int objId, int tag, int val, float fv) noexcept {
    ++g_callbackCounter;
    if (g_activeTrace.size() < 512) {
        g_activeTrace.push_back(TraceRecord{g_callbackCounter, objId, tag, val, FloatBits(fv)});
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

void RegisterTrackedObjType(asIScriptEngine& engine) {
    Require(engine.RegisterObjectType("TrackedObj", 0, asOBJ_REF) >= 0, "Register TrackedObj failed");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_FACTORY, "TrackedObj@ f(int)",
                                           asFUNCTION(TrackedObjFactory), asCALL_CDECL) >= 0,
            "TrackedObj factory");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_ADDREF, "void f()", asMETHOD(TrackedObj, AddRef),
                                           asCALL_THISCALL) >= 0,
            "TrackedObj addref");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_RELEASE, "void f()", asMETHOD(TrackedObj, Release),
                                           asCALL_THISCALL) >= 0,
            "TrackedObj release");
    Require(engine.RegisterObjectProperty("TrackedObj", "int logicalId", asOFFSET(TrackedObj, logicalId)) >= 0,
            "TrackedObj logicalId");
    Require(engine.RegisterObjectProperty("TrackedObj", "int value", asOFFSET(TrackedObj, value)) >= 0,
            "TrackedObj value");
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
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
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
    int budgetMs = 500;
    std::uint64_t budgetSteps = 5000000ULL;
};

struct FuzzCase {
    std::uint32_t seed = 0;
    int caseIndex = 0;
    int family = 0;
    int subcase = 0;
    int transform = 0;
    int lineOffset = 0;
    std::string name;
    std::string source;
    std::string entryName = "Entry";
    int argN = 0;
    int warmupArgN = -1;
    float argF = 0.0f;
    int warmupCalls = 18;
    FloatRule floatRule = FloatRule::ExactBits;
    ExecutionStatus expectedStatus = ExecutionStatus::Ok;
    ExcCategory expectedExcCategory = ExcCategory::None;
    int expectedExcLine = -1;
    bool expectException = false;
    bool exerciseReload = false;
    bool exerciseFailedReload = false;
    bool isFloatRet = false;
    bool checkGlobalsAndArray = true;
};

FuzzCase MakeGeneratedCase(std::uint32_t seed, int idx, int transform) {
    std::mt19937 rng(seed ^ (static_cast<std::uint32_t>(idx) * 2654435761u));
    FuzzCase fc;
    fc.seed = seed;
    fc.caseIndex = idx;
    fc.family = idx % kNumFamilies;
    const int familyPass = idx / kNumFamilies;
    fc.subcase = familyPass % kSubcasesPerFamily;
    const int subPass = familyPass / kSubcasesPerFamily;
    fc.transform = transform;

    const bool renameIds = (transform == 1 || transform == 2 || transform == 3 || transform == 4);
    const bool addDeadDecls = (transform == 2);
    const bool altBranch = (transform == 3);
    const bool reorderPure = (transform == 4);
    const std::string pfx = renameIds ? "rm_" : "";
    fc.entryName = pfx + "Entry";

    const int edgeSizes[] = {0, 1, 2, 7, 16, 63, 64, 65, 499, 500, 501, 999, 1000, 1001};
    const int pickSize = edgeSizes[rng() % (sizeof(edgeSizes) / sizeof(edgeSizes[0]))];
    const int cA = static_cast<int>((rng() % 13) + 1);
    const int cB = static_cast<int>((rng() % 11) - 5);
    const float fA = static_cast<float>((static_cast<int>(rng() % 17) - 8)) * 0.25f;
    fc.argN = (fc.family == 3) ? std::min(pickSize, 256) : std::min(pickSize, 128);
    if (fc.family == 0 || fc.family == 1 || fc.family == 5) {
        if (familyPass == 0) {
            fc.argN = 499;
        } else if (familyPass == 1) {
            fc.argN = 500;
        } else if (familyPass == 2) {
            fc.argN = 501;
        } else if (familyPass == 3) {
            fc.argN = 999;
        } else if (familyPass == 4) {
            fc.argN = 1000;
        } else if (familyPass == 5) {
            fc.argN = 1001;
        }
    }
    fc.argF = fA;
    fc.warmupCalls = 18;
    fc.exerciseReload = ((subPass % 4) == 2);
    fc.exerciseFailedReload = ((subPass % 4) == 3);

    std::ostringstream os;
    int prefixLines = 0;
    os << "int g_state = 0;\n";
    os << "array<int> g_outArr;\n";
    prefixLines += 2;
    if (addDeadDecls) {
        os << "int unused_decl_a_" << idx << " = " << cA << ";\n";
        os << "int unused_decl_b_" << idx << "(int z) { return z + " << (cA + 3) << "; }\n";
        prefixLines += 2;
    }
    fc.lineOffset = prefixLines;

    if (fc.family == 0) {
        fc.name = "loop_arith_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        if (fc.subcase == 0) {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  int acc = " << cB << ";\n"
               << "  int p1 = 0;\n"
               << "  int p2 = 0;\n";
            if (reorderPure) {
                os << "  p2 = n + " << cA << ";\n"
                   << "  p1 = n * 2;\n";
            } else {
                os << "  p1 = n * 2;\n"
                   << "  p2 = n + " << cA << ";\n";
            }
            if (altBranch) {
                os << "  int i = 0;\n"
                   << "  while (i < n) {\n"
                   << "    int t = (i * " << cA << ") ^ (acc & 31);\n"
                   << "    if ((i & 3) != 0) acc -= (t >> 1);\n"
                   << "    else acc += t;\n"
                   << "    if (i < 4) FuzzTraceWrite(0, 10, acc, f);\n"
                   << "    ++i;\n"
                   << "  }\n";
            } else {
                os << "  for (int i = 0; i < n; ++i) {\n"
                   << "    int t = (i * " << cA << ") ^ (acc & 31);\n"
                   << "    if ((i & 3) == 0) acc += t;\n"
                   << "    else acc -= (t >> 1);\n"
                   << "    if (i < 4) FuzzTraceWrite(0, 10, acc, f);\n"
                   << "  }\n";
            }
            os << "  g_state = acc + p1 - p2;\n"
               << "  g_outArr.resize(2); g_outArr[0] = p1; g_outArr[1] = p2;\n"
               << "  if (n > 0) FuzzTrace(1, acc, f);\n"
               << "  return g_state;\n"
               << "}\n";
        } else {
            fc.warmupCalls = 6;
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  int acc = " << cB << ";\n"
               << "  try {\n"
               << "    for (int i = 0; i < n; ++i) acc += (i ^ " << cA << ");\n"
               << "    if (n < 0) { array<int> t; acc += t[0]; }\n"
               << "  } catch {\n"
               << "    acc = -1;\n"
               << "  }\n"
               << "  g_state = acc;\n"
               << "  g_outArr.resize(1); g_outArr[0] = acc;\n"
               << "  FuzzTrace(11, acc, f);\n"
               << "  return acc;\n"
               << "}\n";
        }
    } else if (fc.family == 1) {
        fc.name = "poly_dispatch_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        const int numClasses = (fc.subcase == 0) ? (1 + static_cast<int>(rng() % 3)) : (4 + (subPass & 1));
        os << "class " << pfx << "Base { int v; int " << pfx << "Step(int x) { return v + x; } }\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "class " << pfx << "Sub" << k << " : " << pfx << "Base { int " << pfx << "Step(int x) override { "
               << "v += (x & 7) + " << (k + 1) << "; return v * " << (k + 2) << "; } }\n";
        }
        os << "int " << pfx << "Entry(int n, float f) {\n"
           << "  array<" << pfx << "Base@> arr;\n"
           << "  arr.resize(" << numClasses << ");\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "  @arr[" << k << "] = " << pfx << "Sub" << k << "();\n";
        }
        os << "  int s = 0;\n"
           << "  int limit = (n > 64) ? 64 : n;\n"
           << "  for (int i = 0; i < limit; ++i) {\n"
           << "    int slot = "
           << ((fc.subcase == 0) ? "(i % " + std::to_string(numClasses) + ")"
                                 : "((i * 3) % " + std::to_string(numClasses) + ")")
           << ";\n"
           << "    " << pfx << "Base@ b = arr[slot];\n"
           << "    int r = b." << pfx << "Step(i);\n"
           << "    s += r;\n"
           << "    if (i < 4) FuzzTraceWrite(slot + 1, 20, r, f);\n"
           << "  }\n"
           << "  g_state = s;\n"
           << "  g_outArr.resize(1); g_outArr[0] = s;\n"
           << "  FuzzTrace(2, s, f);\n"
           << "  return s;\n"
           << "}\n";
    } else if (fc.family == 2) {
        fc.name = "array_mut_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        if (fc.subcase == 0) {
            const int mutMode = static_cast<int>(rng() % 3);
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  array<int> a;\n"
               << "  int sz = (n < 16 ? n : 16);\n"
               << "  for (int i = 0; i < sz; ++i) a.insertLast(i * " << cA << ");\n"
               << "  int s = 0;\n"
               << "  for (int i = 0; i < int(a.length()); ++i) {\n"
               << "    s += a[i];\n"
               << "    if (i < 3) FuzzTraceWrite(i + 1, 30, a[i], f);\n"
               << "    if (i == 2) FuzzMutateArray(a, " << mutMode << ");\n"
               << "  }\n"
               << "  g_state = s;\n"
               << "  g_outArr = a;\n"
               << "  FuzzTrace(3, s, float(a.length()));\n"
               << "  return s + int(a.length()) * 13;\n"
               << "}\n";
        } else {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  array<int> a;\n"
               << "  int sz = (n == 0) ? 0 : ((n % 5) + 1);\n"
               << "  for (int i = 0; i < sz; ++i) a.insertLast((i + 1) * " << cA << ");\n"
               << "  int first = (sz > 0) ? a[0] : -1;\n"
               << "  int last = (sz > 0) ? a[sz - 1] : -2;\n"
               << "  g_state = first + last;\n"
               << "  g_outArr = a;\n"
               << "  FuzzTrace(31, first, float(last));\n"
               << "  return g_state;\n"
               << "}\n";
        }
    } else if (fc.family == 3) {
        fc.name = "vec_float_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        fc.isFloatRet = true;
        fc.floatRule = FloatRule::UlpTolerance;
        os << "float " << pfx << "Entry(int n, float f) {\n"
           << "  Vector p(f, float(" << cB << ") * 0.5f, 1.0f);\n"
           << "  Vector v(0.25f, -0.125f, 0.5f);\n"
           << "  float acc = 0.0f;\n"
           << "  for (int i = 0; i < n; ++i) {\n"
           << "    p = p + v * 0.5f;\n"
           << "    acc += p.DotProduct(v);\n"
           << "    if (i < 2) FuzzTraceWrite(1, 40, i, acc);\n"
           << "  }\n"
           << "  g_state = int(acc * 16.0f);\n"
           << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
           << "  FuzzTrace(4, n, acc);\n"
           << "  return acc;\n"
           << "}\n";
    } else if (fc.family == 4) {
        fc.name = "ref_alias_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        if (fc.subcase == 0) {
            os << "class " << pfx << "Node { int id; " << pfx << "Node@ next; " << pfx << "Node(int x) { id = x; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  TrackedObj@ t1 = TrackedObj(" << cA << ");\n"
               << "  TrackedObj@ t2 = TrackedObj(" << (cA + 7) << ");\n"
               << "  " << pfx << "Node@ a = " << pfx << "Node(t1.value);\n"
               << "  " << pfx << "Node@ b = " << pfx << "Node(t2.value);\n"
               << "  @a.next = b;\n"
               << "  @a = a.next;\n"
               << "  int s = a.id;\n"
               << "  for (int i = 0; i < (n < 8 ? n : 8); ++i) { s += a.id + i; FuzzTraceWrite(t2.logicalId, 50, s, "
                  "f); }\n"
               << "  @a = null; @b = null; @t1 = null; @t2 = null;\n"
               << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = s;\n"
               << "  FuzzTrace(5, s, f);\n"
               << "  return s;\n"
               << "}\n";
        } else {
            os << "class " << pfx << "WeakItem { int id; " << pfx << "WeakItem(int x) { id = x; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  TrackedObj@ t1 = TrackedObj(11);\n"
               << "  TrackedObj@ t2 = TrackedObj(22);\n"
               << "  " << pfx << "WeakItem@ o1 = " << pfx << "WeakItem(t1.value);\n"
               << "  " << pfx << "WeakItem@ o2 = " << pfx << "WeakItem(t2.value);\n"
               << "  weakref<" << pfx << "WeakItem> w1(o1);\n"
               << "  weakref<" << pfx << "WeakItem> w2(o2);\n"
               << "  int before = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  @o1 = null; @t1 = null;\n"
               << "  int mid = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  @o2 = null; @t2 = null;\n"
               << "  int after = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  g_state = before * 100 + mid * 10 + after;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(51, g_state, f);\n"
               << "  return g_state;\n"
               << "}\n";
        }
    } else if (fc.family == 5) {
        fc.name = "thin_method_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        os << "class " << pfx << "Counter { int v; void " << pfx << "Tick() { v += " << cA << "; } }\n"
           << "int " << pfx << "Entry(int n, float f) {\n"
           << "  " << pfx << "Counter c;\n"
           << "  int lim = (n < 32 ? n : 32);\n"
           << "  for (int i = 0; i < lim; ++i) c." << pfx << "Tick();\n"
           << "  g_state = c.v;\n"
           << "  g_outArr.resize(1); g_outArr[0] = c.v;\n"
           << "  FuzzTrace(6, c.v, f);\n"
           << "  return c.v;\n"
           << "}\n";
    } else if (fc.family == 6) {
        fc.name = "float_edges_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        fc.isFloatRet = true;
        if (fc.subcase == 0) {
            fc.floatRule = FloatRule::SignedZeroExact;
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  float x = (n == 0) ? -0.0f : ((n & 1) == 0 ? 0.0f : -0.0f);\n"
               << "  g_state = (n & 1);\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(7, n, x);\n"
               << "  return x;\n"
               << "}\n";
        } else {
            fc.floatRule = FloatRule::NanCanonical;
            const int lo = (rng() & 1) ? 2 : -2;
            const int hi = (rng() & 1) ? 1 : 3;
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  float x = (n == 0) ? -1.0f : f;\n"
               << "  float y = sqrt(x);\n"
               << "  float z = clamp(x, " << lo << ".0f, " << hi << ".0f);\n"
               << "  g_state = int(z * 4.0f);\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(71, n, z);\n"
               << "  return y + z;\n"
               << "}\n";
        }
    } else {
        fc.expectException = true;
        fc.expectedStatus = ExecutionStatus::Exception;
        fc.warmupCalls = 18;
        fc.warmupArgN = 1;
        fc.exerciseReload = false;
        fc.exerciseFailedReload = false;
        if (fc.subcase == 0) {
            fc.name = "exc_oob_s0_" + std::to_string(idx);
            fc.expectedExcCategory = ExcCategory::IndexOutOfBounds;
            fc.argN = 0;
            if ((subPass & 1) == 0) {
                fc.expectedExcLine = prefixLines + 5;
                os << "int " << pfx << "Entry(int n, float f) {\n"
                   << "  array<int> a;\n"
                   << "  if (n != 0) { a.resize(2); return a[1]; }\n"
                   << "  FuzzTrace(8, 1, f);\n"
                   << "  return a[n];\n"
                   << "}\n";
            } else {
                fc.expectedExcLine = prefixLines + 7;
                os << "int " << pfx << "Entry(int n, float f) {\n"
                   << "  array<int> a = {1, 2, 3};\n"
                   << "  if (n != 0) return a[0];\n"
                   << "  FuzzMutateArray(a, 1);\n"
                   << "  int idx = int(a.length());\n"
                   << "  FuzzTrace(8, 3, float(idx));\n"
                   << "  return a[idx];\n"
                   << "}\n";
            }
        } else {
            fc.name = "exc_div0_s1_" + std::to_string(idx);
            fc.expectedExcCategory = ExcCategory::DivideByZero;
            fc.expectedExcLine = prefixLines + 4;
            fc.argN = 0;
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  if (n != 0) return 100 / n;\n"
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
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(engine != nullptr, "asCreateScriptEngine failed");
    Require(engine->RegisterGlobalFunction("void FuzzTrace(int, int, float)", asFUNCTION(FuzzTrace), asCALL_CDECL) >= 0,
            "FuzzTrace");
    Require(engine->RegisterGlobalFunction("void FuzzTraceWrite(int, int, int, float)", asFUNCTION(FuzzTraceWrite),
                                           asCALL_CDECL) >= 0,
            "FuzzTraceWrite");
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    RegisterScriptWeakRef(engine);
    RegisterTrackedObjType(*engine);
    Require(engine->RegisterGlobalFunction("void FuzzMutateArray(array<int>@, int)", asFUNCTION(FuzzMutateArray),
                                           asCALL_CDECL) >= 0,
            "FuzzMutateArray");
    std::string err;
    Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath failed");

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
    if (mode == JitMode::AdaptiveAuto) {
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }

    auto captureGlobals = [&](asIScriptModule* mod) {
        if (!fc.checkGlobalsAndArray || mod == nullptr) {
            return;
        }
        const int gsIdx = mod->GetGlobalVarIndexByName("g_state");
        if (gsIdx >= 0) {
            const void* ptr = mod->GetAddressOfGlobalVar(gsIdx);
            if (ptr != nullptr) {
                std::memcpy(&out.globalState, ptr, sizeof(out.globalState));
            }
        }
        const int arrIdx = mod->GetGlobalVarIndexByName("g_outArr");
        if (arrIdx >= 0) {
            const auto* arr = static_cast<const CScriptArray*>(mod->GetAddressOfGlobalVar(arrIdx));
            if (arr != nullptr) {
                out.arraySnapshot.clear();
                for (asUINT i = 0; i < arr->GetSize(); ++i) {
                    const void* elem = arr->At(i);
                    if (elem != nullptr) {
                        std::int32_t v = 0;
                        std::memcpy(&v, elem, sizeof(v));
                        out.arraySnapshot.push_back(v);
                    }
                }
            }
        }
    };

    auto runOnce = [&](asIScriptModule* mod, bool captureTrace) -> ExecutionResult {
        asIScriptFunction* fn = mod->GetFunctionByName(fc.entryName.c_str());
        Require(fn != nullptr, "Missing entry " + fc.entryName + " in " + fc.name);
        if (captureTrace) {
            ResetTraceOnly();
        }
        const int useArgN = (!captureTrace && fc.warmupArgN >= 0) ? fc.warmupArgN : fc.argN;
        return pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgDWord(0, static_cast<asDWORD>(useArgN));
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
    };

    asIScriptModule* mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
            "Build failed for " + fc.name + ":\n" + fc.source);
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ResetGlobalVars failed");

    const JitStats stBefore = jit.GetStats();
    for (int w = 0; w < fc.warmupCalls; ++w) {
        (void)runOnce(mod, false);
        jit.NotifyFrameBoundary();
    }
    if (fc.exerciseFailedReload) {
        asIScriptModule* badMod = engine->GetModule("fuzz_stage_bad", asGM_ALWAYS_CREATE);
        badMod->AddScriptSection("bad", "int broken( @@@ !!!");
        const int badRc = badMod->Build();
        Require(badRc < 0, "Failed reload probe unexpectedly compiled");
        engine->DiscardModule("fuzz_stage_bad");
    }
    if (fc.exerciseReload) {
        pool.DiscardModuleBounded("fuzz_mod");
        pool.RunBoundedGC(4);
        Require(g_liveTrackedObjs == 0, "Warmup/reload leaked TrackedObj before rebuild in " + fc.name +
                                            " live=" + std::to_string(g_liveTrackedObjs));
        mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
        Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
                "Reload build failed for " + fc.name);
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "Reload ResetGlobalVars failed");
        for (int w = 0; w < 6; ++w) {
            (void)runOnce(mod, false);
            jit.NotifyFrameBoundary();
        }
    }

    const ExecutionResult res = runOnce(mod, true);
    const JitStats stAfter = jit.GetStats();

    out.status = res.status;
    out.excDiagnostic = res.diagnostic;
    if (res.status == ExecutionStatus::Exception) {
        out.excCategory = ClassifyDiagnostic(res.diagnostic);
        out.excLine = ExtractDiagnosticLine(res.diagnostic);
    }
    captureGlobals(mod);
    out.trace = g_activeTrace;
    out.dtorOrder = g_dtorOrder;
    out.compiledFuncs = stAfter.compiledFunctions;
    out.tier2Funcs = stAfter.tier2Functions;
    out.fallbackFuncs = stAfter.fallbackFunctions;
    out.compiledDelta = stAfter.compiledFunctions - stBefore.compiledFunctions;
    out.thinEntriesDelta = stAfter.thinEntries - stBefore.thinEntries;
    out.fastEntriesDelta = stAfter.fastEntries - stBefore.fastEntries;
    out.inlinedDelta = stAfter.inlinedCallees - stBefore.inlinedCallees;
    out.picSitesDelta = stAfter.picSites - stBefore.picSites;
    out.hoistedDelta = stAfter.hoistedGuards - stBefore.hoistedGuards;
    out.guardExitsDelta = stAfter.guardExits - stBefore.guardExits;
    out.autoPromotionsDelta = stAfter.autoPromotions - stBefore.autoPromotions;
    out.autoDemotionsDelta = stAfter.autoDemotions - stBefore.autoDemotions;

    out.ownership.gcInstrumented = true;
    engine->GetGCStatistics(&out.ownership.gcCurrentSizeBefore, &out.ownership.gcTotalDestroyed,
                            &out.ownership.gcTotalDetected);
    pool.DiscardModuleBounded("fuzz_mod");
    pool.RunBoundedGC(4);
    engine->GetGCStatistics(&out.ownership.gcCurrentSizeAfter, &out.ownership.gcTotalDestroyed,
                            &out.ownership.gcTotalDetected);
    out.ownership.liveTrackedObjs = g_liveTrackedObjs;
    out.ownership.createdTrackedObjs = g_createdTrackedObjs;
    out.ownership.destroyedTrackedObjs = g_destroyedTrackedObjs;
    const PoolStats ps = pool.GetStats();
    out.ownership.poolActiveContexts = ps.activeContexts;
    out.ownership.poolCreated = ps.totalCreated;
    out.ownership.poolDestroyed = ps.totalDestroyed;

    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    const PoolStats psAfterDrain = pool.GetStats();
    out.ownership.poolActiveContexts = psAfterDrain.activeContexts;
    out.ownership.poolCreated = psAfterDrain.totalCreated;
    out.ownership.poolDestroyed = psAfterDrain.totalDestroyed;
    out.ownership.shutdownRemainingRefs = engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    return out;
}

bool CheckOwnership(const OwnershipSnapshot& ow, std::string& outErr) {
    if (!ow.gcInstrumented) {
        outErr = "GC instrumentation unavailable";
        return false;
    }
    if (ow.shutdownRemainingRefs != 0) {
        outErr = "ShutDownAndRelease returned remaining_refs=" + std::to_string(ow.shutdownRemainingRefs);
        return false;
    }
    if (ow.liveTrackedObjs != 0) {
        outErr = "Leaked TrackedObj count=" + std::to_string(ow.liveTrackedObjs);
        return false;
    }
    if (ow.gcCurrentSizeAfter != 0) {
        outErr = "Uncollected GC objects after bounded GC=" + std::to_string(ow.gcCurrentSizeAfter);
        return false;
    }
    if (ow.poolActiveContexts != 0 || ow.poolCreated != ow.poolDestroyed) {
        outErr = "Pool context leak active=" + std::to_string(ow.poolActiveContexts) +
                 " created=" + std::to_string(ow.poolCreated) + " destroyed=" + std::to_string(ow.poolDestroyed);
        return false;
    }
    return true;
}

bool CheckParityInternal(const FuzzCase& fc, const RunOutcome& ref, const RunOutcome& got, std::string& outReason,
                         bool checkLineMapping) {
    std::string owErr;
    if (!CheckOwnership(ref.ownership, owErr)) {
        outReason = "ref ownership failed: " + owErr;
        return false;
    }
    if (!CheckOwnership(got.ownership, owErr)) {
        outReason = "got ownership failed: " + owErr;
        return false;
    }
    if (fc.expectException) {
        if (ref.status != fc.expectedStatus || ref.excCategory != fc.expectedExcCategory) {
            outReason = std::string("interpreter oracle mismatch expected=") + ExcCategoryName(fc.expectedExcCategory) +
                        " got=" + ExcCategoryName(ref.excCategory);
            return false;
        }
        if (checkLineMapping && fc.expectedExcLine > 0 && ref.excLine != fc.expectedExcLine) {
            outReason = "interpreter exc line mismatch expected=" + std::to_string(fc.expectedExcLine) +
                        " got=" + std::to_string(ref.excLine);
            return false;
        }
    } else if (ref.status != ExecutionStatus::Ok) {
        outReason = "unexpected interpreter failure status=" + std::to_string(static_cast<int>(ref.status)) +
                    " diag=" + ref.excDiagnostic;
        return false;
    }
    if (ref.status != got.status) {
        outReason = "status mismatch ref=" + std::to_string(static_cast<int>(ref.status)) +
                    " got=" + std::to_string(static_cast<int>(got.status));
        return false;
    }
    if (ref.status == ExecutionStatus::Exception) {
        if (ref.excCategory != got.excCategory) {
            outReason = std::string("exc category mismatch ref=") + ExcCategoryName(ref.excCategory) +
                        " got=" + ExcCategoryName(got.excCategory);
            return false;
        }
        if (checkLineMapping && fc.expectedExcLine > 0 && got.excLine != fc.expectedExcLine) {
            outReason = "exc line mismatch expected=" + std::to_string(fc.expectedExcLine) +
                        " got=" + std::to_string(got.excLine);
            return false;
        }
    }
    if (ref.trace.size() != got.trace.size()) {
        outReason =
            "trace len mismatch ref=" + std::to_string(ref.trace.size()) + " got=" + std::to_string(got.trace.size());
        return false;
    }
    for (std::size_t i = 0; i < ref.trace.size(); ++i) {
        if (ref.trace[i].step != got.trace[i].step || ref.trace[i].objId != got.trace[i].objId ||
            ref.trace[i].tag != got.trace[i].tag || ref.trace[i].val != got.trace[i].val ||
            !FloatClassEq(ref.trace[i].fbits, got.trace[i].fbits, fc.floatRule)) {
            outReason = "trace divergence at step " + std::to_string(i);
            return false;
        }
    }
    if (ref.status == ExecutionStatus::Ok) {
        if (fc.isFloatRet) {
            if (!FloatClassEq(ref.retF32Bits, got.retF32Bits, fc.floatRule)) {
                outReason = "float return mismatch ref_bits=" + std::to_string(ref.retF32Bits) +
                            " got_bits=" + std::to_string(got.retF32Bits);
                return false;
            }
        } else if (ref.retI32 != got.retI32) {
            outReason = "int return mismatch ref=" + std::to_string(ref.retI32) + " got=" + std::to_string(got.retI32);
            return false;
        }
        if (fc.checkGlobalsAndArray) {
            if (ref.globalState != got.globalState) {
                outReason = "global g_state mismatch ref=" + std::to_string(ref.globalState) +
                            " got=" + std::to_string(got.globalState);
                return false;
            }
            if (ref.arraySnapshot != got.arraySnapshot) {
                outReason = "array g_outArr mismatch";
                return false;
            }
        }
        if (ref.dtorOrder != got.dtorOrder) {
            outReason = "destructor logical-id order mismatch";
            return false;
        }
    }
    return true;
}

std::string SerializeTraceLine(const FuzzCase& fc, JitMode mode, const RunOutcome& r) {
    std::ostringstream os;
    os << kGeneratorRevision << "|" << fc.seed << "|" << fc.caseIndex << "|" << fc.family << "|" << fc.subcase << "|"
       << fc.transform << "|m" << static_cast<int>(mode) << "|st=" << static_cast<int>(r.status)
       << "|ec=" << static_cast<int>(r.excCategory) << "|el=" << (r.excLine - fc.lineOffset) << "|ri=" << r.retI32
       << "|rf=" << r.retF32Bits << "|gs=" << r.globalState << "|tr=";
    for (std::size_t i = 0; i < r.trace.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.trace[i].step << ":" << r.trace[i].objId << ":" << r.trace[i].tag << ":" << r.trace[i].val << ":"
           << r.trace[i].fbits;
    }
    os << "|arr=";
    for (std::size_t i = 0; i < r.arraySnapshot.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.arraySnapshot[i];
    }
    os << "|dtor=";
    for (std::size_t i = 0; i < r.dtorOrder.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.dtorOrder[i];
    }
    return os.str();
}

void DumpFailure(const std::string& dumpDir, const FuzzCase& fc, JitMode mode, const RunOutcome& ref,
                 const RunOutcome& got, const std::string& reason) {
    if (dumpDir.empty()) {
        return;
    }
    std::filesystem::create_directories(dumpDir);
    std::ofstream out(std::filesystem::path(dumpDir) / (fc.name + "_t" + std::to_string(fc.transform) + "_m" +
                                                        std::to_string(static_cast<int>(mode)) + ".txt"));
    out << "rev=" << kGeneratorRevision << "\ncase=" << fc.name << "\nfamily=" << fc.family
        << "\nsubcase=" << fc.subcase << "\ntransform=" << fc.transform << "\nseed=" << fc.seed
        << "\nmode=" << static_cast<int>(mode) << "\nreason=" << reason << "\nargN=" << fc.argN << "\nargF=" << fc.argF
        << "\nref_line=" << SerializeTraceLine(fc, JitMode::Off, ref)
        << "\ngot_line=" << SerializeTraceLine(fc, mode, got) << "\n---SOURCE---\n"
        << fc.source;
}

void VerifyParity(const FuzzCase& fc, JitMode mode, const RunOutcome& ref, const RunOutcome& got,
                  const std::string& dumpDir, bool checkLineMapping = true) {
    std::string reason;
    if (!CheckParityInternal(fc, ref, got, reason, checkLineMapping)) {
        DumpFailure(dumpDir, fc, mode, ref, got, reason);
        Require(false, fc.name + " transform=" + std::to_string(fc.transform) +
                           " mode=" + std::to_string(static_cast<int>(mode)) + ": " + reason);
    }
}

void RunSelfTest() {
    {
        ResetHostTracking();
        FuzzHost host;
        asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterTrackedObjType(*eng);
        TrackedObj* leakedProbe = TrackedObjFactory(99);
        OwnershipSnapshot badOw;
        badOw.gcInstrumented = true;
        badOw.liveTrackedObjs = g_liveTrackedObjs;
        badOw.shutdownRemainingRefs = 0;
        std::string owErr;
        Require(!CheckOwnership(badOw, owErr), "Self-test retained handle probe MUST fail ownership detector");
        leakedProbe->Release();
        const int rem = eng->ShutDownAndRelease();
        Require(rem == 0 && g_liveTrackedObjs == 0, "Self-test retained handle probe failed cleanup");
    }
    {
        FuzzCase fc;
        fc.name = "selftest_wrong_exc";
        fc.expectException = true;
        fc.expectedStatus = ExecutionStatus::Exception;
        fc.expectedExcCategory = ExcCategory::IndexOutOfBounds;
        fc.expectedExcLine = 5;
        RunOutcome ref;
        ref.status = ExecutionStatus::Exception;
        ref.excCategory = ExcCategory::DivideByZero;
        ref.excLine = 5;
        ref.ownership.gcInstrumented = true;
        ref.ownership.shutdownRemainingRefs = 0;
        std::string reason;
        Require(!CheckParityInternal(fc, ref, ref, reason, true),
                "Self-test wrong exception category MUST fail VerifyParity");
        ref.excCategory = ExcCategory::IndexOutOfBounds;
        ref.excLine = 99;
        Require(!CheckParityInternal(fc, ref, ref, reason, true),
                "Self-test wrong mapped exception line MUST fail VerifyParity");
    }
    {
        FuzzCase fc;
        fc.name = "selftest_missing_write";
        RunOutcome ref;
        ref.status = ExecutionStatus::Ok;
        ref.retI32 = 42;
        ref.globalState = 42;
        ref.trace.push_back(TraceRecord{1, 1, 10, 20, 0});
        ref.trace.push_back(TraceRecord{2, 1, 10, 22, 0});
        ref.ownership.gcInstrumented = true;
        ref.ownership.shutdownRemainingRefs = 0;
        RunOutcome mutated = ref;
        mutated.trace[0].val = 19;
        std::string reason;
        Require(!CheckParityInternal(fc, ref, mutated, reason, true),
                "Self-test altered intermediate write with identical final sum MUST fail VerifyParity");
    }
    std::cout << "[stage18_diff_fuzzer] SELF_TEST PASS (retained_handle, wrong_exc, missing_write)\n";
}

void RunWatchdogTimeoutChild(int modeInt) {
    const JitMode mode = (modeInt == 3) ? JitMode::AdaptiveAuto : JitMode::SafeFast;
    FuzzHost host;
    host.budgetMs = 5000;
    host.budgetSteps = 100000ULL;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    RegisterStdString(engine);
    ScriptContextPool pool;
    std::string err;
    Require(pool.Attach(*engine, host, BudgetConfig{5000, 100000ULL, 8, 8}, err), "wd pool.Attach");
    ScriptJitManager jit;
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    Require(jit.Attach(*engine, opts, err, nullptr), "wd jit.Attach");
    pool.SetFastJitPolicy(true, true);
    if (mode == JitMode::AdaptiveAuto) {
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }
    const char* kLoop = R"(
        int Spin(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) { s += 1; }
            return s;
        }
    )";
    asIScriptModule* mod = engine->GetModule("wd_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("wd", kLoop) >= 0 && mod->Build() >= 0, "wd Build failed");
    asIScriptFunction* fn = mod->GetFunctionByName("Spin");
    for (int w = 0; w < 6; ++w) {
        Require(pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); }).status ==
                    ExecutionStatus::Ok,
                "wd warmup failed");
        jit.NotifyFrameBoundary();
    }
    const ExecutionResult r =
        pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 2000000000); });
    Require(r.status == ExecutionStatus::Timeout, "Protected mode failed deterministic step budget timeout");
    pool.DiscardModuleBounded("wd_mod");
    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    const int rem = engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "wd shutdown leaked refs");
}

void RunTimeoutLane(const char* argv0) {
    for (int modeInt : {1, 3}) {
        const std::string flag = "--timeout-child-m" + std::to_string(modeInt);
#ifdef _WIN32
        std::string cmd = std::string("\"") + argv0 + "\" " + flag;
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<char> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back('\0');
        Require(CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0,
                "timeout lane CreateProcessA failed");
        const DWORD waitRc = WaitForSingleObject(pi.hProcess, 5000);
        if (waitRc != WAIT_OBJECT_0) {
            TerminateProcess(pi.hProcess, 99);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            Require(false, "External watchdog killed hung protected mode " + std::to_string(modeInt));
        }
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Require(exitCode == 0, "Timeout child exited nonzero for mode " + std::to_string(modeInt));
#else
        pid_t pid = fork();
        Require(pid >= 0, "timeout lane fork failed");
        if (pid == 0) {
            execl(argv0, argv0, flag.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        int status = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (true) {
            const pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                kill(pid, 9);
                waitpid(pid, &status, 0);
                Require(false, "External watchdog killed hung protected mode " + std::to_string(modeInt));
            }
            usleep(5000);
        }
        Require(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                "Timeout child exited nonzero for mode " + std::to_string(modeInt));
#endif
    }
    std::cout << "[stage18_diff_fuzzer] TIMEOUT_LANE PASS (m1, m3)\n";
}

struct BucketStats {
    int generated = 0;
    int compiled = 0;
    int tier2Compiled = 0;
    int executed = 0;
    int rejected = 0;
    std::uint64_t execHits = 0;
};

} // namespace hl::scripting::tests::stage18_fuzz

int main(int argc, char** argv) {
    using namespace hl::scripting;
    using namespace hl::scripting::tests::stage18_fuzz;

    int count = 64;
    std::uint32_t seed = 0x518F0021u;
    std::string dumpDir;
    std::string exportTracesPath;
    std::string compareTracesPath;
    std::string coverageReportPath;
    std::string modeFilter = "all";
    bool runSelfTest = false;
    bool runTimeoutLane = false;
    bool checkFastPath = true;
    bool checkCoverage = true;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--timeout-child-m1") {
            RunWatchdogTimeoutChild(1);
            return 0;
        }
        if (arg == "--timeout-child-m3") {
            RunWatchdogTimeoutChild(3);
            return 0;
        }
        if (arg == "--count" && i + 1 < argc) {
            count = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--seed" && i + 1 < argc) {
            seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "--dump-failure" && i + 1 < argc) {
            dumpDir = argv[++i];
        } else if (arg == "--export-traces" && i + 1 < argc) {
            exportTracesPath = argv[++i];
        } else if (arg == "--compare-traces" && i + 1 < argc) {
            compareTracesPath = argv[++i];
        } else if (arg == "--coverage-report" && i + 1 < argc) {
            coverageReportPath = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            modeFilter = argv[++i];
        } else if (arg == "--self-test") {
            runSelfTest = true;
        } else if (arg == "--timeout-lane") {
            runTimeoutLane = true;
        } else if (arg == "--no-fast-path-check") {
            checkFastPath = false;
        } else if (arg == "--no-coverage-check") {
            checkCoverage = false;
        }
    }

    if (runSelfTest) {
        RunSelfTest();
    }
    if (runTimeoutLane) {
        RunTimeoutLane(argv[0]);
    }

    std::ofstream exportOut;
    if (!exportTracesPath.empty()) {
        exportOut.open(exportTracesPath, std::ios::trunc);
        Require(exportOut.is_open(), "Cannot open --export-traces file: " + exportTracesPath);
    }

    std::vector<std::string> compareLines;
    if (!compareTracesPath.empty()) {
        std::ifstream compIn(compareTracesPath);
        Require(compIn.is_open(), "Cannot open --compare-traces file: " + compareTracesPath);
        std::string line;
        while (std::getline(compIn, line)) {
            if (!line.empty()) {
                compareLines.push_back(line);
            }
        }
    }
    std::size_t compareIdx = 0;

    std::array<std::array<std::array<BucketStats, 4>, kSubcasesPerFamily>, kNumFamilies> cov{};
    std::size_t totalCompiledM1 = 0;
    std::size_t totalCompiledM2 = 0;
    std::size_t totalCompiledM3 = 0;
    std::size_t totalReplays = 0;
    std::size_t metamorphicChecks = 0;
    std::uint64_t totalPathHitsM2 = 0;
    std::uint64_t totalPathHitsM3 = 0;

    const bool runAll = (modeFilter == "all");
    const bool runM0Only = (modeFilter == "m0");
    auto compareLineIfLoaded = [&](const std::string& gotLine, const std::string& label) {
        if (!compareLines.empty()) {
            Require(compareIdx < compareLines.size(), "Reference trace ended early at " + label);
            if (compareLines[compareIdx] != gotLine) {
                Require(false, "Cross-build trace mismatch at " + label + "\n  ref=" + compareLines[compareIdx] +
                                   "\n  got=" + gotLine);
            }
            ++compareIdx;
        }
    };

    for (int i = 0; i < count; ++i) {
        const FuzzCase fc = MakeGeneratedCase(seed, i, 0);
        const RunOutcome ref = ExecuteCase(fc, JitMode::Off);
        ++totalReplays;
        auto& b0 = cov[fc.family][fc.subcase][0];
        ++b0.generated;
        ++b0.executed;
        if (exportOut.is_open()) {
            exportOut << SerializeTraceLine(fc, JitMode::Off, ref) << "\n";
        }
        compareLineIfLoaded(SerializeTraceLine(fc, JitMode::Off, ref), fc.name + ":m0");
        VerifyParity(fc, JitMode::Off, ref, ref, dumpDir);

        if (!runM0Only) {
            std::array<std::size_t, 4> origCompiled{};
            std::array<std::size_t, 4> origTier2{};
            for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
                const int mi = static_cast<int>(m);
                if (!runAll && modeFilter != ("m" + std::to_string(mi))) {
                    continue;
                }
                const RunOutcome r = ExecuteCase(fc, m);
                origCompiled[mi] = r.compiledFuncs;
                origTier2[mi] = r.tier2Funcs;
                ++totalReplays;
                auto& b = cov[fc.family][fc.subcase][mi];
                ++b.generated;
                ++b.executed;
                if (r.compiledFuncs > 0) {
                    ++b.compiled;
                }
                if (r.tier2Funcs > 0) {
                    ++b.tier2Compiled;
                }
                if (r.status == ExecutionStatus::Exception && fc.expectException) {
                    ++b.rejected;
                }
                const std::uint64_t hits = r.inlinedDelta + r.picSitesDelta + r.thinEntriesDelta + r.fastEntriesDelta +
                                           r.hoistedDelta + r.guardExitsDelta + r.autoPromotionsDelta;
                b.execHits += hits;
                VerifyParity(fc, m, ref, r, dumpDir);
                if (exportOut.is_open()) {
                    exportOut << SerializeTraceLine(fc, m, r) << "\n";
                }
                compareLineIfLoaded(SerializeTraceLine(fc, m, r), fc.name + ":m" + std::to_string(mi));
                if (m == JitMode::SafeFast) {
                    totalCompiledM1 += r.compiledFuncs;
                } else if (m == JitMode::MaxPerf) {
                    totalCompiledM2 += r.compiledFuncs;
                    totalPathHitsM2 += r.tier2Funcs + hits;
                } else {
                    totalCompiledM3 += r.compiledFuncs;
                    totalPathHitsM3 += hits;
                }
            }

            if (runAll && (i / kNumFamilies) < 4) {
                const int xform = 1 + ((i + (i / kNumFamilies)) % 4);
                const FuzzCase meta = MakeGeneratedCase(seed, i, xform);
                const RunOutcome mRef = ExecuteCase(meta, JitMode::Off);
                VerifyParity(meta, JitMode::Off, ref, mRef, dumpDir, false);
                if (meta.expectException && meta.expectedExcLine > 0) {
                    Require(mRef.excLine == meta.expectedExcLine,
                            "Metamorphic line-offset mapping mismatch on " + meta.name);
                }
                for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
                    const int mi = static_cast<int>(m);
                    const RunOutcome mr = ExecuteCase(meta, m);
                    VerifyParity(meta, m, mRef, mr, dumpDir, true);
                    Require(mr.compiledFuncs >= origCompiled[mi], "Metamorphic eligibility regression (compiled) on " +
                                                                      meta.name + " mode=" + std::to_string(mi));
                    if (m == JitMode::MaxPerf || xform == 1 || xform == 2) {
                        Require(mr.tier2Funcs >= origTier2[mi], "Metamorphic eligibility regression (tier2) on " +
                                                                    meta.name + " mode=" + std::to_string(mi));
                    }
                    ++metamorphicChecks;
                    ++totalReplays;
                }
            }
        }
    }

    if (!compareLines.empty()) {
        Require(compareIdx == compareLines.size(), "Reference trace had extra uncompared lines");
    }

    std::ostringstream tbl;
    tbl << "# Stage 18.8 Differential Coverage Table (rev=" << kGeneratorRevision << " seed=" << seed << ")\n"
        << "| Family | Subcase | M0 exec | M1 exec/comp/t2 | M2 exec/comp/t2/deltas | M3 exec/comp/t2/deltas |\n"
        << "| --- | --- | ---: | ---: | ---: | ---: |\n";
    for (int f = 0; f < kNumFamilies; ++f) {
        for (int s = 0; s < kSubcasesPerFamily; ++s) {
            const auto& b0 = cov[f][s][0];
            const auto& b1 = cov[f][s][1];
            const auto& b2 = cov[f][s][2];
            const auto& b3 = cov[f][s][3];
            tbl << "| F" << f << " | S" << s << " | " << b0.executed << " | " << b1.executed << "/" << b1.compiled
                << "/" << b1.tier2Compiled << " | " << b2.executed << "/" << b2.compiled << "/" << b2.tier2Compiled
                << "/" << b2.execHits << " | " << b3.executed << "/" << b3.compiled << "/" << b3.tier2Compiled << "/"
                << b3.execHits << " |\n";
            if (checkCoverage && count >= kNumFamilies * kSubcasesPerFamily) {
                Require(b0.executed > 0,
                        "Missing required M0 coverage bucket F" + std::to_string(f) + "S" + std::to_string(s));
                if (runAll) {
                    Require(b1.executed > 0 && b2.executed > 0 && b3.executed > 0,
                            "Missing required JIT coverage bucket F" + std::to_string(f) + "S" + std::to_string(s));
                }
            }
        }
    }
    if (!coverageReportPath.empty()) {
        std::ofstream covOut(coverageReportPath, std::ios::trunc);
        Require(covOut.is_open(), "Cannot open --coverage-report: " + coverageReportPath);
        covOut << tbl.str();
    }

    if (checkFastPath && runAll) {
        Require(totalCompiledM1 > 0 && totalCompiledM2 > 0 && totalCompiledM3 > 0,
                "Silent interpreter-only pass detected in stage18_diff_fuzzer");
        Require(totalPathHitsM2 > 0 && totalPathHitsM3 > 0,
                "Missing fast-path execution evidence in stage18_diff_fuzzer");
    }

    std::cout << "[stage18_diff_fuzzer] PASS rev=" << kGeneratorRevision << " unique_cases=" << count
              << " replays=" << totalReplays << " seed=" << seed << " metamorphic=" << metamorphicChecks
              << " compiled_m1=" << totalCompiledM1 << " compiled_m2=" << totalCompiledM2
              << " compiled_m3=" << totalCompiledM3 << " path_hits_m2=" << totalPathHitsM2
              << " path_hits_m3=" << totalPathHitsM3 << "\n";
    return 0;
}

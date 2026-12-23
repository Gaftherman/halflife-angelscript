#include "scripting/ScriptEngine.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <asbind20/asbind.hpp>

#include "external/angelscript/sdk/add_on/scriptarray/scriptarray.h"
#include "external/angelscript/sdk/add_on/scriptbuilder/scriptbuilder.h"
#include "external/angelscript/sdk/add_on/scriptstdstring/scriptstdstring.h"

namespace {

using hl::scripting::ScriptEngine;
using hl::scripting::ScriptEngineConfig;
using hl::scripting::ScriptMessage;

struct MessageCollector {
    std::vector<ScriptMessage> messages;
    std::vector<std::string> smokeLogs;
    bool hasError = false;
};

struct IncludeResolverContext {
    std::filesystem::path fixtureDir;
};

struct ContextDeleter {
    void operator()(asIScriptContext* ctx) const noexcept {
        if (ctx != nullptr) {
            ctx->Release();
        }
    }
};

struct ScriptObjectDeleter {
    void operator()(asIScriptObject* obj) const noexcept {
        if (obj != nullptr) {
            obj->Release();
        }
    }
};

struct ScriptArrayDeleter {
    void operator()(CScriptArray* arr) const noexcept {
        if (arr != nullptr) {
            arr->Release();
        }
    }
};

using ContextPtr = std::unique_ptr<asIScriptContext, ContextDeleter>;
using ScriptObjectPtr = std::unique_ptr<asIScriptObject, ScriptObjectDeleter>;
using ScriptArrayPtr = std::unique_ptr<CScriptArray, ScriptArrayDeleter>;

struct BindingCheckState {
    bool failed = false;
    int code = asSUCCESS;
    std::string detail;
};

BindingCheckState g_bindState;

struct StrictListener {
    static void Record(const char* kind, int id) noexcept {
        if (id < 0 && !g_bindState.failed) {
            g_bindState.failed = true;
            g_bindState.code = id;
            try {
                g_bindState.detail = std::string(kind) + " registration failed with code " + std::to_string(id);
            } catch (...) {
            }
        }
    }

    template <typename G>
    void on_function(G&&, int id) const noexcept {
        Record("function", id);
    }

    template <typename G>
    void on_global_property(G&&, int id) const noexcept {
        Record("global_property", id);
    }

    template <typename G>
    void on_funcdef(G&&, int id) const noexcept {
        Record("funcdef", id);
    }

    template <typename G>
    void on_typedef(G&&, int id) const noexcept {
        Record("typedef", id);
    }

    template <typename G>
    void on_method(G&&, int id) const noexcept {
        Record("method", id);
    }

    template <typename G>
    void on_enum(G&&, int id) const noexcept {
        Record("enum", id);
    }

    template <typename G>
    void on_class(G&&, int id) const noexcept {
        Record("class", id);
    }

    template <typename G>
    void on_interface(G&&, int id) const noexcept {
        Record("interface", id);
    }

    template <typename G>
    void on_enum_value(G&&, int id) const noexcept {
        Record("enum_value", id);
    }
};

using NativeGlobal = asbind20::global<false, StrictListener>;
template <typename T>
using NativeValueClass = asbind20::basic_value_class<T, false, false, StrictListener>;
template <typename T>
using NativeRefClass = asbind20::basic_ref_class<T, false, false, StrictListener>;

void CollectMessage(const ScriptMessage& message, void* userData) noexcept {
    if (userData == nullptr) {
        return;
    }
    try {
        auto* collector = static_cast<MessageCollector*>(userData);
        collector->messages.push_back(message);
        if (message.type == asMSGTYPE_ERROR) {
            collector->hasError = true;
        }
    } catch (...) {
    }
}

void ResetCollector(MessageCollector& collector) noexcept {
    collector.messages.clear();
    collector.hasError = false;
}

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path Utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

int ResolveIncludeCallback(
    const char* include,
    const char* from,
    CScriptBuilder* builder,
    void* userParam) {
    if (include == nullptr || builder == nullptr || userParam == nullptr) {
        return -1;
    }

    auto* resolver = static_cast<const IncludeResolverContext*>(userParam);
    const std::filesystem::path includePath = Utf8ToPath(include);

    if (from != nullptr && from[0] != '\0') {
        const std::filesystem::path localCandidate = Utf8ToPath(from).parent_path() / includePath;
        if (std::filesystem::is_regular_file(localCandidate)) {
            return builder->AddSectionFromFile(PathToUtf8(localCandidate).c_str());
        }
    }

    const std::filesystem::path fixtureCandidate = resolver->fixtureDir / includePath;
    if (std::filesystem::is_regular_file(fixtureCandidate)) {
        return builder->AddSectionFromFile(PathToUtf8(fixtureCandidate).c_str());
    }

    return -1;
}

MessageCollector* g_activeSmokeCollector = nullptr;

int ValidProbeFunction() {
    return 17;
}

void SmokeLogCallback(const std::string& line) {
    if (g_activeSmokeCollector != nullptr) {
        g_activeSmokeCollector->smokeLogs.push_back(line);
    }
}

int FailingRegistrar(asIScriptEngine& engine, void*, std::string& error) noexcept {
    const int okRc = engine.RegisterGlobalFunction(
        "int valid_before_fail()",
        asFUNCTION(ValidProbeFunction),
        asCALL_CDECL);
    if (okRc < 0) {
        error = "Initial valid registration failed with code " + std::to_string(okRc);
        return okRc;
    }

    const int badRc = engine.RegisterGlobalFunction(
        "int (invalid_decl",
        asFUNCTION(ValidProbeFunction),
        asCALL_CDECL);
    if (badRc < 0) {
        error = "Intentional invalid registration failed with code " + std::to_string(badRc);
        return badRc;
    }

    error = "Invalid registration unexpectedly succeeded";
    return asERROR;
}

bool CheckNativeEnvironment(std::string_view tag) {
    const char* version = asGetLibraryVersion();
    const char* options = asGetLibraryOptions();
    if (version == nullptr || options == nullptr) {
        std::cerr << "[" << tag << "] FAIL: null AngelScript version/options\n";
        return false;
    }

    std::cout << "[" << tag << "] ptr-width=" << (sizeof(void*) * 8)
              << " angelscript=" << version
              << " options=" << options
              << " asbind20=" << asbind20::library_version() << "\n";

    if (sizeof(void*) != 4 && sizeof(void*) != 8) {
        std::cerr << "[" << tag << "] FAIL: unexpected pointer size " << sizeof(void*) << "\n";
        return false;
    }

    if (std::strstr(options, "AS_MAX_PORTABILITY") != nullptr || asbind20::has_max_portability(options)) {
        std::cerr << "[" << tag << "] FAIL: AS_MAX_PORTABILITY is disallowed\n";
        return false;
    }

#ifdef AS_64BIT_PTR
    constexpr bool has64BitPtr = true;
#else
    constexpr bool has64BitPtr = false;
#endif
    if (has64BitPtr != (sizeof(void*) == 8)) {
        std::cerr << "[" << tag << "] FAIL: AS_64BIT_PTR mismatch with sizeof(void*)\n";
        return false;
    }

    return true;
}

void PrintMessages(std::string_view tag, const std::vector<ScriptMessage>& messages) {
    for (const ScriptMessage& msg : messages) {
        std::cerr << "[" << tag << "] msg section=" << msg.section
                  << " row=" << msg.row
                  << " col=" << msg.column
                  << " type=" << static_cast<int>(msg.type)
                  << " text=" << msg.text << "\n";
    }
}

bool RunInvalidRegistrationCheck() {
    MessageCollector collector;
    ScriptEngineConfig config;
    config.messageSink = CollectMessage;
    config.messageUserData = &collector;
    config.applicationRegistrar = FailingRegistrar;

    ScriptEngine badEngine;
    std::string initError;
    const bool ok = badEngine.Initialize(config, initError);
    if (ok) {
        std::cerr << "[smoke] FAIL: failing registrar unexpectedly initialized engine\n";
        return false;
    }
    if (badEngine.IsValid() || badEngine.Get() != nullptr) {
        std::cerr << "[smoke] FAIL: engine remained valid after failed registration\n";
        return false;
    }
    if (initError.empty()) {
        std::cerr << "[smoke] FAIL: missing error diagnostic for failed registration\n";
        return false;
    }
    if (!collector.hasError) {
        std::cerr << "[smoke] FAIL: message sink did not observe registration error\n";
        return false;
    }
    if (badEngine.Shutdown() != 0) {
        std::cerr << "[smoke] FAIL: repeated Shutdown after failed init returned nonzero\n";
        return false;
    }

    std::cout << "[smoke] invalid-registration-rollback: PASS (" << initError << ")\n";
    return true;
}

int RegisterSmokeHostFunctions(asIScriptEngine& engine, void*, std::string& error) noexcept {
    const int rc = engine.RegisterGlobalFunction(
        "void smoke_log(const string &in)",
        asFUNCTION(SmokeLogCallback),
        asCALL_CDECL);
    if (rc < 0) {
        error = "Failed to register smoke_log with code " + std::to_string(rc);
        return rc;
    }
    return asSUCCESS;
}

bool RunSmokeCase(const std::filesystem::path& scriptPath) {
    if (!CheckNativeEnvironment("smoke")) {
        return false;
    }

    if (scriptPath.empty() || !scriptPath.is_absolute()) {
        std::cerr << "[smoke] FAIL: script path must be absolute\n";
        return false;
    }
    if (!std::filesystem::is_regular_file(scriptPath)) {
        std::cerr << "[smoke] FAIL: script file not found: " << PathToUtf8(scriptPath) << "\n";
        return false;
    }

    const std::filesystem::path repoRoot = scriptPath.parent_path().parent_path();
    const std::filesystem::path fixtureDir = repoRoot / "tests" / "scripting" / "fixtures";
    const std::filesystem::path helperFixture = fixtureDir / "smoke_helper.as";
    const std::filesystem::path invalidFixture = fixtureDir / "invalid_script.as";
    if (!std::filesystem::is_regular_file(helperFixture) || !std::filesystem::is_regular_file(invalidFixture)) {
        std::cerr << "[smoke] FAIL: missing fixtures under " << PathToUtf8(fixtureDir) << "\n";
        return false;
    }

    if (!RunInvalidRegistrationCheck()) {
        return false;
    }

    MessageCollector collector;
    g_activeSmokeCollector = &collector;
    struct ActiveCollectorReset {
        ~ActiveCollectorReset() noexcept {
            g_activeSmokeCollector = nullptr;
        }
    } activeReset;

    ScriptEngineConfig config;
    config.messageSink = CollectMessage;
    config.messageUserData = &collector;
    config.applicationRegistrar = RegisterSmokeHostFunctions;

    ScriptEngine engine;
    std::string initError;
    if (!engine.Initialize(config, initError)) {
        std::cerr << "[smoke] FAIL: ScriptEngine::Initialize failed: " << initError << "\n";
        PrintMessages("smoke", collector.messages);
        return false;
    }
    if (!engine.IsValid() || engine.Get() == nullptr || &engine.Ref() != engine.Get()) {
        std::cerr << "[smoke] FAIL: ScriptEngine borrowed access invariant failed\n";
        return false;
    }

    IncludeResolverContext resolver{fixtureDir};
    CScriptBuilder builder;
    builder.SetIncludeCallback(ResolveIncludeCallback, &resolver);

    if (builder.StartNewModule(engine.Get(), "hl_stage1_smoke") < 0) {
        std::cerr << "[smoke] FAIL: StartNewModule failed\n";
        return false;
    }
    if (builder.AddSectionFromFile(PathToUtf8(scriptPath).c_str()) <= 0) {
        std::cerr << "[smoke] FAIL: AddSectionFromFile failed for " << PathToUtf8(scriptPath) << "\n";
        PrintMessages("smoke", collector.messages);
        return false;
    }
    if (builder.GetSectionCount() < 2) {
        std::cerr << "[smoke] FAIL: expected include fixture to add a second section\n";
        return false;
    }
    if (builder.BuildModule() < 0 || collector.hasError) {
        std::cerr << "[smoke] FAIL: BuildModule failed for " << PathToUtf8(scriptPath) << "\n";
        PrintMessages("smoke", collector.messages);
        return false;
    }

    asIScriptModule* mod = builder.GetModule();
    if (mod == nullptr) {
        std::cerr << "[smoke] FAIL: null module after BuildModule\n";
        return false;
    }

    asITypeInfo* stringArrayType = engine.Ref().GetTypeInfoByDecl("array<string>");
    asIScriptFunction* runFunc = mod->GetFunctionByDecl("string run_smoke(array<string>@)");
    asITypeInfo* payloadType = mod->GetTypeInfoByDecl("SmokePayload");
    if (stringArrayType == nullptr || runFunc == nullptr || payloadType == nullptr) {
        std::cerr << "[smoke] FAIL: missing expected script declarations\n";
        return false;
    }
    asIScriptFunction* computeMethod = payloadType->GetMethodByDecl("int compute(int) const");
    if (computeMethod == nullptr) {
        std::cerr << "[smoke] FAIL: missing SmokePayload::compute\n";
        return false;
    }

    runFunc->AddRef();
    struct FuncReleaser {
        asIScriptFunction* fn;
        ~FuncReleaser() noexcept {
            if (fn != nullptr) {
                fn->Release();
            }
        }
    } funcGuard{runFunc};

    ContextPtr ctx(engine.Ref().CreateContext());
    if (!ctx) {
        std::cerr << "[smoke] FAIL: CreateContext returned null\n";
        return false;
    }

    ScriptArrayPtr items(CScriptArray::Create(stringArrayType));
    if (!items) {
        std::cerr << "[smoke] FAIL: CScriptArray::Create returned null\n";
        return false;
    }
    std::string firstItem = "valve";
    std::string secondItem = "goldsrc";
    items->InsertLast(&firstItem);
    items->InsertLast(&secondItem);

    if (ctx->Prepare(runFunc) < 0) {
        std::cerr << "[smoke] FAIL: Prepare(run_smoke) failed\n";
        return false;
    }
    if (ctx->SetArgObject(0, items.get()) < 0) {
        std::cerr << "[smoke] FAIL: SetArgObject failed\n";
        return false;
    }
    if (ctx->Execute() != asEXECUTION_FINISHED) {
        std::cerr << "[smoke] FAIL: run_smoke did not finish normally\n";
        return false;
    }

    const auto* returned = static_cast<const std::string*>(ctx->GetReturnObject());
    const std::string expected = "valve|goldsrc|angelscript";
    if (returned == nullptr || *returned != expected) {
        std::cerr << "[smoke] FAIL: unexpected run_smoke result\n";
        return false;
    }
    ctx->Unprepare();

    if (items->GetSize() != 3) {
        std::cerr << "[smoke] FAIL: expected array size 3, got " << items->GetSize() << "\n";
        return false;
    }
    const auto* thirdItem = static_cast<const std::string*>(items->At(2));
    if (thirdItem == nullptr || *thirdItem != "angelscript") {
        std::cerr << "[smoke] FAIL: unexpected appended array element\n";
        return false;
    }
    if (collector.smokeLogs.size() != 1 || collector.smokeLogs[0] != "smoke:" + expected) {
        std::cerr << "[smoke] FAIL: smoke_log output mismatch\n";
        return false;
    }

    ScriptObjectPtr payload(static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(payloadType)));
    if (!payload) {
        std::cerr << "[smoke] FAIL: CreateScriptObject(SmokePayload) failed\n";
        return false;
    }
    if (ctx->Prepare(computeMethod) < 0 || ctx->SetObject(payload.get()) < 0 || ctx->SetArgDWord(0, 12) < 0) {
        std::cerr << "[smoke] FAIL: failed to prepare SmokePayload::compute\n";
        return false;
    }
    if (ctx->Execute() != asEXECUTION_FINISHED || static_cast<int>(ctx->GetReturnDWord()) != 54) {
        std::cerr << "[smoke] FAIL: SmokePayload::compute returned unexpected value\n";
        return false;
    }
    ctx->Unprepare();

    payload.reset();
    items.reset();
    ctx.reset();
    funcGuard.fn = nullptr;
    runFunc->Release();

    if (engine.Ref().DiscardModule("hl_stage1_smoke") < 0) {
        std::cerr << "[smoke] FAIL: DiscardModule(hl_stage1_smoke) failed\n";
        return false;
    }
    engine.Ref().GarbageCollect(asGC_FULL_CYCLE);

    asUINT gcCurrent = 0;
    engine.Ref().GetGCStatistics(&gcCurrent);
    if (gcCurrent != 0) {
        std::cerr << "[smoke] FAIL: expected 0 GC objects after smoke teardown, got " << gcCurrent << "\n";
        return false;
    }

    std::cout << "[smoke] script-execution: PASS (marker=" << expected << " sections=" << builder.GetSectionCount() << ")\n";

    ResetCollector(collector);
    CScriptBuilder invalidBuilder;
    if (invalidBuilder.StartNewModule(engine.Get(), "hl_stage1_invalid") < 0) {
        std::cerr << "[smoke] FAIL: StartNewModule(invalid) failed\n";
        return false;
    }
    if (invalidBuilder.AddSectionFromFile(PathToUtf8(invalidFixture).c_str()) <= 0) {
        std::cerr << "[smoke] FAIL: AddSectionFromFile failed for invalid fixture\n";
        return false;
    }
    if (invalidBuilder.BuildModule() >= 0) {
        std::cerr << "[smoke] FAIL: invalid fixture unexpectedly compiled\n";
        return false;
    }

    const ScriptMessage* diag = nullptr;
    for (const ScriptMessage& msg : collector.messages) {
        if (msg.type == asMSGTYPE_ERROR &&
            msg.section.find("invalid_script.as") != std::string::npos &&
            msg.row == 2 &&
            msg.column > 0 &&
            !msg.text.empty()) {
            diag = &msg;
            break;
        }
    }
    if (diag == nullptr) {
        std::cerr << "[smoke] FAIL: missing structured diagnostic for invalid fixture\n";
        PrintMessages("smoke", collector.messages);
        return false;
    }

    if (engine.Ref().DiscardModule("hl_stage1_invalid") < 0) {
        std::cerr << "[smoke] FAIL: DiscardModule(hl_stage1_invalid) failed\n";
        return false;
    }
    engine.Ref().GarbageCollect(asGC_FULL_CYCLE);

    std::cout << "[smoke] invalid-script-diagnostic: PASS (section=" << diag->section
              << " row=" << diag->row
              << " col=" << diag->column << ")\n";

    const int remainingRefs = engine.Shutdown();
    if (remainingRefs != 0) {
        std::cerr << "[smoke] FAIL: ScriptEngine::Shutdown returned remaining refs " << remainingRefs << "\n";
        return false;
    }

    std::cout << "[smoke] PASS\n";
    return true;
}

struct Vec3 {
    float x;
    float y;
    float z;

    Vec3 ScaledCopy(float s) const {
        return Vec3{x * s, y * s, z * s};
    }

    float Dot(const Vec3& other) const {
        return x * other.x + y * other.y + z * other.z;
    }
};

static_assert(std::is_standard_layout_v<Vec3>);
static_assert(std::is_trivially_default_constructible_v<Vec3>);
static_assert(std::is_trivially_copy_constructible_v<Vec3>);
static_assert(std::is_trivially_copy_assignable_v<Vec3>);
static_assert(std::is_trivially_destructible_v<Vec3>);
static_assert(sizeof(Vec3) == sizeof(float) * 3);

void ConstructVec3(float x, float y, float z, void* memory) {
    new (memory) Vec3{x, y, z};
}

struct TrackedVec3 {
    float x;
    float y;
    float z;

    static inline int s_ctors = 0;
    static inline int s_copyCtors = 0;
    static inline int s_assigns = 0;
    static inline int s_dtors = 0;
    static inline int s_live = 0;

    static void ResetCounters() noexcept {
        s_ctors = 0;
        s_copyCtors = 0;
        s_assigns = 0;
        s_dtors = 0;
        s_live = 0;
    }

    TrackedVec3() : x(0.0f), y(0.0f), z(0.0f) {
        ++s_ctors;
        ++s_live;
    }

    TrackedVec3(float px, float py, float pz) : x(px), y(py), z(pz) {
        ++s_ctors;
        ++s_live;
    }

    TrackedVec3(const TrackedVec3& other) : x(other.x), y(other.y), z(other.z) {
        ++s_copyCtors;
        ++s_live;
    }

    TrackedVec3& operator=(const TrackedVec3& other) {
        if (this != &other) {
            x = other.x;
            y = other.y;
            z = other.z;
        }
        ++s_assigns;
        return *this;
    }

    ~TrackedVec3() {
        ++s_dtors;
        --s_live;
    }

    TrackedVec3 ScaledCopy(float s) const {
        return TrackedVec3(x * s, y * s, z * s);
    }
};

static_assert(std::is_standard_layout_v<TrackedVec3>);
static_assert(!std::is_trivially_default_constructible_v<TrackedVec3>);
static_assert(!std::is_trivially_copy_constructible_v<TrackedVec3>);
static_assert(!std::is_trivially_copy_assignable_v<TrackedVec3>);
static_assert(!std::is_trivially_destructible_v<TrackedVec3>);
static_assert(sizeof(TrackedVec3) == sizeof(float) * 3);

struct AbiBase {
    int baseValue = 0;
    Vec3 anchor{1.0f, 2.0f, 3.0f};

    virtual ~AbiBase() = default;

    virtual int AddWeighted(int delta, float scale) {
        baseValue += delta;
        return baseValue + static_cast<int>(scale);
    }

    virtual double ReadMetric(int factor, double bias) const {
        return static_cast<double>(baseValue) * factor + bias;
    }

    const Vec3& GetAnchor() const {
        return anchor;
    }
};

struct AbiDerived final : public AbiBase {
    int extra = 0;

    int AddWeighted(int delta, float scale) override {
        baseValue += delta * 2;
        extra += static_cast<int>(scale * 2.0f);
        return baseValue + extra;
    }

    double ReadMetric(int factor, double bias) const override {
        return static_cast<double>(baseValue + extra) * factor + bias + 0.5;
    }
};

struct AbiHandle {
    int refCount = 1;
    int id = 0;

    static inline int s_created = 0;
    static inline int s_destroyed = 0;
    static inline int s_addRefs = 0;
    static inline int s_releases = 0;

    static void ResetCounters() noexcept {
        s_created = 0;
        s_destroyed = 0;
        s_addRefs = 0;
        s_releases = 0;
    }

    explicit AbiHandle(int value) : id(value) {
        ++s_created;
    }

    ~AbiHandle() {
        ++s_destroyed;
    }

    static AbiHandle* Create(int value) {
        return new AbiHandle(value);
    }

    void AddRef() {
        ++refCount;
        ++s_addRefs;
    }

    void Release() {
        ++s_releases;
        if (--refCount == 0) {
            delete this;
        }
    }

    int GetId() const {
        return id;
    }

    void SetId(int value) {
        id = value;
    }

    int GetRefCount() const {
        return refCount;
    }
};

double MixedScalars(
    int a,
    float b,
    double c,
    std::int64_t d,
    std::uint32_t e,
    bool f,
    std::int8_t g,
    std::uint16_t h) {
    const double signedTerm = f ? static_cast<double>(d) : -static_cast<double>(d);
    return static_cast<double>(a) +
           static_cast<double>(b) +
           c +
           signedTerm +
           static_cast<double>(e) +
           static_cast<double>(g) +
           static_cast<double>(h);
}

void RefRoundtrip(const int& inVal, const int& baseVal, int& outAcc, int& outDoubled) {
    const int sum = baseVal + inVal;
    outAcc = sum;
    outDoubled = sum * 2;
}

void Vec3RefRoundtrip(const Vec3& inVal, const Vec3& baseVal, Vec3& outAcc, Vec3& outDiff) {
    const Vec3 diff{baseVal.x - inVal.x, baseVal.y - inVal.y, baseVal.z - inVal.z};
    const Vec3 acc{baseVal.x + inVal.x, baseVal.y + inVal.y, baseVal.z + inVal.z};
    outDiff = diff;
    outAcc = acc;
}

Vec3 AddVec3Value(Vec3 a, Vec3 b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

TrackedVec3 AddTrackedVec3Value(TrackedVec3 a, TrackedVec3 b) {
    return TrackedVec3(a.x + b.x, a.y + b.y, a.z + b.z);
}

AbiHandle* MaybeMakeHandle(int value, bool makeNull) {
    if (makeNull) {
        return nullptr;
    }
    return AbiHandle::Create(value);
}

int InspectHandle(AbiHandle* handle) {
    if (handle == nullptr) {
        return -1;
    }
    const int id = handle->GetId();
    handle->Release();
    return id;
}

AbiHandle* PassThroughHandle(AbiHandle* handle) {
    return handle;
}

bool ExactEqual(double lhs, double rhs) noexcept {
    return std::fabs(lhs - rhs) == 0.0;
}

int RegisterNativeAbiBindings(asIScriptEngine& engine, void*, std::string& error) noexcept {
    g_bindState = BindingCheckState{};
    try {
        NativeGlobal(engine)
            .function(
                "double mixed_scalars(int, float, double, int64, uint, bool, int8, uint16)",
                &MixedScalars)
            .function(
                "void ref_roundtrip(const int &in, const int &in, int &out, int &out)",
                &RefRoundtrip);

        NativeValueClass<Vec3>(engine, "Vec3", asOBJ_POD | asOBJ_APP_CLASS_ALLFLOATS)
            .constructor_function("float x, float y, float z", &ConstructVec3)
            .property("float x", asOFFSET(Vec3, x))
            .property("float y", asOFFSET(Vec3, y))
            .property("float z", asOFFSET(Vec3, z))
            .method("Vec3 scaled_copy(float s) const", &Vec3::ScaledCopy)
            .method("float dot(const Vec3 &in) const", &Vec3::Dot);

        NativeValueClass<TrackedVec3>(
            engine,
            "TrackedVec3",
            asOBJ_APP_CLASS_ALLFLOATS | asOBJ_APP_CLASS_MORE_CONSTRUCTORS)
            .behaviours_by_traits()
            .constructor<float, float, float>("float x, float y, float z")
            .property("float x", asOFFSET(TrackedVec3, x))
            .property("float y", asOFFSET(TrackedVec3, y))
            .property("float z", asOFFSET(TrackedVec3, z))
            .method("TrackedVec3 scaled_copy(float s) const", &TrackedVec3::ScaledCopy);

        NativeRefClass<AbiBase>(engine, "AbiBase", asOBJ_NOCOUNT)
            .method("int add_weighted(int, float)", &AbiBase::AddWeighted)
            .method("double read_metric(int, double) const", &AbiBase::ReadMetric)
            .method("const Vec3 &get_anchor() const", &AbiBase::GetAnchor);

        NativeRefClass<AbiHandle>(engine, "AbiHandle")
            .factory_function("int value", &AbiHandle::Create)
            .addref(&AbiHandle::AddRef)
            .release(&AbiHandle::Release)
            .method("int get_id() const", &AbiHandle::GetId)
            .method("void set_id(int)", &AbiHandle::SetId)
            .method("int get_ref_count() const", &AbiHandle::GetRefCount);

        NativeGlobal(engine)
            .function("void vec3_ref_roundtrip(const Vec3 &in, const Vec3 &in, Vec3 &out, Vec3 &out)", &Vec3RefRoundtrip)
            .function("Vec3 add_vec3_value(Vec3, Vec3)", &AddVec3Value)
            .function("TrackedVec3 add_tracked_vec3_value(TrackedVec3, TrackedVec3)", &AddTrackedVec3Value)
            .function("AbiHandle@ maybe_make_handle(int, bool)", &MaybeMakeHandle)
            .function("int inspect_handle(AbiHandle@)", &InspectHandle)
            .function("AbiHandle@ pass_through_handle(AbiHandle@)", &PassThroughHandle);
    } catch (const std::exception& ex) {
        error = ex.what();
        return asERROR;
    } catch (...) {
        error = "Unknown exception during native ABI registration";
        return asERROR;
    }

    if (g_bindState.failed) {
        error = g_bindState.detail.empty() ? "asbind20 registration failed" : g_bindState.detail;
        return g_bindState.code < 0 ? g_bindState.code : asERROR;
    }

    return asSUCCESS;
}

bool ExecuteAbiFunction(
    asIScriptContext& ctx,
    asIScriptModule& mod,
    const char* decl,
    int& outResult,
    AbiBase* baseArg = nullptr) {
    asIScriptFunction* fn = mod.GetFunctionByDecl(decl);
    if (fn == nullptr) {
        std::cerr << "[native-abi] FAIL: missing script function '" << decl << "'\n";
        return false;
    }
    if (ctx.Prepare(fn) < 0) {
        std::cerr << "[native-abi] FAIL: Prepare failed for '" << decl << "'\n";
        return false;
    }
    if (baseArg != nullptr && ctx.SetArgObject(0, baseArg) < 0) {
        std::cerr << "[native-abi] FAIL: SetArgObject failed for '" << decl << "'\n";
        return false;
    }
    if (ctx.Execute() != asEXECUTION_FINISHED) {
        std::cerr << "[native-abi] FAIL: execution failed for '" << decl << "'\n";
        ctx.Unprepare();
        return false;
    }
    outResult = static_cast<int>(ctx.GetReturnDWord());
    ctx.Unprepare();
    return true;
}

bool RunNativeAbiCase() {
    if (!CheckNativeEnvironment("native-abi")) {
        return false;
    }

    MessageCollector collector;
    ScriptEngineConfig config;
    config.messageSink = CollectMessage;
    config.messageUserData = &collector;
    config.applicationRegistrar = RegisterNativeAbiBindings;

    ScriptEngine engine;
    std::string initError;
    if (!engine.Initialize(config, initError)) {
        std::cerr << "[native-abi] FAIL: ScriptEngine::Initialize failed: " << initError << "\n";
        PrintMessages("native-abi", collector.messages);
        return false;
    }

    const char* abiScript = R"as(
int test_mixed_scalars() {
    double r1 = mixed_scalars(3, 1.5f, 2.25, 1000, 40, true, -7, 5);
    double r2 = mixed_scalars(-2, 0.5f, 0.25, 100, 10, false, 3, 2);
    if (r1 != 1044.75) return 1;
    if (r2 != -86.25) return 2;
    return 0;
}

int test_virtual_and_const(AbiBase@ obj) {
    if (obj is null) return 1;
    int added = obj.add_weighted(3, 2.5f);
    double metric = obj.read_metric(2, 0.25);
    Vec3 a = obj.get_anchor();
    if (added != 11) return 2;
    if (metric != 22.75) return 3;
    if (a.x != 1.0f || a.y != 2.0f || a.z != 3.0f) return 4;
    return 0;
}

int test_ref_roundtrip() {
    int acc = 0;
    int doubled = 0;
    ref_roundtrip(5, 10, acc, doubled);
    if (acc != 15 || doubled != 30) return 1;

    Vec3 vAcc;
    Vec3 vDiff;
    vec3_ref_roundtrip(Vec3(1.5f, 2.0f, 2.5f), Vec3(5.0f, 6.0f, 7.0f), vAcc, vDiff);
    if (vAcc.x != 6.5f || vAcc.y != 8.0f || vAcc.z != 9.5f) return 2;
    if (vDiff.x != 3.5f || vDiff.y != 4.0f || vDiff.z != 4.5f) return 3;
    return 0;
}

int test_vec3_values() {
    Vec3 sum = add_vec3_value(Vec3(1.25f, -2.5f, 3.0f), Vec3(0.75f, 4.0f, -1.5f));
    if (sum.x != 2.0f || sum.y != 1.5f || sum.z != 1.5f) return 1;
    Vec3 scaled = sum.scaled_copy(2.0f);
    if (scaled.x != 4.0f || scaled.y != 3.0f || scaled.z != 3.0f) return 2;
    float d = sum.dot(Vec3(1.0f, 2.0f, 4.0f));
    if (d != 11.0f) return 3;
    return 0;
}

int test_tracked_vec3_values() {
    TrackedVec3 a(1.5f, 2.25f, -3.0f);
    TrackedVec3 b(2.5f, -0.25f, 4.0f);
    TrackedVec3 sum = add_tracked_vec3_value(a, b);
    if (sum.x != 4.0f || sum.y != 2.0f || sum.z != 1.0f) return 1;
    TrackedVec3 scaled = sum.scaled_copy(0.5f);
    if (scaled.x != 2.0f || scaled.y != 1.0f || scaled.z != 0.5f) return 2;
    return 0;
}

int test_handles() {
    AbiHandle@ empty = maybe_make_handle(11, true);
    if (!(empty is null)) return 1;
    if (inspect_handle(empty) != -1) return 2;

    AbiHandle@ h = maybe_make_handle(42, false);
    if (h is null) return 3;
    if (h.get_id() != 42) return 4;
    AbiHandle@ alias = h;
    if (h.get_ref_count() != 2) return 5;
    alias.set_id(77);
    if (h.get_id() != 77) return 6;

    AbiHandle@ round = pass_through_handle(h);
    if (round is null || round.get_id() != 77) return 7;
    if (inspect_handle(round) != 77) return 8;
    if (!(pass_through_handle(null) is null)) return 9;

    AbiHandle@ local = AbiHandle(99);
    if (local.get_id() != 99) return 10;
    return 0;
}
)as";

    CScriptBuilder builder;
    if (builder.StartNewModule(engine.Get(), "hl_stage1_native_abi") < 0) {
        std::cerr << "[native-abi] FAIL: StartNewModule failed\n";
        return false;
    }
    if (builder.AddSectionFromMemory("native_abi_cases.as", abiScript) <= 0) {
        std::cerr << "[native-abi] FAIL: AddSectionFromMemory failed\n";
        return false;
    }
    if (builder.BuildModule() < 0 || collector.hasError) {
        std::cerr << "[native-abi] FAIL: BuildModule failed\n";
        PrintMessages("native-abi", collector.messages);
        return false;
    }

    asIScriptModule* mod = builder.GetModule();
    ContextPtr ctx(engine.Ref().CreateContext());
    if (mod == nullptr || !ctx) {
        std::cerr << "[native-abi] FAIL: missing module or context\n";
        return false;
    }

    int rc = -1;
    if (!ExecuteAbiFunction(*ctx, *mod, "int test_mixed_scalars()", rc) || rc != 0) {
        std::cerr << "[native-abi] mixed-scalars: FAIL (code=" << rc << ")\n";
        return false;
    }
    std::cout << "[native-abi] mixed-scalars: PASS\n";

    AbiDerived derived;
    if (!ExecuteAbiFunction(*ctx, *mod, "int test_virtual_and_const(AbiBase@)", rc, &derived) || rc != 0) {
        std::cerr << "[native-abi] virtual-and-const: FAIL (code=" << rc << ")\n";
        return false;
    }
    if (derived.baseValue != 6 || derived.extra != 5 || !ExactEqual(derived.ReadMetric(2, 0.25), 22.75)) {
        std::cerr << "[native-abi] virtual-and-const: FAIL (post-state mismatch)\n";
        return false;
    }
    std::cout << "[native-abi] virtual-and-const: PASS\n";

    if (!ExecuteAbiFunction(*ctx, *mod, "int test_ref_roundtrip()", rc) || rc != 0) {
        std::cerr << "[native-abi] ref-roundtrip: FAIL (code=" << rc << ")\n";
        return false;
    }
    std::cout << "[native-abi] ref-roundtrip: PASS\n";

    if (!ExecuteAbiFunction(*ctx, *mod, "int test_vec3_values()", rc) || rc != 0) {
        std::cerr << "[native-abi] vec3-by-value: FAIL (code=" << rc << ")\n";
        return false;
    }
    std::cout << "[native-abi] vec3-by-value: PASS\n";

    TrackedVec3::ResetCounters();
    if (!ExecuteAbiFunction(*ctx, *mod, "int test_tracked_vec3_values()", rc) || rc != 0) {
        std::cerr << "[native-abi] tracked-vec3-by-value: FAIL (code=" << rc << ")\n";
        return false;
    }
    if (TrackedVec3::s_live != 0 ||
        TrackedVec3::s_ctors + TrackedVec3::s_copyCtors != TrackedVec3::s_dtors ||
        TrackedVec3::s_copyCtors <= 0) {
        std::cerr << "[native-abi] tracked-vec3-by-value: FAIL (ctors=" << TrackedVec3::s_ctors
                  << " copies=" << TrackedVec3::s_copyCtors
                  << " assigns=" << TrackedVec3::s_assigns
                  << " dtors=" << TrackedVec3::s_dtors
                  << " live=" << TrackedVec3::s_live << ")\n";
        return false;
    }
    std::cout << "[native-abi] tracked-vec3-by-value: PASS (ctors=" << TrackedVec3::s_ctors
              << " copies=" << TrackedVec3::s_copyCtors
              << " assigns=" << TrackedVec3::s_assigns
              << " dtors=" << TrackedVec3::s_dtors
              << " live=" << TrackedVec3::s_live << ")\n";

    AbiHandle::ResetCounters();
    if (!ExecuteAbiFunction(*ctx, *mod, "int test_handles()", rc) || rc != 0) {
        std::cerr << "[native-abi] handles-refcount-null: FAIL (code=" << rc << ")\n";
        return false;
    }
    if (AbiHandle::s_created <= 0 ||
        AbiHandle::s_created != AbiHandle::s_destroyed ||
        AbiHandle::s_created + AbiHandle::s_addRefs != AbiHandle::s_releases ||
        AbiHandle::s_addRefs <= 0) {
        std::cerr << "[native-abi] handles-refcount-null: FAIL (created=" << AbiHandle::s_created
                  << " destroyed=" << AbiHandle::s_destroyed
                  << " addref=" << AbiHandle::s_addRefs
                  << " release=" << AbiHandle::s_releases << ")\n";
        return false;
    }
    std::cout << "[native-abi] handles-refcount-null: PASS (created=" << AbiHandle::s_created
              << " destroyed=" << AbiHandle::s_destroyed
              << " addref=" << AbiHandle::s_addRefs
              << " release=" << AbiHandle::s_releases << ")\n";

    ctx.reset();
    if (engine.Ref().DiscardModule("hl_stage1_native_abi") < 0) {
        std::cerr << "[native-abi] FAIL: DiscardModule failed\n";
        return false;
    }
    engine.Ref().GarbageCollect(asGC_FULL_CYCLE);

    const int remainingRefs = engine.Shutdown();
    if (remainingRefs != 0) {
        std::cerr << "[native-abi] FAIL: ScriptEngine::Shutdown returned remaining refs " << remainingRefs << "\n";
        return false;
    }

    std::cout << "[native-abi] PASS\n";
    return true;
}

}

int main(int argc, char** argv) {
    if (argc < 3 || std::strcmp(argv[1], "--case") != 0) {
        std::cerr << "Usage:\n"
                  << "  script_smoke --case smoke <absolute path to scripts/test.as>\n"
                  << "  script_smoke --case native-abi\n";
        return 2;
    }

    const std::string_view testCase(argv[2]);
    if (testCase == "smoke") {
        if (argc != 4) {
            std::cerr << "Usage: script_smoke --case smoke <absolute path to scripts/test.as>\n";
            return 2;
        }
        return RunSmokeCase(Utf8ToPath(argv[3])) ? 0 : 1;
    }

    if (testCase == "native-abi") {
        if (argc != 3) {
            std::cerr << "Usage: script_smoke --case native-abi\n";
            return 2;
        }
        return RunNativeAbiCase() ? 0 : 1;
    }

    std::cerr << "Unknown case: " << testCase << "\n";
    return 2;
}

#include "scripting/core/ScriptJitManager.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <sstream>

#ifdef HL_ENABLE_JIT
#include <angelsea.hpp>
#include <scriptarray/scriptarray.h>

extern "C" {
using asea_poll_steps_cb = void (*)(asIScriptContext* ctx, asDWORD steps);
void asea_set_poll_steps_callback(asea_poll_steps_cb cb);
}
#endif
#include "scripting/core/ScriptContextPool.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

#ifdef HL_ENABLE_JIT
namespace {

struct ArrayLayoutProbe : CScriptArray {
    static auto BufferMember() {
        return &ArrayLayoutProbe::buffer;
    }
};

bool ComputeScriptArrayLayout(angelsea::JitConfig::ArrayAccess& out) {
    asIScriptEngine* probeEngine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    if (probeEngine == nullptr) {
        return false;
    }
    RegisterScriptArray(probeEngine, true);
    asITypeInfo* type = probeEngine->GetTypeInfoByDecl("array<int>");
    if (type == nullptr) {
        probeEngine->ShutDownAndRelease();
        return false;
    }
    CScriptArray* sample = CScriptArray::Create(type, asUINT{3});
    if (sample == nullptr) {
        probeEngine->ShutDownAndRelease();
        return false;
    }

    struct BufferHeader {
        asDWORD capacity;
        asDWORD count;
    };

    auto& buffer = (*sample).*ArrayLayoutProbe::BufferMember();
    const asPWORD countOffset = offsetof(BufferHeader, count);
    sample->Reserve(8);
    const asPWORD dataOffset = reinterpret_cast<asPWORD>(sample->At(0)) - reinterpret_cast<asPWORD>(buffer);
    asUINT count = 0;
    std::memcpy(&count, reinterpret_cast<const char*>(buffer) + countOffset, sizeof(count));

    const bool ok = (dataOffset >= sizeof(BufferHeader)) && (count == sample->GetSize());
    const asPWORD bufferOffset = reinterpret_cast<asPWORD>(&buffer) - reinterpret_cast<asPWORD>(sample);

    sample->Release();
    probeEngine->ShutDownAndRelease();

    if (!ok) {
        return false;
    }
    out.template_name = "array";
    out.template_namespace = "";
    out.index_method = "opIndex";
    out.buffer_offset = bufferOffset;
    out.count_offset = countOffset;
    out.data_offset = dataOffset;
    return true;
}

const angelsea::JitConfig::ArrayAccess& CachedArrayLayout() {
    static angelsea::JitConfig::ArrayAccess cached{};
    static const bool valid = ComputeScriptArrayLayout(cached);
    (void)valid;
    return cached;
}

} // namespace
#endif

ScriptJitManager::ScriptJitManager() noexcept = default;
ScriptJitManager::~ScriptJitManager() noexcept {
    ResetAfterEngineShutdown();
}

JitOptions ScriptJitManager::MakePreset(JitMode mode) noexcept {
    JitOptions opts;
    opts.mode = mode;
    if (mode == JitMode::Off) {
        opts.registerLocals = false;
        opts.directNativeCall = false;
        opts.fastScriptReturn = false;
        opts.arrayAccessFastPath = false;
        opts.stackElision = false;
        opts.ignoreSuspend = false;
        opts.ignoreContextInspect = false;
        opts.vec3Intrinsic = false;
        opts.mathIntrinsic = false;
        opts.entVarsUnchecked = false;
        opts.eager = false;
        opts.useBuiltinExpect = false;
        opts.hitsBeforeCompile = 0;
        opts.mirOptLevel = 0;
    } else if (mode == JitMode::SafeFast) {
        opts.registerLocals = true;
        opts.directNativeCall = true;
        opts.fastScriptReturn = true;
        opts.arrayAccessFastPath = true;
        opts.stackElision = true;
        opts.ignoreSuspend = false;
        opts.ignoreContextInspect = false;
        opts.backedgeSuspendPoll = true;
        opts.vec3Intrinsic = true;
        opts.mathIntrinsic = true;
        opts.entVarsUnchecked = false;
        opts.podCtorIntrinsic = true;
        opts.scalarReplaceVec3 = true;
        opts.hoistLoopGuards = true;
        opts.inlineEntVarsRefcount = true;
        opts.eager = false;
        opts.useBuiltinExpect = true;
        opts.hitsBeforeCompile = 250;
        opts.mirOptLevel = 2;
    } else {
        opts.registerLocals = true;
        opts.directNativeCall = true;
        opts.fastScriptReturn = true;
        opts.arrayAccessFastPath = true;
        opts.stackElision = true;
        opts.ignoreSuspend = true;
        opts.ignoreContextInspect = true;
        opts.backedgeSuspendPoll = false;
        opts.vec3Intrinsic = true;
        opts.mathIntrinsic = true;
        opts.entVarsUnchecked = true;
        opts.podCtorIntrinsic = true;
        opts.scalarReplaceVec3 = true;
        opts.hoistLoopGuards = true;
        opts.inlineEntVarsRefcount = true;
        opts.eager = true;
        opts.useBuiltinExpect = true;
        opts.hitsBeforeCompile = 0;
        opts.mirOptLevel = 2;
    }
    return opts;
}

const char* ScriptJitManager::BackendName() noexcept {
#ifdef HL_ENABLE_JIT
#if defined(ASEA_NO_MIR) && ASEA_NO_MIR
    return "aot-x86";
#else
    return "mir-jit-x64";
#endif
#else
    return "disabled";
#endif
}

bool ScriptJitManager::HasMirBackend() noexcept {
#ifdef HL_ENABLE_JIT
#if defined(ASEA_NO_MIR) && ASEA_NO_MIR
    return false;
#else
    return true;
#endif
#else
    return false;
#endif
}

const char* ScriptJitManager::AotExtension() noexcept {
#ifdef _WIN32
    return ".aot.dll";
#else
    return ".aot.so";
#endif
}

bool ScriptJitManager::Attach(asIScriptEngine& engine, const JitOptions& options, std::string& outError,
                              const EntVarsLayoutDesc* entVarsLayout) {
    outError.clear();
    if (m_jitHandle != nullptr || m_engine != nullptr) {
        DetachBeforeEngineShutdown();
        ResetAfterEngineShutdown();
    }
    m_options = options;
    m_stats = JitStats{};

    if (options.mode == JitMode::Off) {
        m_engine = &engine;
        return true;
    }

#ifndef HL_ENABLE_JIT
    m_engine = &engine;
    outError = "JIT support was not compiled into this binary (HL_ENABLE_JIT=OFF)";
    return true;
#else
    int rc = engine.SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);
    if (rc < 0) {
        outError = "Failed to set asEP_INCLUDE_JIT_INSTRUCTIONS: " + std::to_string(rc);
        return false;
    }
    rc = engine.SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
    if (rc < 0) {
        outError = "Failed to set asEP_JIT_INTERFACE_VERSION=2: " + std::to_string(rc);
        return false;
    }
    if (options.ignoreSuspend) {
        rc = engine.SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, 1);
        if (rc < 0) {
            outError = "Failed to set asEP_BUILD_WITHOUT_LINE_CUES=1: " + std::to_string(rc);
            return false;
        }
    }

    angelsea::JitConfig cfg;
    cfg.triggers.hits_before_func_compile = options.hitsBeforeCompile;
    cfg.triggers.eager = options.eager;
    cfg.mir_optimization_level = options.mirOptLevel;
    cfg.hack_ignore_suspend = options.ignoreSuspend;
    cfg.hack_ignore_context_inspect = options.ignoreContextInspect;
    cfg.backedge_suspend_poll = options.backedgeSuspendPoll;
    cfg.vec3_intrinsic.enabled = options.vec3Intrinsic;
    cfg.math_intrinsic.enabled = options.mathIntrinsic;
    cfg.scalar_replace_vec3 = options.scalarReplaceVec3;
    cfg.hoist_loop_guards = options.hoistLoopGuards;
    if (options.podCtorIntrinsic && (options.ignoreSuspend || options.backedgeSuspendPoll)) {
        using PK = angelsea::JitConfig::PodCtorIntrinsic::Kind;
        cfg.pod_ctor_intrinsic.entries = {
            {"Vector", PK::ZeroInit, 12, 0}, {"Vector", PK::Vec3XYZ, 12, 0}, {"EHANDLE", PK::FillInt32, 20, -1},
            {"Task", PK::ZeroInit, 8, 0},    {"Task", PK::IntFloat, 8, 0},
        };
    }
    if (entVarsLayout != nullptr && entVarsLayout->valid && (options.ignoreSuspend || options.backedgeSuspendPoll)) {
        using FK = angelsea::JitConfig::EntVarsIntrinsic::FieldKind;
        auto& ev = cfg.entvars_intrinsic;
        ev.type_name = "entvars_t";
        ev.unchecked = options.entVarsUnchecked;
        ev.raw_ptr_offset = entVarsLayout->rawPtrOffset;
        ev.live_epoch_ptr_offset = entVarsLayout->liveEpochPtrOffset;
        ev.cached_epoch_offset = entVarsLayout->cachedEpochOffset;
        ev.live_free_ptr_offset = entVarsLayout->liveFreePtrOffset;
        ev.live_serial_ptr_offset = entVarsLayout->liveSerialPtrOffset;
        ev.cached_serial_offset = entVarsLayout->cachedSerialOffset;
        ev.is_loading_ptr_offset = entVarsLayout->isLoadingPtrOffset;
        ev.refcount_offset = entVarsLayout->refCountOffset;
        ev.inline_refcount = options.inlineEntVarsRefcount;
        ev.fields = {
            {"get_health", FK::FloatGet, entVarsLayout->fieldHealth},
            {"set_health", FK::FloatSet, entVarsLayout->fieldHealth},
            {"get_max_health", FK::FloatGet, entVarsLayout->fieldMaxHealth},
            {"set_max_health", FK::FloatSet, entVarsLayout->fieldMaxHealth},
            {"get_yaw_speed", FK::FloatGet, entVarsLayout->fieldYawSpeed},
            {"set_yaw_speed", FK::FloatSet, entVarsLayout->fieldYawSpeed},
            {"get_nextthink", FK::FloatGet, entVarsLayout->fieldNextThink},
            {"set_nextthink", FK::FloatSet, entVarsLayout->fieldNextThink},
            {"get_deadflag", FK::IntGet, entVarsLayout->fieldDeadFlag},
            {"set_deadflag", FK::IntSet, entVarsLayout->fieldDeadFlag},
            {"get_flags", FK::IntGet, entVarsLayout->fieldFlags},
            {"set_flags", FK::IntSet, entVarsLayout->fieldFlags},
            {"get_body", FK::IntGet, entVarsLayout->fieldBody},
            {"set_body", FK::IntSet, entVarsLayout->fieldBody},
            {"get_effects", FK::IntGet, entVarsLayout->fieldEffects},
            {"set_effects", FK::IntSet, entVarsLayout->fieldEffects},
            {"get_weapons", FK::IntGet, entVarsLayout->fieldWeapons},
            {"set_weapons", FK::IntSet, entVarsLayout->fieldWeapons},
            {"get_spawnflags", FK::IntGet, entVarsLayout->fieldSpawnFlags},
            {"set_spawnflags", FK::IntSet, entVarsLayout->fieldSpawnFlags},
            {"get_origin", FK::VecGet, entVarsLayout->fieldOrigin},
            {"set_origin", FK::VecSet, entVarsLayout->fieldOrigin},
            {"get_angles", FK::VecGet, entVarsLayout->fieldAngles},
            {"set_angles", FK::VecSet, entVarsLayout->fieldAngles},
            {"get_v_angle", FK::VecGet, entVarsLayout->fieldVAngle},
            {"set_v_angle", FK::VecSet, entVarsLayout->fieldVAngle},
            {"get_velocity", FK::VecGet, entVarsLayout->fieldVelocity},
            {"set_velocity", FK::VecSet, entVarsLayout->fieldVelocity},
            {"get_punchangle", FK::VecGet, entVarsLayout->fieldPunchAngle},
            {"set_punchangle", FK::VecSet, entVarsLayout->fieldPunchAngle},
        };
    }
    cfg.experimental_register_locals = options.registerLocals;
    cfg.experimental_direct_native_call = options.directNativeCall;
    cfg.experimental_fast_script_return = options.fastScriptReturn;
    cfg.experimental_stack_elision = options.stackElision;
    cfg.c.use_builtin_expect = options.useBuiltinExpect;

    if (options.arrayAccessFastPath && (options.ignoreSuspend || options.backedgeSuspendPoll)) {
        const auto& layout = CachedArrayLayout();
        if (!layout.template_name.empty()) {
            cfg.array_access = layout;
        }
    } else {
        cfg.array_access = {};
    }

    try {
        m_jitHandle = new angelsea::Jit(cfg, engine);
    } catch (const std::exception& ex) {
        outError = std::string("angelsea::Jit init exception: ") + ex.what();
        return false;
    } catch (...) {
        outError = "angelsea::Jit init unknown exception";
        return false;
    }

    auto* jitPtr = static_cast<angelsea::Jit*>(m_jitHandle);
    rc = engine.SetJITCompiler(jitPtr);
    if (rc < 0) {
        delete jitPtr;
        m_jitHandle = nullptr;
        outError = "SetJITCompiler failed with code " + std::to_string(rc);
        return false;
    }

    if (options.backedgeSuspendPoll && !options.ignoreSuspend) {
        asea_set_poll_steps_callback(&ScriptContextPool::JitPollStepsTrampoline);
    }

    m_engine = &engine;
    return true;
#endif
}

void ScriptJitManager::DetachBeforeEngineShutdown() noexcept {
    if (m_engine != nullptr) {
#ifdef HL_ENABLE_JIT
        if (m_jitHandle != nullptr) {
            if (m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
                asea_set_poll_steps_callback(nullptr);
            }
            m_engine->SetJITCompiler(nullptr);
        }
#endif
    }
}

void ScriptJitManager::ResetAfterEngineShutdown() noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr && m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
        asea_set_poll_steps_callback(nullptr);
    }
    delete static_cast<angelsea::Jit*>(m_jitHandle);
    m_jitHandle = nullptr;
#endif
    m_engine = nullptr;
}

bool ScriptJitManager::IsAttached() const noexcept {
#ifdef HL_ENABLE_JIT
    return m_jitHandle != nullptr;
#else
    return false;
#endif
}

JitMode ScriptJitManager::GetMode() const noexcept {
    return m_options.mode;
}

const JitOptions& ScriptJitManager::GetOptions() const noexcept {
    return m_options;
}

const JitStats& ScriptJitManager::GetStats() const noexcept {
    return m_stats;
}

std::size_t ScriptJitManager::TryLoadAot(asIScriptModule& module, const std::string& aotBasePath,
                                         std::string& outDiagnostic) {
    outDiagnostic.clear();
#ifndef HL_ENABLE_JIT
    (void)module;
    (void)aotBasePath;
    return 0;
#else
    auto* jitPtr = static_cast<angelsea::Jit*>(m_jitHandle);
    if (jitPtr == nullptr || m_options.mode == JitMode::Off) {
        return 0;
    }
    const std::string libPath = aotBasePath + AotExtension();
    const std::string manifestPath = aotBasePath + ".externs";
    std::error_code ec;
    if (!std::filesystem::exists(libPath, ec) || !std::filesystem::exists(manifestPath, ec)) {
        return 0;
    }
    const std::size_t loaded = jitPtr->LoadAot(module, libPath.c_str(), manifestPath.c_str());
    if (loaded > 0) {
        ++m_stats.aotModulesLoaded;
        m_stats.aotFunctionsLoaded += loaded;
        outDiagnostic = "loaded " + std::to_string(loaded) + " AOT functions from " + libPath;
    } else {
        ++m_stats.aotFallbacks;
        outDiagnostic = "AOT rejected or mismatched (fallback to VM): " + libPath;
    }
    return loaded;
#endif
}

bool ScriptJitManager::ExportModuleC(asIScriptModule& module, const std::string& outBasePath, std::string& outError) {
    outError.clear();
#ifndef HL_ENABLE_JIT
    (void)module;
    (void)outBasePath;
    outError = "HL_ENABLE_JIT is disabled";
    return false;
#else
    auto* jitPtr = static_cast<angelsea::Jit*>(m_jitHandle);
    if (jitPtr == nullptr) {
        outError = "JIT compiler is not attached";
        return false;
    }
    if (!jitPtr->ExportModuleC(module, outBasePath.c_str())) {
        outError = "Jit::ExportModuleC failed for " + outBasePath;
        return false;
    }
    return true;
#endif
}

std::string ScriptJitManager::FormatStatus() const {
    std::ostringstream oss;
    oss << "[hl_as] jit"
        << " backend=" << BackendName() << " attached=" << (IsAttached() ? 1 : 0)
        << " mode=" << static_cast<int>(m_options.mode) << " reg_locals=" << (m_options.registerLocals ? 1 : 0)
        << " direct_native=" << (m_options.directNativeCall ? 1 : 0)
        << " array_fast=" << (m_options.arrayAccessFastPath ? 1 : 0)
        << " ignore_suspend=" << (m_options.ignoreSuspend ? 1 : 0) << " aot_mods=" << m_stats.aotModulesLoaded
        << " aot_funcs=" << m_stats.aotFunctionsLoaded << " aot_fallbacks=" << m_stats.aotFallbacks;
    return oss.str();
}

} // namespace hl::scripting

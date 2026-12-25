#include "scripting/core/ScriptJitManager.h"

#include <cstddef>
#include <cstring>
#include <sstream>

#ifdef HL_ENABLE_JIT
#include <scriptarray/scriptarray.h>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitCpuFeatures.h"
#endif
#include "scripting/core/ScriptContextPool.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

#ifdef HL_ENABLE_JIT
namespace jit_manager_detail {

struct ArrayLayoutProbe : CScriptArray {
    static auto BufferMember() {
        return &ArrayLayoutProbe::buffer;
    }
};

bool ComputeScriptArrayLayout(jit::ArrayAccessLayout& out) {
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
    out.templateName = "array";
    out.templateNamespace = "";
    out.indexMethod = "opIndex";
    out.bufferOffset = bufferOffset;
    out.countOffset = countOffset;
    out.dataOffset = dataOffset;
    return true;
}

const jit::ArrayAccessLayout& CachedArrayLayout() {
    static jit::ArrayAccessLayout cached{};
    static const bool valid = ComputeScriptArrayLayout(cached);
    (void)valid;
    return cached;
}

JitStats CopyStats(const jit::JitCompilerStats& src) noexcept {
    JitStats dst;
    dst.compiledFunctions = src.compiledFunctions;
    dst.releasedFunctions = src.releasedFunctions;
    dst.fallbackFunctions = src.fallbackFunctions;
    dst.totalCodeBytes = src.totalCodeBytes;
    dst.activeCodeBytes = src.activeCodeBytes;
    dst.intrinsicHits = src.intrinsicHits;
    dst.directNativeCalls = src.directNativeCalls;
    dst.inlinedCallees = src.inlinedCallees;
    dst.hoistedGuards = src.hoistedGuards;
    return dst;
}

} // namespace jit_manager_detail
using namespace jit_manager_detail;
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
        opts.backedgeSuspendPoll = false;
        opts.vec3Intrinsic = false;
        opts.mathIntrinsic = false;
        opts.entVarsUnchecked = false;
        opts.inlineSmallCallees = false;
        opts.eager = false;
        opts.hitsBeforeCompile = 0;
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
        opts.inlineSmallCallees = true;
        opts.eager = false;
        opts.hitsBeforeCompile = 8;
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
        opts.inlineSmallCallees = true;
        opts.eager = true;
        opts.hitsBeforeCompile = 0;
    }
    return opts;
}

const char* ScriptJitManager::BackendName() noexcept {
#ifdef HL_ENABLE_JIT
#if defined(__x86_64__) || defined(_M_X64)
    return "asmjit-x64";
#else
    return "asmjit-x86";
#endif
#else
    return "disabled";
#endif
}

bool ScriptJitManager::HasNativeJitBackend() noexcept {
#ifdef HL_ENABLE_JIT
    return jit::DetectCpuCapabilities().hasSse2;
#else
    return false;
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
    m_lastStats = JitStats{};

    if (options.mode == JitMode::Off) {
        m_engine = &engine;
        return true;
    }

#ifndef HL_ENABLE_JIT
    m_engine = &engine;
    outError = "JIT support was not compiled into this binary (HL_ENABLE_JIT=OFF)";
    return true;
#else
    const jit::CpuCapabilities caps = jit::DetectCpuCapabilities();
    if (!caps.hasSse2) {
        m_engine = &engine;
        outError = "SSE2 CPU feature not detected; falling back to AngelScript VM";
        return true;
    }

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

    jit::JitConfig cfg;
    cfg.eager = options.eager;
    cfg.hitsBeforeCompile = options.hitsBeforeCompile;
    cfg.registerLocals = options.registerLocals;
    cfg.directNativeCall = options.directNativeCall;
    cfg.fastScriptReturn = options.fastScriptReturn;
    cfg.backedgeSuspendPoll = options.backedgeSuspendPoll;
    cfg.ignoreSuspend = options.ignoreSuspend;
    cfg.vec3Intrinsic = options.vec3Intrinsic;
    cfg.mathIntrinsic = options.mathIntrinsic;
    cfg.podCtorIntrinsic = options.podCtorIntrinsic;
    cfg.scalarReplaceVec3 = options.scalarReplaceVec3;
    cfg.hoistLoopGuards = options.hoistLoopGuards;
    cfg.inlineEntVarsRefcount = options.inlineEntVarsRefcount;
    cfg.entVarsUnchecked = options.entVarsUnchecked;
    cfg.inlineSmallCallees = options.inlineSmallCallees;
    cfg.arrayAccessFastPath = options.arrayAccessFastPath && (options.ignoreSuspend || options.backedgeSuspendPoll);
    if (cfg.arrayAccessFastPath) {
        cfg.arrayAccess = CachedArrayLayout();
    }
    if (options.podCtorIntrinsic && (options.ignoreSuspend || options.backedgeSuspendPoll)) {
        using PK = jit::PodCtorKind;
        cfg.podCtors = {
            {"Vector", PK::ZeroInit, 12, 0}, {"Vector", PK::Vec3XYZ, 12, 0}, {"EHANDLE", PK::FillInt32, 20, -1},
            {"Task", PK::ZeroInit, 8, 0},    {"Task", PK::IntFloat, 8, 0},
        };
    }
    if (entVarsLayout != nullptr && entVarsLayout->valid && (options.ignoreSuspend || options.backedgeSuspendPoll)) {
        using FK = jit::EntVarsFieldKind;
        auto& ev = cfg.entVars;
        ev.typeName = "entvars_t";
        ev.unchecked = options.entVarsUnchecked;
        ev.inlineRefcount = options.inlineEntVarsRefcount;
        ev.rawPtrOffset = entVarsLayout->rawPtrOffset;
        ev.liveEpochPtrOffset = entVarsLayout->liveEpochPtrOffset;
        ev.cachedEpochOffset = entVarsLayout->cachedEpochOffset;
        ev.liveFreePtrOffset = entVarsLayout->liveFreePtrOffset;
        ev.liveSerialPtrOffset = entVarsLayout->liveSerialPtrOffset;
        ev.cachedSerialOffset = entVarsLayout->cachedSerialOffset;
        ev.isLoadingPtrOffset = entVarsLayout->isLoadingPtrOffset;
        ev.refCountOffset = entVarsLayout->refCountOffset;
        ev.fields.clear();
        ev.fields.reserve(entVarsLayout->fields.size() * 2);
        for (const auto& f : entVarsLayout->fields) {
            if (f.name == nullptr) {
                continue;
            }
            const std::string base(f.name);
            switch (f.kind) {
            case EntVarsIntrinsicKind::Float:
                ev.fields.push_back({"get_" + base, FK::FloatGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::FloatSet, f.rawOffset});
                break;
            case EntVarsIntrinsicKind::Int:
                ev.fields.push_back({"get_" + base, FK::IntGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::IntSet, f.rawOffset});
                break;
            case EntVarsIntrinsicKind::Vec:
                ev.fields.push_back({"get_" + base, FK::VecGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::VecSet, f.rawOffset});
                break;
            }
        }
    }

    auto* jitPtr = new jit::AsmJitCompiler(cfg, engine);
    rc = engine.SetJITCompiler(jitPtr);
    if (rc < 0) {
        delete jitPtr;
        outError = "SetJITCompiler failed with code " + std::to_string(rc);
        return false;
    }

    if (options.backedgeSuspendPoll && !options.ignoreSuspend) {
        jit::SetPollStepsCallback(&ScriptContextPool::JitPollStepsTrampoline);
    }

    m_jitHandle = jitPtr;
    m_engine = &engine;
    return true;
#endif
}

void ScriptJitManager::DetachBeforeEngineShutdown() noexcept {
    if (m_engine != nullptr) {
#ifdef HL_ENABLE_JIT
        if (m_jitHandle != nullptr) {
            auto* jitPtr = static_cast<jit::AsmJitCompiler*>(m_jitHandle);
            m_lastStats = CopyStats(jitPtr->GetStats());
            if (m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
                jit::SetPollStepsCallback(nullptr);
            }
            // Keep jitCompiler set until ShutDownAndRelease finishes invoking CleanFunction.
        }
#endif
    }
}

void ScriptJitManager::ResetAfterEngineShutdown() noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        auto* jitPtr = static_cast<jit::AsmJitCompiler*>(m_jitHandle);
        m_lastStats = CopyStats(jitPtr->GetStats());
        if (m_options.backedgeSuspendPoll && !m_options.ignoreSuspend) {
            jit::SetPollStepsCallback(nullptr);
        }
        delete jitPtr;
        m_jitHandle = nullptr;
    }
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

JitStats ScriptJitManager::GetStats() const noexcept {
#ifdef HL_ENABLE_JIT
    if (m_jitHandle != nullptr) {
        return CopyStats(static_cast<const jit::AsmJitCompiler*>(m_jitHandle)->GetStats());
    }
#endif
    return m_lastStats;
}

std::string ScriptJitManager::CpuIsaSummary() const {
#ifdef HL_ENABLE_JIT
    return jit::DetectCpuCapabilities().Summary();
#else
    return "disabled";
#endif
}

std::string ScriptJitManager::FormatStatus() const {
    const JitStats s = GetStats();
    std::ostringstream oss;
    oss << "[hl_as] jit"
        << " backend=" << BackendName() << " isa=" << CpuIsaSummary() << " attached=" << (IsAttached() ? 1 : 0)
        << " mode=" << static_cast<int>(m_options.mode) << " compiled_funcs=" << s.compiledFunctions
        << " released_funcs=" << s.releasedFunctions << " fallback_funcs=" << s.fallbackFunctions
        << " code_bytes=" << s.totalCodeBytes << " active_code_bytes=" << s.activeCodeBytes
        << " intrinsics=" << s.intrinsicHits << " direct_native=" << s.directNativeCalls;
    return oss.str();
}

} // namespace hl::scripting

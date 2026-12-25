#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <angelscript.h>

namespace hl::scripting {

struct EntVarsLayoutDesc;

enum class JitMode { Off = 0, SafeFast = 1, MaxPerf = 2 };

struct JitOptions {
    JitMode mode = JitMode::SafeFast;
    bool registerLocals = true;
    bool directNativeCall = true;
    bool fastScriptReturn = true;
    bool arrayAccessFastPath = false;
    bool stackElision = false;
    bool ignoreSuspend = false;
    bool ignoreContextInspect = false;
    bool backedgeSuspendPoll = false;
    bool vec3Intrinsic = false;
    bool mathIntrinsic = false;
    bool entVarsUnchecked = false;
    bool podCtorIntrinsic = false;
    bool scalarReplaceVec3 = false;
    bool hoistLoopGuards = false;
    bool inlineEntVarsRefcount = false;
    bool inlineSmallCallees = true;
    bool eager = false;
    std::size_t hitsBeforeCompile = 250;
};

struct JitStats {
    std::size_t compiledFunctions = 0;
    std::size_t releasedFunctions = 0;
    std::size_t fallbackFunctions = 0;
    std::size_t totalCodeBytes = 0;
    std::size_t activeCodeBytes = 0;
    std::size_t intrinsicHits = 0;
    std::size_t directNativeCalls = 0;
    std::size_t inlinedCallees = 0;
    std::size_t hoistedGuards = 0;
};

class ScriptJitManager {
public:
    ScriptJitManager() noexcept;
    ~ScriptJitManager() noexcept;

    ScriptJitManager(const ScriptJitManager&) = delete;
    ScriptJitManager& operator=(const ScriptJitManager&) = delete;

    static JitOptions MakePreset(JitMode mode) noexcept;
    static const char* BackendName() noexcept;
    static bool HasNativeJitBackend() noexcept;

    bool Attach(asIScriptEngine& engine, const JitOptions& options, std::string& outError,
                const EntVarsLayoutDesc* entVarsLayout = nullptr);
    void DetachBeforeEngineShutdown() noexcept;
    void ResetAfterEngineShutdown() noexcept;

    bool IsAttached() const noexcept;
    JitMode GetMode() const noexcept;
    const JitOptions& GetOptions() const noexcept;
    JitStats GetStats() const noexcept;
    std::string CpuIsaSummary() const;

    std::string FormatStatus() const;

private:
    asIScriptEngine* m_engine = nullptr;
    JitOptions m_options;
    JitStats m_lastStats;
    void* m_jitHandle = nullptr;
};

} // namespace hl::scripting

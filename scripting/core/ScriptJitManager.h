#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include <angelscript.h>

namespace angelsea {
class Jit;
}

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
    bool eager = false;
    bool useBuiltinExpect = true;
    std::size_t hitsBeforeCompile = 1000;
    int mirOptLevel = 2;
};

struct JitStats {
    std::size_t aotModulesLoaded = 0;
    std::size_t aotFunctionsLoaded = 0;
    std::size_t aotFallbacks = 0;
};

class ScriptJitManager {
public:
    ScriptJitManager() noexcept;
    ~ScriptJitManager() noexcept;

    ScriptJitManager(const ScriptJitManager&) = delete;
    ScriptJitManager& operator=(const ScriptJitManager&) = delete;

    static JitOptions MakePreset(JitMode mode) noexcept;
    static const char* BackendName() noexcept;
    static bool HasMirBackend() noexcept;
    static const char* AotExtension() noexcept;

    bool Attach(asIScriptEngine& engine, const JitOptions& options, std::string& outError,
                const EntVarsLayoutDesc* entVarsLayout = nullptr);
    void DetachBeforeEngineShutdown() noexcept;
    void ResetAfterEngineShutdown() noexcept;

    bool IsAttached() const noexcept;
    JitMode GetMode() const noexcept;
    const JitOptions& GetOptions() const noexcept;
    const JitStats& GetStats() const noexcept;

    std::size_t TryLoadAot(asIScriptModule& module, const std::string& aotBasePath, std::string& outDiagnostic);
    bool ExportModuleC(asIScriptModule& module, const std::string& outBasePath, std::string& outError);

    std::string FormatStatus() const;

private:
    asIScriptEngine* m_engine = nullptr;
    JitOptions m_options;
    JitStats m_stats;
    void* m_jitHandle = nullptr;
};

} // namespace hl::scripting

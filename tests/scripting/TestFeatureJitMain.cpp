#include <angelscript.h>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/JitConfig.h"

namespace hl::scripting::tfj_detail {

inline constexpr asPWORD kTfjUserDataType = 0x54464A31u;

void CleanupTfjCompiler(asIScriptEngine* engine) {
    if (engine == nullptr) {
        return;
    }
    auto* jit = static_cast<jit::AsmJitCompiler*>(engine->GetUserData(kTfjUserDataType));
    if (jit != nullptr) {
        if (engine->GetJITCompiler() == jit) {
            engine->SetJITCompiler(nullptr);
        }
        engine->SetUserData(nullptr, kTfjUserDataType);
        delete jit;
    }
}

} // namespace hl::scripting::tfj_detail

extern "C" asIScriptEngine* hl_test_feature_jit_create_engine(asDWORD version) {
    asIScriptEngine* engine = asCreateScriptEngine(version);
    if (engine == nullptr) {
        return nullptr;
    }

    hl::scripting::jit::JitConfig cfg;
    cfg.eager = true;
    cfg.hitsBeforeCompile = 0;
    cfg.backedgeSuspendPoll = false;
    cfg.ignoreSuspend = false;
    cfg.arrayAccessFastPath = false;
    cfg.vec3Intrinsic = false;
    cfg.mathIntrinsic = false;
    cfg.podCtorIntrinsic = false;
    cfg.inlineEntVarsRefcount = false;
    cfg.inlineSmallCallees = false;

    auto* jit = new hl::scripting::jit::AsmJitCompiler(cfg, *engine);
    if (!jit->IsSupported()) {
        delete jit;
        return engine;
    }

    engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);
    engine->SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
    engine->SetJITCompiler(jit);
    engine->SetUserData(jit, hl::scripting::tfj_detail::kTfjUserDataType);
    engine->SetEngineUserDataCleanupCallback(&hl::scripting::tfj_detail::CleanupTfjCompiler,
                                             hl::scripting::tfj_detail::kTfjUserDataType);
    return engine;
}

bool hl_test_feature_jit_validate_bytecode(asIScriptFunction* func, asBYTE* expect) {
    if (func == nullptr || expect == nullptr) {
        return false;
    }
    asUINT len = 0;
    asDWORD* bc = func->GetByteCode(&len);
    if (bc == nullptr) {
        return false;
    }
    for (asUINT n = 0, i = 0; n < len;) {
        const asBYTE c = *reinterpret_cast<asBYTE*>(&bc[n]);
        n += static_cast<asUINT>(asBCTypeSize[asBCInfo[c].type]);
        if (c == asBC_JitEntry || c == asBC_SUSPEND) {
            continue;
        }
        while (expect[i] == asBC_SUSPEND) {
            ++i;
        }
        if (c != expect[i]) {
            return false;
        }
        if (expect[i++] == asBC_RET && n < len) {
            while (n < len) {
                const asBYTE tail = *reinterpret_cast<asBYTE*>(&bc[n]);
                if (tail != asBC_JitEntry && tail != asBC_SUSPEND) {
                    return false;
                }
                n += static_cast<asUINT>(asBCTypeSize[asBCInfo[tail].type]);
            }
            return true;
        }
    }
    return true;
}

#include "scripting/jit/FastCallBridge.h"

#include <algorithm>
#include <cstring>

#include <as_config.h>

#include <as_context.h>
#include <as_scriptengine.h>
#include <as_scriptfunction.h>
#include <as_scriptobject.h>
#include <as_thread.h>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting::jit {

namespace fast_bridge_detail {

std::uint64_t g_fastEntryCount = 0;

bool IsSafeLeafSysCall(const asCScriptEngine* engine, const JitConfig* cfg, asDWORD funcId) noexcept {
    if (engine == nullptr || cfg == nullptr || funcId >= engine->scriptFunctions.GetLength()) {
        return false;
    }
    const asCScriptFunction* cf = engine->scriptFunctions[funcId];
    if (cf == nullptr || cf->funcType != asFUNC_SYSTEM || cf->sysFuncIntf == nullptr) {
        return false;
    }
    if (const auto eit = cfg->nativeEffectFlags.find(cf->id); eit != cfg->nativeEffectFlags.end()) {
        constexpr std::uint32_t kLeafSafe =
            NativeEffectFlags::kNoThrow | NativeEffectFlags::kNoContextObserve | NativeEffectFlags::kNoReentry;
        if ((eit->second & kLeafSafe) == kLeafSafe) {
            return true;
        }
    }
    if (cfg->entVars.IsValid() && cf->objectType != nullptr && cf->objectType->name == cfg->entVars.typeName.c_str()) {
        const char* nm = cf->name.AddressOf();
        if (nm != nullptr) {
            for (const auto& f : cfg->entVars.fields) {
                if (f.methodName == nm) {
                    return true;
                }
            }
        }
    }
    if (cfg->vec3.IsValid() && cf->objectType != nullptr && cf->objectType->name == cfg->vec3.typeName.c_str()) {
        return true;
    }
    return false;
}

bool IsLeafPureBytecode(const asDWORD* bc, asUINT bcLen, const asCScriptEngine* engine, const JitConfig* cfg,
                        bool& outLoopFree) noexcept {
    outLoopFree = true;
    if (bc == nullptr || bcLen == 0) {
        outLoopFree = false;
        return false;
    }
    bool isPure = true;
    asUINT pos = 0;
    while (pos < bcLen) {
        const asEBCInstr op = static_cast<asEBCInstr>(*reinterpret_cast<const asBYTE*>(bc + pos));
        const int sz = asBCTypeSize[asBCInfo[op].type];
        if (sz <= 0 || pos + static_cast<asUINT>(sz) > bcLen) {
            outLoopFree = false;
            return false;
        }
        switch (op) {
        case asBC_JMP:
        case asBC_JZ:
        case asBC_JNZ:
        case asBC_JS:
        case asBC_JNS:
        case asBC_JP:
        case asBC_JNP:
        case asBC_JLowZ:
        case asBC_JLowNZ: {
            int rel = 0;
            if (sz >= 2) {
                std::memcpy(&rel, bc + pos + 1, sizeof(rel));
                if (rel < 0) {
                    outLoopFree = false;
                }
            }
            break;
        }
        case asBC_JMPP:
            outLoopFree = false;
            isPure = false;
            break;
        case asBC_PopPtr:
        case asBC_PshC4:
        case asBC_PshC8:
        case asBC_PshV4:
        case asBC_PshV8:
        case asBC_PshVPtr:
        case asBC_PshRPtr:
        case asBC_PopRPtr:
        case asBC_PshNull:
        case asBC_ClrVPtr:
        case asBC_PSF:
        case asBC_VAR:
        case asBC_SwapPtr:
        case asBC_NOT:
        case asBC_RET:
        case asBC_SUSPEND:
        case asBC_ClrHi:
        case asBC_JitEntry:
        case asBC_LoadThisR:
        case asBC_TZ:
        case asBC_TNZ:
        case asBC_TS:
        case asBC_TNS:
        case asBC_TP:
        case asBC_TNP:
        case asBC_NEGi:
        case asBC_NEGf:
        case asBC_NEGd:
        case asBC_NEGi64:
        case asBC_IncVi:
        case asBC_DecVi:
        case asBC_BNOT:
        case asBC_BNOT64:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA:
        case asBC_BAND64:
        case asBC_BOR64:
        case asBC_BXOR64:
        case asBC_BSLL64:
        case asBC_BSRL64:
        case asBC_BSRA64:
        case asBC_CMPd:
        case asBC_CMPu:
        case asBC_CMPf:
        case asBC_CMPi:
        case asBC_CMPIi:
        case asBC_CMPIf:
        case asBC_CMPIu:
        case asBC_CMPi64:
        case asBC_CMPu64:
        case asBC_CmpPtr:
        case asBC_SetV1:
        case asBC_SetV2:
        case asBC_SetV4:
        case asBC_SetV8:
        case asBC_CpyVtoV4:
        case asBC_CpyVtoV8:
        case asBC_CpyVtoR4:
        case asBC_CpyVtoR8:
        case asBC_CpyRtoV4:
        case asBC_CpyRtoV8:
        case asBC_iTOf:
        case asBC_fTOi:
        case asBC_uTOf:
        case asBC_fTOu:
        case asBC_sbTOi:
        case asBC_swTOi:
        case asBC_ubTOi:
        case asBC_uwTOi:
        case asBC_dTOi:
        case asBC_dTOu:
        case asBC_dTOf:
        case asBC_iTOd:
        case asBC_uTOd:
        case asBC_fTOd:
        case asBC_iTOb:
        case asBC_iTOw:
        case asBC_i64TOi:
        case asBC_uTOi64:
        case asBC_iTOi64:
        case asBC_fTOi64:
        case asBC_dTOi64:
        case asBC_fTOu64:
        case asBC_dTOu64:
        case asBC_i64TOf:
        case asBC_u64TOf:
        case asBC_i64TOd:
        case asBC_u64TOd:
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_ADDd:
        case asBC_SUBd:
        case asBC_MULd:
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi:
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf:
        case asBC_ADDi64:
        case asBC_SUBi64:
        case asBC_MULi64:
        case asBC_LoadRObjR:
        case asBC_LoadVObjR:
        case asBC_RDR1:
        case asBC_RDR2:
        case asBC_RDR4:
        case asBC_WRTV1:
        case asBC_WRTV2:
        case asBC_WRTV4:
        case asBC_ChkNullV:
        case asBC_ChkNullS:
        case asBC_CHKREF:
        case asBC_ChkRefS:
            break;
        case asBC_COPY: {
            if (sz >= 1 && (bc[pos] >> 16) == 3u) {
                break;
            }
            isPure = false;
            break;
        }
        case asBC_CALLSYS: {
            if (sz >= 2) {
                const asDWORD fid = bc[pos + 1];
                if (IsSafeLeafSysCall(engine, cfg, fid)) {
                    break;
                }
            }
            isPure = false;
            break;
        }
        default:
            isPure = false;
            break;
        }
        pos += static_cast<asUINT>(sz);
    }
    return isPure;
}

bool AnalyzeFastCallLocalVars(const asCScriptFunction* fn, int* outZeroOffsets, std::uint8_t& outZeroCount) noexcept {
    outZeroCount = 0;
    if (fn == nullptr || fn->scriptData == nullptr || outZeroOffsets == nullptr) {
        return false;
    }
    for (asUINT n = 0; n < fn->scriptData->variables.GetLength(); ++n) {
        const asSScriptVariable* var = fn->scriptData->variables[n];
        if (var == nullptr) {
            continue;
        }
        if (var->onHeap && (var->type.IsObject() || var->type.IsFuncdef())) {
            if (var->stackOffset <= 0) {
                return false;
            }
            bool duplicate = false;
            for (std::uint8_t k = 0; k < outZeroCount; ++k) {
                if (outZeroOffsets[k] == var->stackOffset) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                if (outZeroCount >= PreparedFastCall::kMaxFastZeroSlots) {
                    return false;
                }
                outZeroOffsets[outZeroCount++] = var->stackOffset;
            }
            continue;
        }
        if (var->type.IsObjectHandle() || var->type.IsFuncdef()) {
            return false;
        }
        if (var->type.IsObject()) {
            const asITypeInfo* ti = var->type.GetTypeInfo();
            if (ti == nullptr || (ti->GetFlags() & asOBJ_POD) == 0) {
                return false;
            }
            const auto* objType = static_cast<const asCObjectType*>(ti);
            if (objType->beh.destruct != 0 || objType->beh.release != 0) {
                return false;
            }
        }
    }
    return true;
}

bool ValidateArg(const asCDataType& dt, FastJitArgKind kind) noexcept {
    if (dt.IsObjectHandle()) {
        return false;
    }
    switch (kind) {
    case FastJitArgKind::I32:
        if (dt.IsReference() || dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType() || dt.IsFloatType() ||
            dt.IsDoubleType()) {
            return false;
        }
        if (dt.IsBooleanType()) {
            return true;
        }
        return (dt.IsIntegerType() || dt.IsEnumType() || dt.IsUnsignedType()) && dt.GetSizeInMemoryBytes() == 4;
    case FastJitArgKind::U32:
        if (dt.IsReference() || dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType() || dt.IsFloatType() ||
            dt.IsDoubleType()) {
            return false;
        }
        if (dt.IsBooleanType()) {
            return true;
        }
        return (dt.IsUnsignedType() || dt.IsIntegerType() || dt.IsEnumType()) && dt.GetSizeInMemoryBytes() == 4;
    case FastJitArgKind::F32:
        return !dt.IsReference() && dt.IsFloatType();
    case FastJitArgKind::Ptr:
        return dt.IsReference() && !dt.IsObjectHandle();
    }
    return false;
}

bool ValidateReturn(const asCDataType& dt, FastJitRetKind kind) noexcept {
    if (dt.IsReference() || dt.IsObjectHandle()) {
        return false;
    }
    switch (kind) {
    case FastJitRetKind::Void:
        return dt.GetTokenType() == ttVoid;
    case FastJitRetKind::I32:
        return (dt.IsIntegerType() || dt.IsUnsignedType() || dt.IsEnumType()) && dt.GetSizeInMemoryBytes() == 4;
    case FastJitRetKind::F32:
        return dt.IsFloatType();
    case FastJitRetKind::Bool:
        return dt.IsBooleanType();
    }
    return false;
}

} // namespace fast_bridge_detail

std::uint64_t GetFastEntryCount() noexcept {
    return fast_bridge_detail::g_fastEntryCount;
}

void ResetFastEntryCount() noexcept {
    fast_bridge_detail::g_fastEntryCount = 0;
}

bool ResolveSystemFunctionAddress(asIScriptFunction* rawFn, asPWORD& outAddr) noexcept {
    outAddr = 0;
    if (rawFn == nullptr) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(rawFn);
    if (impl->funcType != asFUNC_SYSTEM || impl->sysFuncIntf == nullptr || impl->sysFuncIntf->func == nullptr) {
        return false;
    }
    std::memcpy(&outAddr, &impl->sysFuncIntf->func, sizeof(outAddr));
    return outAddr != 0;
}

bool PrepareFastJitCall(asIScriptFunction* rawFn, const FastJitArgKind* argKinds, std::size_t argCount,
                        FastJitRetKind retKind, PreparedFastCall& out, asIScriptObject* obj) noexcept {
    out.Clear();
    if (rawFn == nullptr || argCount > 4) {
        return false;
    }
    if (argCount > 0 && argKinds == nullptr) {
        return false;
    }
    auto* fn = static_cast<asCScriptFunction*>(rawFn);
    void* expectedObjType = nullptr;
    if (fn->funcType == asFUNC_VIRTUAL && obj != nullptr && fn->vfTableIdx >= 0) {
        asCObjectType* ot = static_cast<asCScriptObject*>(obj)->objType;
        if (ot != nullptr && static_cast<asUINT>(fn->vfTableIdx) < ot->virtualFunctionTable.GetLength()) {
            fn = ot->virtualFunctionTable[fn->vfTableIdx];
            expectedObjType = ot;
        }
    }
    if (fn == nullptr || fn->funcType != asFUNC_SCRIPT || fn->scriptData == nullptr) {
        return false;
    }
    asJITFunction jitFn = fn->scriptData->jitFunction;
    if (jitFn == nullptr || jitFn == &AsmJitCompiler::LazyCompileTrampoline) {
        return false;
    }
    if (fn->parameterTypes.GetLength() != static_cast<asUINT>(argCount) || fn->DoesReturnOnStack()) {
        return false;
    }
    auto* engine = static_cast<asCScriptEngine*>(fn->GetEngine());
    auto* compiler = (engine != nullptr) ? static_cast<AsmJitCompiler*>(engine->GetJITCompiler()) : nullptr;
    // Allow single-handle array functions solely via their verified thin_array fast entry.
    if (argCount == 1 && argKinds[0] == FastJitArgKind::Ptr && fn->objectType == nullptr && obj == nullptr &&
        fn->parameterTypes[0].IsObjectHandle() && !fn->parameterTypes[0].IsReference() &&
        fast_bridge_detail::ValidateReturn(fn->returnType, retKind) && fn->scriptData->tryCatchInfo.GetLength() == 0 &&
        compiler != nullptr) {
        if (FastThinArrayFn taFn = compiler->LookupThinArray(fn); taFn != nullptr) {
            out.engine = engine;
            out.compilerOwner = compiler;
            out.codeEpochPtr = compiler->GetCodeEpochPtr();
            out.codeEpoch = (out.codeEpochPtr != nullptr) ? out.codeEpochPtr->load(std::memory_order_acquire) : 0;
            out.func = rawFn;
            out.resolvedFunc = fn;
            out.resolvedFuncId = fn->id;
            out.jitFn = nullptr;
            out.thinArrayFn = taFn;
            out.argCount = 1;
            out.argKinds[0] = FastJitArgKind::Ptr;
            out.retKind = retKind;
            out.hasObj = false;
            out.valid = true;
            return true;
        }
        return false;
    }
    if (argCount == 0 && retKind == FastJitRetKind::Void) {
        if (fn->returnType.GetTokenType() != ttVoid) {
            return false;
        }
    } else {
        if (!fast_bridge_detail::ValidateReturn(fn->returnType, retKind)) {
            return false;
        }
        for (std::size_t i = 0; i < argCount; ++i) {
            if (!fast_bridge_detail::ValidateArg(fn->parameterTypes[static_cast<asUINT>(i)], argKinds[i])) {
                return false;
            }
        }
    }
    int zeroSlotOffsets[PreparedFastCall::kMaxFastZeroSlots] = {};
    std::uint8_t zeroSlotCount = 0;
    if (!fast_bridge_detail::AnalyzeFastCallLocalVars(fn, zeroSlotOffsets, zeroSlotCount) ||
        fn->scriptData->tryCatchInfo.GetLength() != 0 || fn->scriptData->byteCode.GetLength() == 0) {
        return false;
    }
    const int argWords = (argCount == 0) ? 0 : fn->GetSpaceNeededForArguments();
    const asUINT needSize = fn->scriptData->stackNeeded + RESERVE_STACK + static_cast<asUINT>(AS_PTR_SIZE) +
                            static_cast<asUINT>(argWords) + 16u;
    const bool hasPtrArg = [&]() {
        for (std::size_t i = 0; i < argCount; ++i) {
            if (argKinds[i] == FastJitArgKind::Ptr) {
                return true;
            }
        }
        return false;
    }();
    FastThinVoidFn thinFn = (compiler != nullptr && argCount == 0 && retKind == FastJitRetKind::Void)
                                ? compiler->LookupThinVoid(fn)
                                : nullptr;
    FastThinCallFn thinCallFn = (compiler != nullptr && thinFn == nullptr && argCount <= 2 && !hasPtrArg)
                                    ? compiler->LookupThinCall(fn)
                                    : nullptr;
    FastThinGuardedFn thinGuardedFn =
        (compiler != nullptr && thinFn == nullptr && thinCallFn == nullptr && argCount <= 2 && !hasPtrArg)
            ? compiler->LookupThinGuarded(fn)
            : nullptr;
    FastThinArrayFn thinArrayFn = (compiler != nullptr && thinFn == nullptr && thinCallFn == nullptr &&
                                   thinGuardedFn == nullptr && argCount == 1 && hasPtrArg && fn->objectType == nullptr)
                                      ? compiler->LookupThinArray(fn)
                                      : nullptr;
    out.engine = engine;
    out.compilerOwner = compiler;
    out.codeEpochPtr = (compiler != nullptr) ? compiler->GetCodeEpochPtr() : nullptr;
    out.codeEpoch = (out.codeEpochPtr != nullptr) ? out.codeEpochPtr->load(std::memory_order_acquire) : 0;
    out.func = rawFn;
    out.resolvedFunc = fn;
    out.resolvedFuncId = fn->id;
    out.expectedObjType = expectedObjType;
    out.jitFn = jitFn;
    out.thinVoidFn = thinFn;
    out.thinCallFn = thinCallFn;
    out.thinGuardedFn = thinGuardedFn;
    out.thinArrayFn = thinArrayFn;
    out.byteCode = fn->scriptData->byteCode.AddressOf();
    out.variableSpace = fn->scriptData->variableSpace;
    out.totalNeeded = needSize + RESERVE_STACK;
    out.offsetWords = (fn->objectType != nullptr ? AS_PTR_SIZE : 0) + argWords;
    out.argCount = argCount;
    for (std::size_t i = 0; i < argCount; ++i) {
        out.argKinds[i] = argKinds[i];
        out.argIsBool[i] = fn->parameterTypes[static_cast<asUINT>(i)].IsBooleanType();
    }
    out.zeroSlotCount = zeroSlotCount;
    for (std::uint8_t z = 0; z < zeroSlotCount; ++z) {
        out.zeroSlotOffsets[z] = zeroSlotOffsets[z];
    }
    out.retKind = retKind;
    out.hasObj = (fn->objectType != nullptr);
    out.isLeafPure =
        fast_bridge_detail::IsLeafPureBytecode(out.byteCode, fn->scriptData->byteCode.GetLength(), engine,
                                               compiler != nullptr ? &compiler->GetConfig() : nullptr, out.isLoopFree);
    out.valid = true;
    return true;
}

bool ExecuteThinVoidCall(asIScriptEngine* engine, const PreparedFastCall& prepared, asIScriptObject* obj) noexcept {
    if (!prepared.valid || prepared.thinVoidFn == nullptr || engine == nullptr || prepared.engine != engine ||
        prepared.compilerOwner == nullptr) {
        return false;
    }
    auto* compiler = static_cast<AsmJitCompiler*>(engine->GetJITCompiler());
    if (compiler != prepared.compilerOwner) {
        if (compiler != nullptr) {
            compiler->RecordThinMiss();
        }
        return false;
    }
    const std::uint64_t curEpoch = (prepared.codeEpochPtr != nullptr)
                                       ? prepared.codeEpochPtr->load(std::memory_order_acquire)
                                       : compiler->GetCodeEpoch();
    if (curEpoch != prepared.codeEpoch) {
        compiler->RecordThinMiss();
        return false;
    }
    if (prepared.hasObj) {
        if (obj == nullptr) {
            compiler->RecordThinMiss();
            return false;
        }
        if (prepared.expectedObjType != nullptr &&
            static_cast<asCScriptObject*>(obj)->objType != prepared.expectedObjType) {
            compiler->RecordThinMiss();
            return false;
        }
    }
    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    {
        const FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
        RecordExecEvent(JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 0u, 0u,
                        JitFallbackReason::None, JitExecRoute::ThinVoid, snap.allowedIsa);
    }
#endif
    ++fast_bridge_detail::g_fastEntryCount;
    prepared.thinVoidFn(obj);
    return true;
}

bool ExecuteThinTypedCall(asIScriptEngine* engine, const PreparedFastCall& prepared, asIScriptObject* obj,
                          const FastJitArg* args, FastJitReturn* outRet) noexcept {
    if (!prepared.valid || prepared.thinCallFn == nullptr || engine == nullptr || prepared.engine != engine ||
        prepared.compilerOwner == nullptr) {
        return false;
    }
    if (prepared.argCount > 2 || (prepared.argCount > 0 && args == nullptr)) {
        return false;
    }
    auto* compiler = static_cast<AsmJitCompiler*>(engine->GetJITCompiler());
    if (compiler != prepared.compilerOwner) {
        if (compiler != nullptr) {
            compiler->RecordThinMiss();
        }
        return false;
    }
    const std::uint64_t curEpoch = (prepared.codeEpochPtr != nullptr)
                                       ? prepared.codeEpochPtr->load(std::memory_order_acquire)
                                       : compiler->GetCodeEpoch();
    if (curEpoch != prepared.codeEpoch) {
        compiler->RecordThinMiss();
        return false;
    }
    if (prepared.hasObj) {
        if (obj == nullptr) {
            compiler->RecordThinMiss();
            return false;
        }
        if (prepared.expectedObjType != nullptr &&
            static_cast<asCScriptObject*>(obj)->objType != prepared.expectedObjType) {
            compiler->RecordThinMiss();
            return false;
        }
    }
    std::uint32_t a0 = 0;
    std::uint32_t a1 = 0;
    if (prepared.argCount >= 1) {
        a0 = static_cast<std::uint32_t>(args[0].raw & 0xFFFFFFFFu);
        if (prepared.argIsBool[0]) {
            a0 &= 1u;
        }
    }
    if (prepared.argCount >= 2) {
        a1 = static_cast<std::uint32_t>(args[1].raw & 0xFFFFFFFFu);
        if (prepared.argIsBool[1]) {
            a1 &= 1u;
        }
    }
    compiler->RecordThinEntry();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    {
        const FunctionJitStateSnapshot snap = compiler->QueryFunctionJitState(prepared.func);
        RecordExecEvent(JitExecEventKind::ThinEntry, prepared.func, snap.codeGeneration, 0u, 0u,
                        JitFallbackReason::None, JitExecRoute::ThinCall, snap.allowedIsa);
    }
#endif
    ++fast_bridge_detail::g_fastEntryCount;
    const std::uint32_t retBits = prepared.thinCallFn(obj, a0, a1);
    if (outRet != nullptr) {
        outRet->raw = (prepared.retKind == FastJitRetKind::Bool) ? (retBits & 1u) : retBits;
    }
    return true;
}

int ExecutePreparedFastJitCall(asIScriptContext* rawCtx, const PreparedFastCall& prepared, asIScriptObject* obj,
                               const FastJitArg* args, FastJitReturn* outRet, bool allowSuspendPoll) noexcept {
    if (!prepared.valid || prepared.jitFn == nullptr || rawCtx == nullptr || prepared.func == nullptr) {
        return -1;
    }
    if (prepared.argCount > 0 && args == nullptr) {
        return -1;
    }
    if (prepared.expectedObjType != nullptr) {
        if (obj == nullptr || static_cast<asCScriptObject*>(obj)->objType != prepared.expectedObjType) {
            return -1;
        }
    }
    auto* ctx = static_cast<asCContext*>(rawCtx);
    if (ctx->m_status == asEXECUTION_ACTIVE || ctx->m_status == asEXECUTION_SUSPENDED ||
        ctx->m_callStack.GetLength() != 0 || ctx->m_initialFunction != nullptr || ctx->m_engine == nullptr) {
        return -1;
    }
    if (prepared.engine != nullptr && prepared.engine != ctx->m_engine) {
        return -1;
    }
    if (prepared.compilerOwner != nullptr) {
        auto* compiler = static_cast<AsmJitCompiler*>(ctx->m_engine->GetJITCompiler());
        if (compiler != prepared.compilerOwner || compiler->GetCodeEpoch() != prepared.codeEpoch) {
            return -1;
        }
    }
    asIScriptFunction* rawTarget = prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func;
    if (prepared.resolvedFuncId < 0 ||
        static_cast<asUINT>(prepared.resolvedFuncId) >= ctx->m_engine->scriptFunctions.GetLength() ||
        ctx->m_engine->scriptFunctions[prepared.resolvedFuncId] != rawTarget) {
        return -1;
    }
    auto* fn = static_cast<asCScriptFunction*>(rawTarget);
    if (fn->funcType != asFUNC_SCRIPT || fn->scriptData == nullptr || fn->scriptData->jitFunction != prepared.jitFn ||
        fn->scriptData->byteCode.AddressOf() != prepared.byteCode) {
        return -1;
    }
    if (prepared.hasObj && obj == nullptr) {
        return -1;
    }
    if (ctx->m_stackBlocks.GetLength() == 0) {
        if (ctx->m_engine->ep.initContextStackSize < prepared.totalNeeded || !ctx->ReserveStackSpace(0)) {
            return -1;
        }
    }
    if (ctx->m_stackBlockSize < prepared.totalNeeded || ctx->m_isStackMemoryNotAllocated) {
        return -1;
    }
    asDWORD* stackBase = ctx->m_stackBlocks[0];
    asDWORD* stackTop = stackBase + ctx->m_stackBlockSize;
    asDWORD* fp = stackTop - prepared.offsetWords;
    if (prepared.hasObj) {
        std::memcpy(fp, &obj, sizeof(obj));
    }
    if (prepared.argCount > 0) {
        int writeOff = prepared.hasObj ? AS_PTR_SIZE : 0;
        for (std::size_t i = 0; i < prepared.argCount; ++i) {
            const FastJitArg& a = args[i];
            if (prepared.argKinds[i] == FastJitArgKind::Ptr) {
                const auto ptrVal = static_cast<asPWORD>(a.raw);
                std::memcpy(fp + writeOff, &ptrVal, sizeof(ptrVal));
                writeOff += AS_PTR_SIZE;
            } else {
                asDWORD dw = static_cast<asDWORD>(a.raw & 0xFFFFFFFFu);
                if (prepared.argIsBool[i]) {
                    dw &= 1u;
                }
                std::memcpy(fp + writeOff, &dw, sizeof(dw));
                writeOff += 1;
            }
        }
    }
    for (std::uint8_t z = 0; z < prepared.zeroSlotCount; ++z) {
        const asPWORD zero = 0;
        std::memcpy(fp - prepared.zeroSlotOffsets[z], &zero, sizeof(zero));
    }
    asDWORD* sp = fp - prepared.variableSpace;
    if (sp < stackBase + RESERVE_STACK) {
        return -1;
    }

    ctx->m_stackIndex = 0;
    ctx->m_currentFunction = fn;
    ctx->m_callingSystemFunction = nullptr;
    ctx->m_doSuspend = false;
    ctx->m_doAbort = false;
    ctx->m_exceptionWillBeCaught = false;
    ctx->m_needToCleanupArgs = false;
    ctx->m_status = asEXECUTION_ACTIVE;

    asSVMRegisters& regs = ctx->m_regs;
    regs.programPointer = prepared.byteCode;
    regs.stackFramePointer = fp;
    regs.stackPointer = sp;
    regs.valueRegister = 0;
    regs.objectRegister = nullptr;
    regs.objectType = nullptr;
    regs.doProcessSuspend = allowSuspendPoll ? 1 : 0;

    ++fast_bridge_detail::g_fastEntryCount;
    if (prepared.isLeafPure && (!allowSuspendPoll || prepared.isLoopFree)) {
        prepared.jitFn(&regs, 1);
        if (ctx->m_status == asEXECUTION_FINISHED) {
            if (outRet != nullptr) {
                outRet->raw = regs.valueRegister;
            }
            ctx->m_currentFunction = nullptr;
            ctx->m_status = asEXECUTION_UNINITIALIZED;
            return 0;
        }
        if (ctx->m_status == asEXECUTION_ACTIVE) {
            asCThreadLocalData* tld = asCThreadManager::GetLocalData();
            if (tld == nullptr) {
                ctx->Abort();
                ctx->Unprepare();
                return -1;
            }
            tld->activeContexts.PushLast(rawCtx);
            while (ctx->m_status == asEXECUTION_ACTIVE) {
                ctx->ExecuteNext();
                if (ctx->m_status == asEXECUTION_EXCEPTION && ctx->m_exceptionWillBeCaught) {
                    ctx->CleanStack(true);
                }
            }
            if (ctx->m_status == asEXECUTION_FINISHED) {
                if (outRet != nullptr) {
                    outRet->raw = regs.valueRegister;
                }
                tld->activeContexts.PopLast();
                ctx->m_currentFunction = nullptr;
                ctx->m_status = asEXECUTION_UNINITIALIZED;
                return 0;
            }
            tld->activeContexts.PopLast();
            int result = 2;
            if (ctx->m_status == asEXECUTION_EXCEPTION) {
                result = 1;
            } else if (ctx->m_status == asEXECUTION_SUSPENDED) {
                ctx->Abort();
                result = 2;
            }
            ctx->Unprepare();
            return result;
        }
        int result = 2;
        if (ctx->m_status == asEXECUTION_EXCEPTION) {
            result = 1;
        } else if (ctx->m_status == asEXECUTION_SUSPENDED) {
            ctx->Abort();
            result = 2;
        }
        ctx->Unprepare();
        return result;
    }

    asCThreadLocalData* tld = asCThreadManager::GetLocalData();
    if (tld == nullptr) {
        ctx->m_currentFunction = nullptr;
        ctx->m_status = asEXECUTION_UNINITIALIZED;
        return -1;
    }
    tld->activeContexts.PushLast(rawCtx);
    prepared.jitFn(&regs, 1);
    if (ctx->m_status == asEXECUTION_EXCEPTION && ctx->m_exceptionWillBeCaught) {
        ctx->CleanStack(true);
    }
    while (ctx->m_status == asEXECUTION_ACTIVE) {
        ctx->ExecuteNext();
        if (ctx->m_status == asEXECUTION_EXCEPTION && ctx->m_exceptionWillBeCaught) {
            ctx->CleanStack(true);
        }
    }
    if (ctx->m_status == asEXECUTION_FINISHED) {
        if (outRet != nullptr) {
            outRet->raw = regs.valueRegister;
        }
        tld->activeContexts.PopLast();
        ctx->m_currentFunction = nullptr;
        ctx->m_status = asEXECUTION_UNINITIALIZED;
        return 0;
    }
    tld->activeContexts.PopLast();
    int result = 2;
    if (ctx->m_status == asEXECUTION_EXCEPTION) {
        result = 1;
    } else if (ctx->m_status == asEXECUTION_SUSPENDED) {
        ctx->Abort();
        result = 2;
    }
    ctx->Unprepare();
    return result;
}

int ExecuteFastJitCall(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj, const FastJitArg* args,
                       std::size_t argCount, FastJitReturn* outRet, bool allowSuspendPoll) noexcept {
    FastJitArgKind kinds[4] = {FastJitArgKind::I32, FastJitArgKind::I32, FastJitArgKind::I32, FastJitArgKind::I32};
    for (std::size_t i = 0; i < argCount && i < 4; ++i) {
        if (args == nullptr) {
            return -1;
        }
        kinds[i] = args[i].kind;
    }
    const FastJitRetKind retKind = (outRet != nullptr) ? outRet->kind : FastJitRetKind::Void;
    PreparedFastCall prepared;
    if (!PrepareFastJitCall(rawFn, kinds, argCount, retKind, prepared, obj)) {
        return -1;
    }
    return ExecutePreparedFastJitCall(rawCtx, prepared, obj, args, outRet, allowSuspendPoll);
}

int ExecuteFastVoidNoArgJit(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj,
                            bool allowSuspendPoll) noexcept {
    return ExecuteFastJitCall(rawCtx, rawFn, obj, nullptr, 0, nullptr, allowSuspendPoll);
}

bool IsPreparedCallEpochStale(const PreparedFastCall& prepared) noexcept {
    if (!prepared.valid || prepared.compilerOwner == nullptr) {
        return true;
    }
    if (prepared.codeEpochPtr != nullptr) {
        return prepared.codeEpochPtr->load(std::memory_order_acquire) != prepared.codeEpoch;
    }
    return static_cast<const AsmJitCompiler*>(prepared.compilerOwner)->GetCodeEpoch() != prepared.codeEpoch;
}

} // namespace hl::scripting::jit

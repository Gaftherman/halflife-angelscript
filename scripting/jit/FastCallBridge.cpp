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

namespace hl::scripting::jit {

namespace fast_bridge_detail {

thread_local std::uint64_t g_fastEntryCount = 0;

bool IsLeafPureBytecode(const asDWORD* bc, asUINT bcLen, bool& outLoopFree) noexcept {
    outLoopFree = true;
    if (bc == nullptr || bcLen == 0) {
        outLoopFree = false;
        return false;
    }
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
        case asBC_CALL:
        case asBC_CALLSYS:
        case asBC_CALLINTF:
        case asBC_CALLBND:
        case asBC_CallPtr:
        case asBC_Thiscall1:
        case asBC_ALLOC:
        case asBC_FREE:
        case asBC_REFCPY:
        case asBC_RefCpyV:
        case asBC_Cast:
        case asBC_CHKREF:
        case asBC_ChkNullV:
        case asBC_ChkNullS:
        case asBC_ChkRefS:
        case asBC_DIVi:
        case asBC_MODi:
        case asBC_DIVu:
        case asBC_MODu:
        case asBC_DIVi64:
        case asBC_MODi64:
        case asBC_DIVu64:
        case asBC_MODu64:
        case asBC_MODf:
        case asBC_MODd:
        case asBC_POWi:
        case asBC_POWu:
        case asBC_POWi64:
        case asBC_POWu64:
        case asBC_COPY:
        case asBC_ADDSi:
        case asBC_RDSPtr:
        case asBC_LoadRObjR:
        case asBC_LoadVObjR:
            return false;
        default:
            break;
        }
        pos += static_cast<asUINT>(sz);
    }
    return true;
}

bool HasOnlyTrivialPodObjectVars(const asCScriptFunction* fn) noexcept {
    if (fn == nullptr || fn->scriptData == nullptr) {
        return false;
    }
    for (asUINT n = 0; n < fn->scriptData->variables.GetLength(); ++n) {
        const asSScriptVariable* var = fn->scriptData->variables[n];
        if (var == nullptr) {
            continue;
        }
        if (var->onHeap && (var->type.IsObject() || var->type.IsFuncdef())) {
            return false;
        }
        if (var->type.IsObjectHandle() || var->type.IsFuncdef()) {
            return false;
        }
        if (var->type.IsObject()) {
            const asITypeInfo* ti = var->type.GetTypeInfo();
            if (ti == nullptr || (ti->GetFlags() & asOBJ_POD) == 0) {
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
    if (!fast_bridge_detail::HasOnlyTrivialPodObjectVars(fn) || fn->scriptData->tryCatchInfo.GetLength() != 0 ||
        fn->scriptData->byteCode.GetLength() == 0) {
        return false;
    }
    const int argWords = (argCount == 0) ? 0 : fn->GetSpaceNeededForArguments();
    const asUINT needSize = fn->scriptData->stackNeeded + RESERVE_STACK + static_cast<asUINT>(AS_PTR_SIZE) +
                            static_cast<asUINT>(argWords) + 16u;
    out.func = rawFn;
    out.resolvedFunc = fn;
    out.expectedObjType = expectedObjType;
    out.jitFn = jitFn;
    out.byteCode = fn->scriptData->byteCode.AddressOf();
    out.variableSpace = fn->scriptData->variableSpace;
    out.totalNeeded = needSize + RESERVE_STACK;
    out.offsetWords = (fn->objectType != nullptr ? AS_PTR_SIZE : 0) + argWords;
    out.argCount = argCount;
    for (std::size_t i = 0; i < argCount; ++i) {
        out.argKinds[i] = argKinds[i];
        out.argIsBool[i] = fn->parameterTypes[static_cast<asUINT>(i)].IsBooleanType();
    }
    out.retKind = retKind;
    out.hasObj = (fn->objectType != nullptr);
    out.isLeafPure =
        fast_bridge_detail::IsLeafPureBytecode(out.byteCode, fn->scriptData->byteCode.GetLength(), out.isLoopFree);
    out.valid = true;
    return true;
}

int ExecutePreparedFastJitCall(asIScriptContext* rawCtx, const PreparedFastCall& prepared, asIScriptObject* obj,
                               const FastJitArg* args, FastJitReturn* outRet, bool allowSuspendPoll) noexcept {
    if (!prepared.valid || rawCtx == nullptr || prepared.func == nullptr) {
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
    auto* fn =
        static_cast<asCScriptFunction*>(prepared.resolvedFunc != nullptr ? prepared.resolvedFunc : prepared.func);
    if (fn->scriptData == nullptr || fn->scriptData->jitFunction != prepared.jitFn ||
        fn->scriptData->byteCode.AddressOf() != prepared.byteCode) {
        return -1;
    }
    if (prepared.hasObj && obj == nullptr) {
        return -1;
    }
    auto* ctx = static_cast<asCContext*>(rawCtx);
    if (ctx->m_status == asEXECUTION_ACTIVE || ctx->m_status == asEXECUTION_SUSPENDED ||
        ctx->m_callStack.GetLength() != 0 || ctx->m_initialFunction != nullptr || ctx->m_engine == nullptr) {
        return -1;
    }
    if (ctx->m_stackBlocks.GetLength() == 0) {
        if (ctx->m_engine->ep.initContextStackSize < prepared.totalNeeded || !ctx->ReserveStackSpace(0)) {
            return -1;
        }
    }
    if (ctx->m_stackBlockSize < prepared.totalNeeded) {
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

} // namespace hl::scripting::jit

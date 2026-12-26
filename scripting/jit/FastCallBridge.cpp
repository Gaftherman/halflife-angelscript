#include "scripting/jit/FastCallBridge.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include <as_config.h>

#include <as_context.h>
#include <as_scriptengine.h>
#include <as_scriptfunction.h>
#include <as_thread.h>

#include "scripting/jit/AsmJitCompiler.h"

namespace hl::scripting::jit {

namespace fast_bridge_detail {

std::atomic<std::uint64_t> g_fastEntryCount{0};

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
    return fast_bridge_detail::g_fastEntryCount.load(std::memory_order_relaxed);
}

void ResetFastEntryCount() noexcept {
    fast_bridge_detail::g_fastEntryCount.store(0, std::memory_order_relaxed);
}

int ExecuteFastJitCall(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj, const FastJitArg* args,
                       std::size_t argCount, FastJitReturn* outRet, bool allowSuspendPoll) noexcept {
    if (rawCtx == nullptr || rawFn == nullptr || argCount > 4) {
        return -1;
    }
    if (argCount > 0 && args == nullptr) {
        return -1;
    }
    auto* fn = static_cast<asCScriptFunction*>(rawFn);
    if (fn->funcType != asFUNC_SCRIPT || fn->scriptData == nullptr) {
        return -1;
    }
    asJITFunction jitFn = fn->scriptData->jitFunction;
    if (jitFn == nullptr || jitFn == &AsmJitCompiler::LazyCompileTrampoline) {
        return -1;
    }
    if (fn->parameterTypes.GetLength() != static_cast<asUINT>(argCount) || fn->DoesReturnOnStack()) {
        return -1;
    }
    const bool fastZeroVoid = (argCount == 0 && outRet == nullptr);
    if (fastZeroVoid) {
        if (fn->returnType.GetTokenType() != ttVoid) {
            return -1;
        }
    } else {
        const FastJitRetKind retKind = (outRet != nullptr) ? outRet->kind : FastJitRetKind::Void;
        if (!fast_bridge_detail::ValidateReturn(fn->returnType, retKind)) {
            return -1;
        }
        for (std::size_t i = 0; i < argCount; ++i) {
            if (!fast_bridge_detail::ValidateArg(fn->parameterTypes[static_cast<asUINT>(i)], args[i].kind)) {
                return -1;
            }
        }
    }
    if (fn->scriptData->objVariableInfo.GetLength() != 0 || fn->scriptData->tryCatchInfo.GetLength() != 0 ||
        fn->scriptData->byteCode.GetLength() == 0) {
        return -1;
    }
    if (fn->objectType != nullptr && obj == nullptr) {
        return -1;
    }

    auto* ctx = static_cast<asCContext*>(rawCtx);
    if (ctx->m_status == asEXECUTION_ACTIVE || ctx->m_status == asEXECUTION_SUSPENDED ||
        ctx->m_callStack.GetLength() != 0 || ctx->m_initialFunction != nullptr) {
        return -1;
    }

    const int argWords = fastZeroVoid ? 0 : fn->GetSpaceNeededForArguments();
    const asUINT needSize = fn->scriptData->stackNeeded + RESERVE_STACK + static_cast<asUINT>(AS_PTR_SIZE) +
                            static_cast<asUINT>(argWords) + 16u;
    const asUINT totalNeeded = needSize + RESERVE_STACK;
    if (ctx->m_engine == nullptr) {
        return -1;
    }
    if (ctx->m_stackBlocks.GetLength() == 0) {
        if (ctx->m_engine->ep.initContextStackSize < totalNeeded) {
            return -1;
        }
        if (!ctx->ReserveStackSpace(0)) {
            return -1;
        }
    }
    if (ctx->m_stackBlockSize < totalNeeded) {
        return -1;
    }

    asDWORD* stackBase = ctx->m_stackBlocks[0];
    asDWORD* stackTop = stackBase + ctx->m_stackBlockSize;
    int offsetWords = (fn->objectType != nullptr ? AS_PTR_SIZE : 0) + argWords;
    asDWORD* fp = stackTop - offsetWords;
    if (fn->objectType != nullptr) {
        std::memcpy(fp, &obj, sizeof(obj));
    }
    if (!fastZeroVoid) {
        int writeOff = (fn->objectType != nullptr ? AS_PTR_SIZE : 0);
        for (std::size_t i = 0; i < argCount; ++i) {
            const FastJitArg& a = args[i];
            if (a.kind == FastJitArgKind::Ptr) {
                const auto ptrVal = static_cast<asPWORD>(a.raw);
                std::memcpy(fp + writeOff, &ptrVal, sizeof(ptrVal));
                writeOff += AS_PTR_SIZE;
            } else {
                asDWORD dw = static_cast<asDWORD>(a.raw & 0xFFFFFFFFu);
                if (fn->parameterTypes[static_cast<asUINT>(i)].IsBooleanType()) {
                    dw &= 1u;
                }
                std::memcpy(fp + writeOff, &dw, sizeof(dw));
                writeOff += 1;
            }
        }
    }
    asDWORD* sp = fp - fn->scriptData->variableSpace;
    if (sp < stackBase + RESERVE_STACK) {
        return -1;
    }

    asCThreadLocalData* tld = asCThreadManager::GetLocalData();
    if (tld == nullptr) {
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
    regs.programPointer = fn->scriptData->byteCode.AddressOf();
    regs.stackFramePointer = fp;
    regs.stackPointer = sp;
    regs.valueRegister = 0;
    regs.objectRegister = nullptr;
    regs.objectType = nullptr;
    regs.doProcessSuspend = allowSuspendPoll ? 1 : 0;

    fast_bridge_detail::g_fastEntryCount.fetch_add(1, std::memory_order_relaxed);
    tld->activeContexts.PushLast(rawCtx);

    jitFn(&regs, 1);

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

int ExecuteFastVoidNoArgJit(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj,
                            bool allowSuspendPoll) noexcept {
    return ExecuteFastJitCall(rawCtx, rawFn, obj, nullptr, 0, nullptr, allowSuspendPoll);
}

} // namespace hl::scripting::jit

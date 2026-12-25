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

} // namespace fast_bridge_detail

std::uint64_t GetFastEntryCount() noexcept {
    return fast_bridge_detail::g_fastEntryCount.load(std::memory_order_relaxed);
}

void ResetFastEntryCount() noexcept {
    fast_bridge_detail::g_fastEntryCount.store(0, std::memory_order_relaxed);
}

int ExecuteFastVoidNoArgJit(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj,
                            bool allowSuspendPoll) noexcept {
    if (rawCtx == nullptr || rawFn == nullptr) {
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
    if (fn->parameterTypes.GetLength() != 0 || fn->returnType.GetTokenType() != ttVoid ||
        fn->returnType.IsReference()) {
        return -1;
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

    const asUINT needSize = fn->scriptData->stackNeeded + RESERVE_STACK + static_cast<asUINT>(AS_PTR_SIZE) + 16u;
    if (ctx->m_stackBlocks.GetLength() == 0 || ctx->m_stackBlockSize < static_cast<int>(needSize)) {
        if (!ctx->ReserveStackSpace(std::max<asUINT>(256u, needSize))) {
            return -1;
        }
    }

    asDWORD* stackBase = ctx->m_stackBlocks[0];
    asDWORD* stackTop = stackBase + ctx->m_stackBlockSize;
    asDWORD* fp = stackTop - (fn->objectType != nullptr ? AS_PTR_SIZE : 0);
    if (fn->objectType != nullptr) {
        std::memcpy(fp, &obj, sizeof(obj));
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

} // namespace hl::scripting::jit

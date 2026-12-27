#include "scripting/jit/BytecodeHelpers.h"

#include <atomic>
#include <cmath>
#include <cstring>

#include <as_config.h>

#include <as_callfunc.h>
#include <as_context.h>
#include <as_scriptengine.h>
#include <as_scriptfunction.h>
#include <as_texts.h>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

namespace jit_helpers_detail {

std::atomic<PollStepsCallback> g_pollStepsCallback{nullptr};

bool IsDirectJitEligible(asCScriptFunction* fn) noexcept {
    if (fn == nullptr || fn->funcType != asFUNC_SCRIPT || fn->scriptData == nullptr) {
        return false;
    }
    if (fn->scriptData->objVariableInfo.GetLength() != 0 || fn->scriptData->tryCatchInfo.GetLength() != 0) {
        return false;
    }
    asJITFunction jitFn = fn->scriptData->jitFunction;
    if (jitFn == nullptr || jitFn == &AsmJitCompiler::LazyCompileTrampoline) {
        return false;
    }
    for (asUINT n = 0; n < fn->scriptData->variables.GetLength(); ++n) {
        asSScriptVariable* var = fn->scriptData->variables[n];
        if (var != nullptr && var->stackOffset > 0 && var->onHeap && (var->type.IsObject() || var->type.IsFuncdef())) {
            return false;
        }
    }
    return true;
}

void RecordPicEntry(JitInlineCacheSlot* slot, void* objTypeKey, asCScriptFunction* realFunc) noexcept {
    if (slot == nullptr || !IsDirectJitEligible(realFunc)) {
        return;
    }
    int idx = -1;
    for (std::size_t i = 0; i < JitInlineCacheSlot::kPicWays; ++i) {
        if (objTypeKey != nullptr && slot->cachedType[i] == objTypeKey) {
            idx = static_cast<int>(i);
            break;
        }
    }
    if (idx < 0) {
        for (std::size_t i = 0; i < JitInlineCacheSlot::kPicWays; ++i) {
            if (slot->cachedFunc[i] == nullptr) {
                idx = static_cast<int>(i);
                break;
            }
        }
    }
    if (idx < 0) {
        idx = static_cast<int>(slot->nextVictim & (JitInlineCacheSlot::kPicWays - 1u));
        slot->nextVictim = static_cast<std::uint8_t>((slot->nextVictim + 1u) & (JitInlineCacheSlot::kPicWays - 1u));
    }
    slot->cachedType[idx] = objTypeKey;
    slot->cachedFunc[idx] = realFunc;
    slot->cachedJit[idx] = realFunc->scriptData->jitFunction;
    slot->cachedVarSpace[idx] = realFunc->scriptData->variableSpace;
    slot->cachedStackNeed[idx] = static_cast<asDWORD>(realFunc->scriptData->stackNeeded);
    slot->cachedBc[idx] = realFunc->scriptData->byteCode.AddressOf();
}

inline asCContext* AsCtx(asSVMRegisters* regs) noexcept {
    return static_cast<asCContext*>(regs->ctx);
}

inline asDWORD CheckActive(asCContext* ctx) noexcept {
    return ctx->m_status == asEXECUTION_ACTIVE ? 0u : 1u;
}

} // namespace jit_helpers_detail

void SetPollStepsCallback(PollStepsCallback cb) noexcept {
    jit_helpers_detail::g_pollStepsCallback.store(cb, std::memory_order_release);
}

PollStepsCallback GetPollStepsCallback() noexcept {
    return jit_helpers_detail::g_pollStepsCallback.load(std::memory_order_acquire);
}

extern "C" {

asDWORD JitPollSuspendSteps(asSVMRegisters* regs, asDWORD steps, asDWORD* nextIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    PollStepsCallback cb = GetPollStepsCallback();
    if (cb != nullptr && regs->doProcessSuspend) {
        regs->programPointer = nextIp;
        cb(regs->ctx, steps);
        if (ctx->m_status != asEXECUTION_ACTIVE) {
            return 1u;
        }
        if (ctx->m_doSuspend) {
            ctx->m_status = asEXECUTION_SUSPENDED;
            return 1u;
        }
    }
    return 0u;
}

asDWORD JitHandleSuspend(asSVMRegisters* regs, asDWORD* curIp, asDWORD* nextIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    if (!regs->doProcessSuspend) {
        return 0u;
    }
    if (ctx->m_lineCallback) {
        regs->programPointer = curIp;
        return 1u;
    }
    if (ctx->m_doSuspend) {
        regs->programPointer = nextIp;
        ctx->m_status = asEXECUTION_SUSPENDED;
        return 1u;
    }
    return 0u;
}

asDWORD JitCallSysFunc(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    int stackDelta = 0;
#ifdef AS_NO_EXCEPTIONS
    stackDelta = CallSystemFunction(static_cast<int>(funcId), ctx);
#else
    try {
        stackDelta = CallSystemFunction(static_cast<int>(funcId), ctx);
    } catch (...) {
        ctx->HandleAppException();
    }
#endif
    regs->stackPointer += stackDelta;
    regs->programPointer = curIp + 2;
    if (ctx->m_status != asEXECUTION_ACTIVE) {
        return 1u;
    }
    if (regs->doProcessSuspend) {
        if (PollStepsCallback cb = GetPollStepsCallback(); cb != nullptr) {
            cb(regs->ctx, 0u);
            if (ctx->m_status != asEXECUTION_ACTIVE) {
                return 1u;
            }
        }
    }
    if (regs->doProcessSuspend && ctx->m_doSuspend) {
        if (ctx->m_currentFunction != nullptr && ctx->m_currentFunction->scriptData != nullptr) {
            asUINT bcLen = 0;
            asDWORD* bcStart = ctx->m_currentFunction->GetByteCode(&bcLen);
            if (bcStart != nullptr && regs->programPointer < bcStart + bcLen &&
                static_cast<asEBCInstr>(*regs->programPointer & 0xFFu) == asBC_JitEntry) {
                regs->programPointer += 1 + AS_PTR_SIZE;
            }
        }
        ctx->m_status = asEXECUTION_SUSPENDED;
        return 1u;
    }
    return 0u;
}

asDWORD JitCallThiscall1(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    void* obj = nullptr;
    std::memcpy(&obj, regs->stackPointer, sizeof(obj));
    if (obj == nullptr) {
        ctx->SetInternalException(TXT_NULL_POINTER_ACCESS);
        return 1u;
    }
    regs->stackPointer += AS_PTR_SIZE;
    int arg = 0;
    std::memcpy(&arg, regs->stackPointer, sizeof(arg));
    regs->stackPointer += 1;

    if (funcId >= ctx->m_engine->scriptFunctions.GetLength() || ctx->m_engine->scriptFunctions[funcId] == nullptr) {
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    ctx->m_callingSystemFunction = ctx->m_engine->scriptFunctions[funcId];
    void* ptr = nullptr;
#ifdef AS_NO_EXCEPTIONS
    ptr = ctx->m_engine->CallObjectMethodRetPtr(obj, arg, ctx->m_callingSystemFunction);
#else
    try {
        ptr = ctx->m_engine->CallObjectMethodRetPtr(obj, arg, ctx->m_callingSystemFunction);
    } catch (...) {
        ctx->HandleAppException();
    }
#endif
    ctx->m_callingSystemFunction = nullptr;
    regs->programPointer = curIp + 2;
    if (ctx->m_status != asEXECUTION_ACTIVE) {
        return 1u;
    }
    if (regs->doProcessSuspend) {
        if (PollStepsCallback cb = GetPollStepsCallback(); cb != nullptr) {
            cb(regs->ctx, 0u);
            if (ctx->m_status != asEXECUTION_ACTIVE) {
                return 1u;
            }
        }
    }
    regs->valueRegister = static_cast<asQWORD>(reinterpret_cast<asPWORD>(ptr));
    if (regs->doProcessSuspend && ctx->m_doSuspend) {
        if (ctx->m_currentFunction != nullptr && ctx->m_currentFunction->scriptData != nullptr) {
            asUINT bcLen = 0;
            asDWORD* bcStart = ctx->m_currentFunction->GetByteCode(&bcLen);
            if (bcStart != nullptr && regs->programPointer < bcStart + bcLen &&
                static_cast<asEBCInstr>(*regs->programPointer & 0xFFu) == asBC_JitEntry) {
                regs->programPointer += 1 + AS_PTR_SIZE;
            }
        }
        ctx->m_status = asEXECUTION_SUSPENDED;
        return 1u;
    }
    return 0u;
}

asDWORD JitCallScriptFunc(asSVMRegisters* regs, asDWORD* nextIp, asDWORD funcId) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = nextIp;
    if (ctx->m_engine->scriptFunctions.GetLength() <= static_cast<asUINT>(funcId)) {
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    asCScriptFunction* target = ctx->m_engine->scriptFunctions[funcId];
    if (target == nullptr) {
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    ctx->CallScriptFunction(target);
    return 1u;
}

asDWORD JitCallIntfMethod(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp + 2;
    if (ctx->m_engine->scriptFunctions.GetLength() <= static_cast<asUINT>(funcId)) {
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    asCScriptFunction* target = ctx->m_engine->scriptFunctions[funcId];
    if (target == nullptr) {
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    ctx->CallInterfaceMethod(target);
    return 1u;
}

asDWORD JitCallBoundFunc(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    const asUINT impIdx = static_cast<asUINT>(funcId & ~FUNC_IMPORTED);
    if (ctx->m_engine->importedFunctions.GetLength() <= impIdx || ctx->m_engine->importedFunctions[impIdx] == nullptr) {
        regs->programPointer = curIp + 2;
        ctx->m_needToCleanupArgs = true;
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    const int boundId = ctx->m_engine->importedFunctions[impIdx]->boundFunctionId;
    if (boundId == -1) {
        regs->programPointer = curIp + 2;
        ctx->m_needToCleanupArgs = true;
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    asCScriptFunction* target = ctx->m_engine->GetScriptFunction(boundId);
    if (target == nullptr) {
        regs->programPointer = curIp + 2;
        ctx->m_needToCleanupArgs = true;
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    if (target->funcType == asFUNC_SCRIPT) {
        regs->programPointer = curIp + 2;
        ctx->CallScriptFunction(target);
        return 1u;
    }
    if (target->funcType == asFUNC_SYSTEM) {
        int stackDelta = 0;
#ifdef AS_NO_EXCEPTIONS
        stackDelta = CallSystemFunction(target->id, ctx);
#else
        try {
            stackDelta = CallSystemFunction(target->id, ctx);
        } catch (...) {
            ctx->HandleAppException();
        }
#endif
        regs->stackPointer += stackDelta;
        regs->programPointer = curIp + 2;
        return 1u;
    }
    regs->programPointer = curIp;
    return 1u;
}

asDWORD JitResolvePicIntf(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp + 2;
    if (ctx->m_engine->scriptFunctions.GetLength() <= static_cast<asUINT>(funcId)) {
        ctx->m_needToCleanupArgs = true;
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    asCScriptFunction* intfFunc = ctx->m_engine->scriptFunctions[funcId];
    if (intfFunc == nullptr) {
        ctx->m_needToCleanupArgs = true;
        ctx->SetInternalException(TXT_UNBOUND_FUNCTION);
        return 1u;
    }
    asCScriptObject* obj = nullptr;
    std::memcpy(&obj, regs->stackPointer, sizeof(obj));
    if (obj != nullptr && obj->objType != nullptr) {
        asCObjectType* objType = obj->objType;
        asCScriptFunction* realFunc = nullptr;
        if (intfFunc->funcType == asFUNC_INTERFACE) {
            asCObjectType* findIntf = intfFunc->objectType;
            for (asUINT n = 0; n < objType->interfaces.GetLength(); ++n) {
                if (objType->interfaces[n] == findIntf) {
                    const asUINT vftIdx = static_cast<asUINT>(intfFunc->vfTableIdx) + objType->interfaceVFTOffsets[n];
                    if (vftIdx < objType->virtualFunctionTable.GetLength()) {
                        realFunc = objType->virtualFunctionTable[vftIdx];
                    }
                    break;
                }
            }
        } else if (static_cast<asUINT>(intfFunc->vfTableIdx) < objType->virtualFunctionTable.GetLength()) {
            realFunc = objType->virtualFunctionTable[intfFunc->vfTableIdx];
        }
        if (realFunc != nullptr) {
            jit_helpers_detail::RecordPicEntry(reinterpret_cast<JitInlineCacheSlot*>(slotPtr), objType, realFunc);
        }
    }
    ctx->CallInterfaceMethod(intfFunc);
    return 1u;
}

asDWORD JitResolvePicBound(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    auto* slot = reinterpret_cast<JitInlineCacheSlot*>(slotPtr);
    bool cached = false;
    const asUINT impIdx = static_cast<asUINT>(funcId & ~FUNC_IMPORTED);
    if (ctx->m_engine->importedFunctions.GetLength() > impIdx && ctx->m_engine->importedFunctions[impIdx] != nullptr) {
        const int boundId = ctx->m_engine->importedFunctions[impIdx]->boundFunctionId;
        if (boundId != -1) {
            asCScriptFunction* target = ctx->m_engine->GetScriptFunction(boundId);
            if (slot != nullptr && jit_helpers_detail::IsDirectJitEligible(target)) {
                slot->cachedBoundId = boundId;
                slot->cachedType[0] = target;
                slot->cachedFunc[0] = target;
                slot->cachedJit[0] = target->scriptData->jitFunction;
                slot->cachedVarSpace[0] = target->scriptData->variableSpace;
                slot->cachedStackNeed[0] = target->scriptData->stackNeeded;
                slot->cachedBc[0] = target->scriptData->byteCode.AddressOf();
                cached = true;
            }
        }
    }
    if (!cached && slot != nullptr) {
        slot->cachedBoundId = -1;
        slot->cachedType[0] = nullptr;
        slot->cachedFunc[0] = nullptr;
        slot->cachedJit[0] = nullptr;
        slot->cachedVarSpace[0] = 0;
        slot->cachedStackNeed[0] = 0;
        slot->cachedBc[0] = nullptr;
    }
    return JitCallBoundFunc(regs, curIp, funcId);
}

asDWORD JitRet(asSVMRegisters* regs, asDWORD* curIp, asDWORD argWords) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    (void)curIp;
    if (ctx->m_callStack.GetLength() == 0 ||
        ctx->m_callStack[ctx->m_callStack.GetLength() - CALLSTACK_FRAME_SIZE] == 0) {
        ctx->m_status = asEXECUTION_FINISHED;
        return 1u;
    }
    ctx->PopCallState();
    regs->stackPointer += argWords;
    return 1u;
}

void JitReleaseObject(asSVMRegisters* regs, void* obj, asPWORD objTypePtr) {
    if (regs == nullptr || obj == nullptr || objTypePtr == 0) {
        return;
    }
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    if (ctx != nullptr && ctx->m_engine != nullptr) {
        ctx->m_engine->ReleaseScriptObject(obj, reinterpret_cast<asITypeInfo*>(objTypePtr));
    }
}

asDWORD JitExecRefCpy(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    auto* objType = reinterpret_cast<asCObjectType*>(objTypePtr);
    void* d = nullptr;
    std::memcpy(&d, regs->stackPointer, sizeof(d));
    regs->stackPointer += AS_PTR_SIZE;
    void* s = nullptr;
    std::memcpy(&s, regs->stackPointer, sizeof(s));
    regs->programPointer = curIp;
    if (d == nullptr) {
        ctx->SetInternalException(TXT_NULL_POINTER_ACCESS);
        return 1u;
    }
    void* old = nullptr;
    std::memcpy(&old, d, sizeof(old));
    if (objType != nullptr && !(objType->flags & (asOBJ_NOCOUNT | asOBJ_VALUE))) {
        asSTypeBehaviour* beh = &objType->beh;
        if (old != s) {
            if (s != nullptr && beh->addref) {
                ctx->m_engine->CallObjectMethod(s, beh->addref);
                if (ctx->m_status != asEXECUTION_ACTIVE) {
                    return 1u;
                }
            }
            std::memcpy(&old, d, sizeof(old));
            std::memcpy(d, &s, sizeof(s));
            if (old != nullptr && beh->release) {
                ctx->m_engine->CallObjectMethod(old, beh->release);
            }
            return (ctx->m_status == asEXECUTION_ACTIVE) ? 0u : 1u;
        }
    }
    std::memcpy(d, &s, sizeof(s));
    return (ctx->m_status == asEXECUTION_ACTIVE) ? 0u : 1u;
}

asDWORD JitExecRefCpyV(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, short varOffset) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    auto* objType = reinterpret_cast<asCObjectType*>(objTypePtr);
    void* d = regs->stackFramePointer - varOffset;
    void* s = nullptr;
    std::memcpy(&s, regs->stackPointer, sizeof(s));
    regs->programPointer = curIp;
    void* old = nullptr;
    std::memcpy(&old, d, sizeof(old));
    if (objType != nullptr && !(objType->flags & (asOBJ_NOCOUNT | asOBJ_VALUE))) {
        asSTypeBehaviour* beh = &objType->beh;
        if (old != s) {
            if (s != nullptr && beh->addref) {
                ctx->m_engine->CallObjectMethod(s, beh->addref);
                if (ctx->m_status != asEXECUTION_ACTIVE) {
                    return 1u;
                }
            }
            std::memcpy(&old, d, sizeof(old));
            std::memcpy(d, &s, sizeof(s));
            if (old != nullptr && beh->release) {
                ctx->m_engine->CallObjectMethod(old, beh->release);
            }
            return (ctx->m_status == asEXECUTION_ACTIVE) ? 0u : 1u;
        }
    }
    std::memcpy(d, &s, sizeof(s));
    return (ctx->m_status == asEXECUTION_ACTIVE) ? 0u : 1u;
}

asDWORD JitChkRef(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException(TXT_NULL_POINTER_ACCESS);
    return 1u;
}

asDWORD JitChkNullV(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException(TXT_NULL_POINTER_ACCESS);
    return 1u;
}

asDWORD JitChkNullS(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException(TXT_NULL_POINTER_ACCESS);
    return 1u;
}

asDWORD JitDivZero(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException(TXT_DIVIDE_BY_ZERO);
    return 1u;
}

asDWORD JitDivOverflow(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException(TXT_DIVIDE_OVERFLOW);
    return 1u;
}

asDWORD JitArrayOutOfBounds(asSVMRegisters* regs, asDWORD* curIp) {
    asCContext* ctx = jit_helpers_detail::AsCtx(regs);
    regs->programPointer = curIp;
    ctx->SetInternalException("Index out of bounds");
    return 1u;
}

asDWORD JitModF(float a, float b, float* out) {
    *out = std::fmod(a, b);
    return 0u;
}

asDWORD JitModD(double a, double b, double* out) {
    *out = std::fmod(a, b);
    return 0u;
}

} // extern "C"

} // namespace hl::scripting::jit

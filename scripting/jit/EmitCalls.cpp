#include "scripting/jit/EmitCalls.h"

#include <vector>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"
#include "scripting/jit/Emitter.h"

namespace hl::scripting::jit {

namespace direct_call_detail {

bool ClassifyParamType(const asCDataType& dt, DirectArgKind& outKind, int& outStackWords) noexcept {
    if (dt.GetTokenType() == ttQuestion) {
        return false;
    }
    if (dt.IsReference() || dt.IsObjectHandle()) {
        outKind = DirectArgKind::Ptr;
        outStackWords = kPtrWords;
        return true;
    }
    if (dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType()) {
        return false;
    }
    if (dt.IsBooleanType()) {
        outKind = DirectArgKind::U32;
        outStackWords = 1;
        return true;
    }
    if (dt.IsEnumType() || dt.IsIntegerType()) {
        const int dw = dt.GetSizeInMemoryDWords();
        if (dw == 1) {
            outKind = DirectArgKind::I32;
            outStackWords = 1;
            return true;
        }
        if (dw == 2) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = DirectArgKind::I64;
            outStackWords = 2;
            return true;
        }
        return false;
    }
    if (dt.IsUnsignedType()) {
        const int dw = dt.GetSizeInMemoryDWords();
        if (dw == 1) {
            outKind = DirectArgKind::U32;
            outStackWords = 1;
            return true;
        }
        if (dw == 2) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = DirectArgKind::U64;
            outStackWords = 2;
            return true;
        }
        return false;
    }
    if (dt.IsFloatType()) {
        outKind = DirectArgKind::F32;
        outStackWords = 1;
        return true;
    }
    if (dt.IsDoubleType()) {
        outKind = DirectArgKind::F64;
        outStackWords = 2;
        return true;
    }
    return false;
}

bool ClassifyReturnType(const asCDataType& dt, const asSSystemFunctionInterface& sys, DirectRetKind& outKind) noexcept {
    if (dt.GetTokenType() == ttVoid && !dt.IsReference() && !dt.IsObjectHandle()) {
        outKind = DirectRetKind::Void;
        return true;
    }
    if (dt.IsReference()) {
        outKind = DirectRetKind::Ref;
        return true;
    }
    if (dt.IsObjectHandle()) {
        if (sys.returnAutoHandle) {
            return false;
        }
        outKind = DirectRetKind::Handle;
        return true;
    }
    if (dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType()) {
        return false;
    }
    if (dt.IsBooleanType()) {
        outKind = DirectRetKind::Bool;
        return true;
    }
    if (dt.IsFloatType()) {
        outKind = DirectRetKind::F32;
        return true;
    }
    if (dt.IsDoubleType()) {
        outKind = DirectRetKind::F64;
        return true;
    }
    if (dt.IsEnumType() || dt.IsIntegerType() || dt.IsUnsignedType()) {
        const bool isSigned = dt.IsIntegerType() || dt.IsEnumType();
        const int sz = dt.GetSizeInMemoryBytes();
        if (sz == 1) {
            outKind = isSigned ? DirectRetKind::I8 : DirectRetKind::U8;
            return true;
        }
        if (sz == 2) {
            outKind = isSigned ? DirectRetKind::I16 : DirectRetKind::U16;
            return true;
        }
        if (sz == 4) {
            outKind = isSigned ? DirectRetKind::I32 : DirectRetKind::U32;
            return true;
        }
        if (sz == 8) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = isSigned ? DirectRetKind::I64 : DirectRetKind::U64;
            return true;
        }
    }
    return false;
}

asmjit::TypeId AsmJitTypeForArg(DirectArgKind k) noexcept {
    switch (k) {
    case DirectArgKind::I32:
        return asmjit::TypeId::kInt32;
    case DirectArgKind::U32:
        return asmjit::TypeId::kUInt32;
    case DirectArgKind::I64:
        return asmjit::TypeId::kInt64;
    case DirectArgKind::U64:
        return asmjit::TypeId::kUInt64;
    case DirectArgKind::F32:
        return asmjit::TypeId::kFloat32;
    case DirectArgKind::F64:
        return asmjit::TypeId::kFloat64;
    case DirectArgKind::Ptr:
        return (kPtrBytes == 8) ? asmjit::TypeId::kUInt64 : asmjit::TypeId::kUInt32;
    }
    return asmjit::TypeId::kVoid;
}

asmjit::TypeId AsmJitTypeForRet(DirectRetKind k) noexcept {
    switch (k) {
    case DirectRetKind::Void:
        return asmjit::TypeId::kVoid;
    case DirectRetKind::Bool:
    case DirectRetKind::U8:
        return asmjit::TypeId::kUInt8;
    case DirectRetKind::I8:
        return asmjit::TypeId::kInt8;
    case DirectRetKind::U16:
        return asmjit::TypeId::kUInt16;
    case DirectRetKind::I16:
        return asmjit::TypeId::kInt16;
    case DirectRetKind::I32:
        return asmjit::TypeId::kInt32;
    case DirectRetKind::U32:
        return asmjit::TypeId::kUInt32;
    case DirectRetKind::I64:
        return asmjit::TypeId::kInt64;
    case DirectRetKind::U64:
        return asmjit::TypeId::kUInt64;
    case DirectRetKind::F32:
        return asmjit::TypeId::kFloat32;
    case DirectRetKind::F64:
        return asmjit::TypeId::kFloat64;
    case DirectRetKind::Ref:
    case DirectRetKind::Handle:
        return (kPtrBytes == 8) ? asmjit::TypeId::kUInt64 : asmjit::TypeId::kUInt32;
    }
    return asmjit::TypeId::kVoid;
}

} // namespace direct_call_detail

bool AnalyzeDirectNativeCall(asCScriptFunction* callee, const JitConfig& config, DirectNativePlan& outPlan) {
    outPlan = DirectNativePlan{};
    if (!config.directNativeCall || !config.directNativeNoThrow) {
        return false;
    }
    if (callee == nullptr || callee->funcType != asFUNC_SYSTEM || callee->sysFuncIntf == nullptr) {
        return false;
    }
    const asSSystemFunctionInterface& sys = *callee->sysFuncIntf;
    if (sys.func == nullptr || sys.takesObjByVal || sys.hostReturnInMemory || callee->DoesReturnOnStack() ||
        sys.returnAutoHandle || sys.cleanArgs.GetLength() != 0 || sys.baseOffset != 0 || sys.compositeOffset != 0 ||
        sys.auxiliary != nullptr) {
        return false;
    }
    for (asUINT i = 0; i < sys.paramAutoHandles.GetLength(); ++i) {
        if (sys.paramAutoHandles[i]) {
            return false;
        }
    }

    switch (sys.callConv) {
    case ICC_CDECL:
        outPlan.ccId = asmjit::CallConvId::kCDecl;
        break;
#if defined(_WIN32) && AS_PTR_SIZE == 1
    case ICC_STDCALL:
        outPlan.ccId = asmjit::CallConvId::kStdCall;
        break;
    case ICC_THISCALL:
        outPlan.ccId = asmjit::CallConvId::kThisCall;
        outPlan.hasObj = true;
        outPlan.objFirst = true;
        break;
#else
    case ICC_THISCALL:
        outPlan.ccId = asmjit::CallConvId::kCDecl;
        outPlan.hasObj = true;
        outPlan.objFirst = true;
        break;
#endif
    case ICC_CDECL_OBJFIRST:
        outPlan.ccId = asmjit::CallConvId::kCDecl;
        outPlan.hasObj = true;
        outPlan.objFirst = true;
        break;
    case ICC_CDECL_OBJLAST:
        outPlan.ccId = asmjit::CallConvId::kCDecl;
        outPlan.hasObj = true;
        outPlan.objFirst = false;
        break;
    default:
        return false;
    }

    if (!direct_call_detail::ClassifyReturnType(callee->returnType, sys, outPlan.retKind)) {
        return false;
    }

    const asUINT paramCount = callee->parameterTypes.GetLength();
    if (paramCount > 12) {
        return false;
    }
    outPlan.argKinds.resize(paramCount);
    outPlan.argByteOffsets.resize(paramCount);
    int curByteOff = outPlan.hasObj ? static_cast<int>(kPtrBytes) : 0;
    for (asUINT i = 0; i < paramCount; ++i) {
        int words = 0;
        if (!direct_call_detail::ClassifyParamType(callee->parameterTypes[i], outPlan.argKinds[i], words)) {
            return false;
        }
        outPlan.argByteOffsets[i] = curByteOff;
        curByteOff += words * static_cast<int>(kWordBytes);
    }
    outPlan.totalArgBytes = curByteOff;
    outPlan.funcPtr = FuncPtrToUInt(sys.func);
    outPlan.retTypeInfo = callee->returnType.GetTypeInfo();
    outPlan.calleeFunc = callee;
    return true;
}

bool CanOmitDirectNativeVmSync(const DirectNativePlan& plan, const JitConfig& config) noexcept {
    if (!config.enableZeroBookkeepingNative || plan.calleeFunc == nullptr) {
        return false;
    }
    const auto* cf = static_cast<const asCScriptFunction*>(plan.calleeFunc);
    const auto effIt = config.nativeEffectFlags.find(cf->id);
    if (effIt == config.nativeEffectFlags.end()) {
        return false;
    }
    const std::uint32_t effFlags = effIt->second;
    constexpr std::uint32_t kPureNoThrow =
        NativeEffectFlags::kNoContextObserve | NativeEffectFlags::kNoReentry | NativeEffectFlags::kNoThrow;
    return (effFlags & kPureNoThrow) == kPureNoThrow;
}

bool EmitDirectNativeInvokeAndRet(asmjit::x86::Compiler& cc, const DirectNativePlan& plan,
                                  const asmjit::x86::Gp& regsPtr, const asmjit::x86::Gp& objReg,
                                  const std::vector<DirectNativeLoadedArg>& loaded, const asDWORD* ip,
                                  const asDWORD* nextIp, const JitConfig& config, const asmjit::Label& exitLabel,
                                  bool* outUsedExitLabel, const asmjit::x86::Gp* spPtrOpt,
                                  const asmjit::x86::Gp* fpPtrOpt) {
    auto regMem = [&](std::size_t off, std::uint32_t sz) noexcept {
        return asmjit::x86::ptr(regsPtr, static_cast<std::int32_t>(off), sz);
    };

    asmjit::FuncSignature sig(plan.ccId);
    sig.set_ret(direct_call_detail::AsmJitTypeForRet(plan.retKind));
    if (plan.hasObj && plan.objFirst) {
        sig.add_arg(direct_call_detail::AsmJitTypeForArg(DirectArgKind::Ptr));
    }
    for (DirectArgKind k : plan.argKinds) {
        sig.add_arg(direct_call_detail::AsmJitTypeForArg(k));
    }
    if (plan.hasObj && !plan.objFirst) {
        sig.add_arg(direct_call_detail::AsmJitTypeForArg(DirectArgKind::Ptr));
    }

    std::uint32_t effFlags = NativeEffectFlags::kNone;
    if (config.enableZeroBookkeepingNative && plan.calleeFunc != nullptr) {
        const auto* cf = static_cast<const asCScriptFunction*>(plan.calleeFunc);
        const auto effIt = config.nativeEffectFlags.find(cf->id);
        if (effIt != config.nativeEffectFlags.end()) {
            effFlags = effIt->second;
        }
    }
    const bool omitCtxObserve =
        (effFlags & NativeEffectFlags::kNoContextObserve) != 0 && (effFlags & NativeEffectFlags::kNoReentry) != 0;
    const bool omitThrowCheck = (effFlags & NativeEffectFlags::kNoThrow) != 0 && omitCtxObserve;
    const bool checkSuspend = config.backedgeSuspendPoll && !config.ignoreSuspend;
    if (outUsedExitLabel != nullptr) {
        *outUsedExitLabel = (!omitThrowCheck || checkSuspend);
    }

    asmjit::x86::Gp ctx;
    if (!omitCtxObserve || !omitThrowCheck || checkSuspend) {
        ctx = cc.new_gp_ptr("dc_ctx");
        cc.mov(ctx, regMem(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
    }
    if (!omitCtxObserve) {
        asmjit::x86::Gp ipReg = cc.new_gp_ptr("dc_ip");
        cc.mov(ipReg, asmjit::imm(ip));
        cc.mov(regMem(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
        if (plan.calleeFunc != nullptr) {
            asmjit::x86::Gp cfReg = cc.new_gp_ptr("dc_cf");
            cc.mov(cfReg, asmjit::imm(plan.calleeFunc));
            cc.mov(asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxCallingSysFunc),
                                    static_cast<std::uint32_t>(kPtrBytes)),
                   cfReg);
        }
    }

    asmjit::InvokeNode* call = nullptr;
    cc.invoke(asmjit::Out(call), asmjit::imm(plan.funcPtr), sig);
    std::uint32_t argIdx = 0;
    if (plan.hasObj && plan.objFirst) {
        call->set_arg(argIdx++, objReg);
    }
    for (const DirectNativeLoadedArg& la : loaded) {
        if (la.kind == DirectArgKind::F32 || la.kind == DirectArgKind::F64) {
            call->set_arg(argIdx++, la.vec);
        } else {
            call->set_arg(argIdx++, la.gp);
        }
    }
    if (plan.hasObj && !plan.objFirst) {
        call->set_arg(argIdx++, objReg);
    }

    asmjit::x86::Gp retGp;
    asmjit::x86::Vec retVec;
    switch (plan.retKind) {
    case DirectRetKind::Void:
        break;
    case DirectRetKind::Bool:
    case DirectRetKind::U8:
    case DirectRetKind::I8:
    case DirectRetKind::U16:
    case DirectRetKind::I16:
    case DirectRetKind::I32:
    case DirectRetKind::U32:
        retGp = cc.new_gp32("dc_ret32");
        call->set_ret(0, retGp);
        break;
    case DirectRetKind::I64:
    case DirectRetKind::U64:
        if constexpr (kPtrBytes == 8) {
            retGp = cc.new_gp64("dc_ret64");
            call->set_ret(0, retGp);
        } else {
            return false;
        }
        break;
    case DirectRetKind::F32:
    case DirectRetKind::F64:
        retVec = cc.new_xmm("dc_retf");
        call->set_ret(0, retVec);
        break;
    case DirectRetKind::Ref:
    case DirectRetKind::Handle:
        retGp = cc.new_gp_ptr("dc_retp");
        call->set_ret(0, retGp);
        break;
    }

    if (!omitCtxObserve && plan.calleeFunc != nullptr) {
        cc.mov(
            asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxCallingSysFunc), static_cast<std::uint32_t>(kPtrBytes)),
            asmjit::imm(0));
    }

    if (!omitThrowCheck) {
        asmjit::x86::Gp nextIpReg = cc.new_gp_ptr("dc_nextip");
        cc.mov(nextIpReg, asmjit::imm(nextIp));
        cc.mov(regMem(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), nextIpReg);

        cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)), asmjit::imm(asEXECUTION_ACTIVE));
        cc.jne(exitLabel);
    }

    switch (plan.retKind) {
    case DirectRetKind::Void:
        break;
    case DirectRetKind::Bool:
    case DirectRetKind::U8:
        cc.movzx(retGp, retGp.r8());
        cc.mov(regMem(kRegValueRegister, 4), retGp);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::I8:
        cc.movsx(retGp, retGp.r8());
        cc.mov(regMem(kRegValueRegister, 4), retGp);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::U16:
        cc.movzx(retGp, retGp.r16());
        cc.mov(regMem(kRegValueRegister, 4), retGp);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::I16:
        cc.movsx(retGp, retGp.r16());
        cc.mov(regMem(kRegValueRegister, 4), retGp);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::I32:
    case DirectRetKind::U32:
        cc.mov(regMem(kRegValueRegister, 4), retGp);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::I64:
    case DirectRetKind::U64:
        cc.mov(regMem(kRegValueRegister, 8), retGp);
        break;
    case DirectRetKind::F32:
        cc.movss(regMem(kRegValueRegister, 4), retVec);
        cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case DirectRetKind::F64:
        cc.movsd(regMem(kRegValueRegister, 8), retVec);
        break;
    case DirectRetKind::Ref: {
        asmjit::x86::Gp typeReg = cc.new_gp_ptr("dc_rtype");
        cc.mov(typeReg, asmjit::imm(plan.retTypeInfo));
        cc.mov(regMem(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), typeReg);
        cc.mov(regMem(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), retGp);
        if constexpr (kPtrBytes == 4) {
            cc.mov(regMem(kRegValueRegister + 4, 4), asmjit::imm(0));
        }
        break;
    }
    case DirectRetKind::Handle: {
        asmjit::x86::Gp typeReg = cc.new_gp_ptr("dc_htype");
        cc.mov(typeReg, asmjit::imm(plan.retTypeInfo));
        cc.mov(regMem(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), typeReg);
        cc.mov(regMem(kRegObjectRegister, static_cast<std::uint32_t>(kPtrBytes)), retGp);
        break;
    }
    }

    if (config.backedgeSuspendPoll && !config.ignoreSuspend) {
        asmjit::Label noSusp = cc.new_label();
        cc.cmp(regMem(kRegDoProcessSuspend, 1), asmjit::imm(0));
        cc.je(noSusp);
        cc.cmp(asmjit::x86::byte_ptr(ctx, static_cast<std::int32_t>(kCtxDoSuspend)), asmjit::imm(0));
        cc.je(noSusp);
        cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)), asmjit::imm(asEXECUTION_SUSPENDED));
        if (omitThrowCheck) {
            if (spPtrOpt != nullptr && fpPtrOpt != nullptr) {
                cc.mov(regMem(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), *spPtrOpt);
                cc.mov(regMem(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), *fpPtrOpt);
            }
            asmjit::x86::Gp suspIp = cc.new_gp_ptr("dc_susp_ip");
            cc.mov(suspIp, asmjit::imm(nextIp));
            cc.mov(regMem(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), suspIp);
        }
        cc.jmp(exitLabel);
        cc.bind(noSusp);
    }
    return true;
}

bool JitEmitter::TryEmitDirectNativeCall(std::size_t index, const DecodedInst& inst, asCScriptFunction* callee) {
    (void)index;
    DirectNativePlan plan;
    if (!AnalyzeDirectNativeCall(callee, m_config, plan)) {
        return false;
    }

    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD* nextIp = ip + inst.sizeWords;
    const asDWORD funcId = ReadBcDWordArg(ip, 1);

    asmjit::Label slowPath = m_cc.new_label();
    asmjit::Label done = m_cc.new_label();

    asmjit::x86::Gp objReg;
    if (plan.hasObj) {
        objReg = m_cc.new_gp_ptr("dc_obj");
        m_cc.mov(objReg, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(objReg, objReg);
        m_cc.jz(slowPath);
    }

    std::vector<DirectNativeLoadedArg> loaded(plan.argKinds.size());
    for (std::size_t i = 0; i < plan.argKinds.size(); ++i) {
        const int off = plan.argByteOffsets[i];
        DirectNativeLoadedArg& la = loaded[i];
        la.kind = plan.argKinds[i];
        switch (la.kind) {
        case DirectArgKind::I32:
        case DirectArgKind::U32:
            la.gp = m_cc.new_gp32("dc_a32");
            m_cc.mov(la.gp, SpSlot(off, 4));
            break;
        case DirectArgKind::I64:
        case DirectArgKind::U64:
            if constexpr (kPtrBytes == 8) {
                la.gp = m_cc.new_gp64("dc_a64");
                m_cc.mov(la.gp, SpSlot(off, 8));
            } else {
                return false;
            }
            break;
        case DirectArgKind::F32:
            la.vec = m_cc.new_xmm("dc_f32");
            m_cc.movss(la.vec, SpSlot(off, 4));
            break;
        case DirectArgKind::F64:
            la.vec = m_cc.new_xmm("dc_f64");
            m_cc.movsd(la.vec, SpSlot(off, 8));
            break;
        case DirectArgKind::Ptr:
            la.gp = m_cc.new_gp_ptr("dc_ptr");
            m_cc.mov(la.gp, SpSlot(off, static_cast<std::uint32_t>(kPtrBytes)));
            break;
        }
    }

    if (plan.totalArgBytes > 0) {
        m_cc.add(m_spPtr, asmjit::imm(plan.totalArgBytes));
    }
    EmitFlushSp();

    if (!EmitDirectNativeInvokeAndRet(m_cc, plan, m_regsPtr, objReg, loaded, ip, nextIp, m_config, m_exitLabel)) {
        return false;
    }

    if (plan.hasObj) {
        m_cc.jmp(done);
        m_cc.bind(slowPath);
        EmitSysFuncSlowPath(ip, funcId, done);
    }
    m_cc.bind(done);
    return true;
}

bool JitEmitter::EmitCalls(std::size_t index, const DecodedInst& inst) {
    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD* nextIp = ip + inst.sizeWords;

    switch (inst.opcode) {
    case asBC_CALLSYS: {
        const asDWORD funcId = ReadBcDWordArg(ip, 1);
        if (m_engine != nullptr && funcId < m_engine->scriptFunctions.GetLength()) {
            asCScriptFunction* callee = m_engine->scriptFunctions[funcId];
            if (callee != nullptr && TryEmitHl1Intrinsic(index, inst, callee)) {
                ++m_stats.intrinsicHits;
                return true;
            }
            if (callee != nullptr && TryEmitDirectNativeCall(index, inst, callee)) {
                ++m_stats.directNativeCalls;
                return true;
            }
        }
        EmitFlushSp();
        asmjit::x86::Gp stop = m_cc.new_gp32("csys_stop");
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        EmitReloadRegs();
        return true;
    }
    case asBC_CALL: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallScriptFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(nextIp));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    case asBC_CALLINTF: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallIntfMethod),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    case asBC_CALLBND: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallBoundFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    default:
        return false;
    }
}

} // namespace hl::scripting::jit
